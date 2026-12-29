#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/party/masters.hpp>

#include "host_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <format>
#include <mutex>

namespace bof3::scene {

[[nodiscard]] f32 ResolveMoveAxis(u32 held, u32 neg_mask, u32 pos_mask, f32 analog) noexcept;
void TriggerAreaEncounter(SceneHost& host, const FieldMap& area, Opt<u32> formation);

namespace {

constexpr u16 kDefaultWorldAreaId = 16u;
constexpr u32 kShipUnlockedFlag = 120u;
constexpr u32 kBlackShipUnlockedFlag = 125u;

// Per-host persistent minigame & skill notes state until SceneHost/WorldSnapshot owns them directly.
struct HostMinigamePersistence {
    field::FishingPersistentState fishing{};
    bool fishing_initialized = false;
    field::FairyVillagePersistentState village{};
    bool village_initialized = false;
    menu::SkillNoteBook skill_notes{};
    u8 unlocked_formations_mask = 0xFFu;
};

struct MinigamePersistenceStore {
    std::mutex mutex;
    ankerl::unordered_dense::map<const SceneHost*, HostMinigamePersistence> entries;
};

MinigamePersistenceStore& GetPersistenceStore() noexcept {
    static MinigamePersistenceStore store{};
    return store;
}

HostMinigamePersistence& PersistenceFor(const SceneHost& host) {
    auto& store = GetPersistenceStore();
    std::lock_guard lock(store.mutex);
    return store.entries[&host];
}

[[nodiscard]] Enemy BuildManmoEnemy(const GameContent* content) {
    if (content != nullptr) {
        for (const Enemy& e : content->enemy_catalog) {
            if (e.id == world::kManmoEnemyId) {
                Enemy boss = e;
                boss.boss = true;
                boss.special_id = world::kManmoBossEncounterId;
                return boss;
            }
        }
    }
    return Enemy{
        .name = "Manmo",
        .id = world::kManmoEnemyId,
        .hp = 2000,
        .pwr = 140,
        .def = 90,
        .agl = 55,
        .xp = 3000,
        .money = 1200,
        .level = 32u,
        .ap = 120u,
        .intellect = 75u,
        .boss = true,
        .special_id = world::kManmoBossEncounterId,
    };
}

void ApplyDesertDehydration(SceneHost& host, u32 hp_drains, u32 fatigue_hits) {
    if (hp_drains == 0u && fatigue_hits == 0u) return;
    auto& roster = host.Roster();
    for (const CharacterId id : roster.active_members) {
        auto* ch = roster.Find(id);
        if (ch == nullptr || ch->vitals.hp <= 0) continue;
        if (hp_drains > 0u) {
            const i64 drain = std::max<i64>(1, ch->stats.max_hp / 10) * static_cast<i64>(hp_drains);
            ch->vitals.hp = std::max<i64>(1, ch->vitals.hp - drain);
        }
        if (fatigue_hits > 0u) {
            ch->condition.fatigue += static_cast<i32>(fatigue_hits);
        }
    }
    if (fatigue_hits > 0u) {
        host.ShowToast("Dehydration! Max HP lowered.");
    }
}

void HandleWorldMapOutcome(SceneHost& host, u16 world_area_id, const FieldMap* world_map,
                           const world::WorldMapStepResult& res) {
    ApplyDesertDehydration(host, res.desert_hp_drains, res.desert_fatigue_hits);
    switch (res.action) {
    case world::WorldMapAction::EnterLocation:
    case world::WorldMapAction::UseTeleporter:
        host.BeginFieldWarpFade(res.target_area, std::format("area{:03d}", res.target_area));
        return;
    case world::WorldMapAction::EnterCamp:
    case world::WorldMapAction::EnterDesertCamp:
        host.EnterCamp(world_area_id);
        return;
    case world::WorldMapAction::EnterFishingSpot:
        (void)host.EnterFishing(res.fishing_spot > 0u ? res.fishing_spot - 1u : 0u);
        return;
    case world::WorldMapAction::EnterFairyVillage: {
        constexpr u16 kFirstVillage = 175u;
        constexpr u32 kFirstFlag = 246u;
        constexpr u32 kLastFlag = 255u;
        constexpr f32 kFairyVillageSpawnX = 67.0f;
        constexpr f32 kFairyVillageSpawnZ = 22.0f;
        u16 village = kFirstVillage;
        for (u32 flag = kLastFlag; flag >= kFirstFlag; --flag) {
            if (host.Flags().Test(flag)) {
                village = static_cast<u16>(kFirstVillage + 1u + flag - kFirstFlag);
                break;
            }
        }
        if (host.Content() && village < host.Content()->AreaCount()) {
            host.BeginFieldWarpFade(village, std::format("area{:03d}", village),
                                    Vec3{kFairyVillageSpawnX, 0.0f, kFairyVillageSpawnZ});
        } else {
            host.EnterFairyVillage();
        }
        return;
    }
    case world::WorldMapAction::StartQuestionEncounter:
        if (world_map && !world_map->units.empty()) TriggerAreaEncounter(host, *world_map, res.encounter_slot);
        return;
    case world::WorldMapAction::StartManmoBoss: {
        const std::array<Enemy, 1u> foes{BuildManmoEnemy(host.Content())};
        host.EnterBattle(world::kManmoBossEncounterId, foes, true);
        return;
    }
    case world::WorldMapAction::TriggerQuestionTreasure: {
        if (res.reward_zenny > 0u) host.Inventory().currency += static_cast<i64>(res.reward_zenny);
        if (res.reward_item_id > 0u) {
            (void)party::AddStack(host.Inventory(), party::MakeItemStackId(0u, res.reward_item_id), 1);
        }
        host.PlaySfxCue(sfx::kConfirm);
        host.ShowToast(std::format("Found {} Z!", res.reward_zenny));
        return;
    }
    case world::WorldMapAction::TriggerQuestionMerchant:
        if (host.Content() != nullptr) {
            menu::ShopConfig cfg{};
            cfg.manillo_barter = true;
            cfg.offers_equip_on_buy = true;
            host.EnterShop(0u, *host.Content(), cfg);
        }
        return;
    case world::WorldMapAction::TriggerQuestionRest:
        menu::InnController::RestoreAllMembers(host.Roster());
        host.PlaySfxCue(sfx::kConfirm);
        host.ShowToast("Refreshed at spring!");
        return;
    case world::WorldMapAction::ToggleShip:
        host.PlaySfxCue(sfx::kConfirm);
        return;
    case world::WorldMapAction::CrossOuterSea:
        if (!host.EnterWorldMap(res.target_area, nullptr, nullptr, world_area_id)) {
            host.BeginFieldWarpFade(res.target_area, std::format("area{:03d}", res.target_area));
        }
        return;
    default:
        return;
    }
}

void HandleCampAction(SceneHost& host, menu::CampScene& camp, const menu::CampOutcome& out) {
    switch (out.action) {
    case menu::CampAction::ExitCamp:
        host.ReturnToField();
        return;
    case menu::CampAction::OpenDiary:
        host.PlaySfxCue(sfx::kConfirm);
        return;
    case menu::CampAction::SaveDiarySlot: {
        const auto port = out.diary_port_index == 0u ? save::MemoryCardPort::Port1 : save::MemoryCardPort::Port2;
        if (host.SaveToSlot(out.diary_slot, port)) {
            camp.SetDialogue(std::format("Recorded in Slot {} (Port {}).", out.diary_slot, out.diary_port_index + 1u));
            host.PlaySfxCue(sfx::kConfirm);
        } else {
            camp.SetDialogue("Failed to save to Memory Card.");
            host.PlaySfxCue(sfx::kError);
        }
        return;
    }
    case menu::CampAction::OpenSkillNotes:
        host.EnterMenu(menu::CampMenuTab::Skill, false);
        return;
    case menu::CampAction::InspectedMasterDoll: {
        const CharacterId leader =
            !host.Roster().active_members.empty() ? host.Roster().active_members.front() : host.Roster().leader;
        if (leader.Valid() && out.master_id < party::kMasterCount) {
            const auto mid = static_cast<party::MasterId>(out.master_id);
            party::MasterRoster::Enroll(host.Roster(), leader, mid);
            const auto& rec = host.Masters().Get(mid);
            camp.SetDialogue(
                std::format("Apprenticed under Master {}!", rec.name.empty() ? StrView{rec.slug} : StrView{rec.name}));
        }
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
    case menu::CampAction::Talked: {
        auto& roster = host.Roster();
        const bool in_reserve = std::ranges::contains(roster.reserve_members, out.companion);
        if (in_reserve && roster.active_members.size() >= 2u) {
            const CharacterId outgoing = roster.active_members.back();
            if (party::SwapActiveReserve(roster, outgoing, out.companion)) {
                camp.SetDialogue("Swapped companion into active party!");
            }
        }
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
    case menu::CampAction::Rested:
        host.PlaySfxCue(sfx::kConfirm);
        return;
    case menu::CampAction::None:
        return;
    }
}

void EmitCampMenuSfx(SceneHost& host, menu::CampMenuSfx sfx_kind) noexcept {
    switch (sfx_kind) {
    case menu::CampMenuSfx::Cursor:
        host.PlaySfxCue(sfx::kCursor);
        break;
    case menu::CampMenuSfx::Confirm:
        host.PlaySfxCue(sfx::kConfirm);
        break;
    case menu::CampMenuSfx::Cancel:
        host.PlaySfxCue(sfx::kCancel);
        break;
    case menu::CampMenuSfx::None:
        break;
    }
}

[[nodiscard]] u8 ResolveFishingTechButton(u32 pressed) noexcept {
    constexpr u8 kTech3 = 3u;
    constexpr u8 kTech4 = 4u;
    if ((pressed & sdk::kInputAction) != 0u) return 1u;
    if ((pressed & sdk::kInputAuxNorth) != 0u) return 2u;
    if ((pressed & sdk::kInputPrevious) != 0u) return kTech3;
    if ((pressed & sdk::kInputNext) != 0u) return kTech4;
    return 0u;
}

void StepFairyVillageInput(SceneHost& host, FairyVillageScene& village, const SceneTickInput& in) {
    using Job = field::FairyJob;
    using Room = field::VillageRoomKind;
    constexpr auto kJobs = std::to_array<Job>({Job::Idle, Job::RoomWork, Job::Hunt, Job::Clear, Job::Build});
    constexpr std::array<Room, field::kCommuOverlayCount> kZoneDefaultRooms{{
        Room::Inn,           // VillageHub
        Room::WeaponShop,    // VillageMenus
        Room::Casino,        // CasinoAndArts
        Room::CopyShop,      // CopyAndExplore
        Room::Scholar,       // ScholarAndGift
        Room::FortuneTeller, // ExpansionPlaza
    }};
    if ((in.repeated & sdk::kInputLeft) != 0u) {
        const u8 prev = static_cast<u8>((static_cast<u8>(village.zone) + field::kCommuOverlayCount - 1u) %
                                        field::kCommuOverlayCount);
        village.zone = static_cast<field::CommuZone>(prev);
        village.controller.SetActiveZone(village.zone);
        host.PlaySfxCue(sfx::kCursor);
    } else if ((in.repeated & sdk::kInputRight) != 0u) {
        const u8 next = static_cast<u8>((static_cast<u8>(village.zone) + 1u) % field::kCommuOverlayCount);
        village.zone = static_cast<field::CommuZone>(next);
        village.controller.SetActiveZone(village.zone);
        host.PlaySfxCue(sfx::kCursor);
    }
    const auto roster = village.controller.Fairies();
    if (!roster.empty()) {
        if ((in.repeated & sdk::kInputUp) != 0u) {
            village.fairy_cursor = (village.fairy_cursor + roster.size() - 1u) % roster.size();
            host.PlaySfxCue(sfx::kCursor);
        } else if ((in.repeated & sdk::kInputDown) != 0u) {
            village.fairy_cursor = (village.fairy_cursor + 1u) % roster.size();
            host.PlaySfxCue(sfx::kCursor);
        }
        if ((in.pressed & sdk::kInputConfirm) != 0u) {
            const auto& f = roster[village.fairy_cursor % roster.size()];
            const auto* const current = std::ranges::find(kJobs, f.job);
            const auto* const next = current == kJobs.end() || current + 1 == kJobs.end() ? kJobs.begin() : current + 1;
            const bool assigned =
                village.controller.AssignJob(f.id, *next, static_cast<u32>(village.zone), &host.Bus());
            host.PlaySfxCue(assigned ? sfx::kConfirm : sfx::kError);
        }
    }
    const u32 room_idx = static_cast<u32>(village.zone);
    if ((in.pressed & sdk::kInputAction) != 0u) {
        const Room target_kind = kZoneDefaultRooms[room_idx % field::kCommuOverlayCount];
        if (village.controller.BuildRoom(room_idx, target_kind)) {
            host.PlaySfxCue(sfx::kConfirm);
            host.ShowToast("Facility built/upgraded!");
        }
    } else if ((in.pressed & sdk::kInputAuxNorth) != 0u) {
        if (const auto* room = village.controller.FindRoom(room_idx); room != nullptr && room->built) {
            switch (room->kind) {
            case Room::Inn:
                if (village.controller.RestAtInn(room_idx, host.Roster(), host.Inventory())) {
                    host.PlaySfxCue(sfx::kConfirm);
                    host.ShowToast("Rested at Fairy Inn!");
                }
                break;
            case Room::WeaponShop:
            case Room::ItemShop:
            case Room::AntiqueShop:
                if (village.controller.BuyFromVillageShop(room_idx, 0u, host.Inventory())) {
                    host.PlaySfxCue(sfx::kConfirm);
                    host.ShowToast("Bought from Fairy Shop!");
                }
                break;
            case Room::Casino: {
                const auto spin = village.controller.SpinSlots(room_idx, 10u);
                host.PlaySfxCue(spin.payout > 0u ? sfx::kVictory : sfx::kConfirm);
                host.ShowToast(std::format("Slots payout: {} coins", spin.payout));
                break;
            }
            case Room::CopyShop:
                if (const auto ready = village.controller.CollectCopyOrder(room_idx, &host.Inventory())) {
                    host.PlaySfxCue(sfx::kVictory);
                    host.ShowToast(std::format("Collected {} copies!", ready->copies));
                } else if (village.controller.SubmitCopyOrder(room_idx, 1u, 100u, 0u)) {
                    host.PlaySfxCue(sfx::kConfirm);
                    host.ShowToast("Copy order queued!");
                }
                break;
            case Room::Scholar: {
                const Str advice = village.controller.ConsultScholar(room_idx);
                if (!advice.empty()) host.ShowToast(advice);
                host.PlaySfxCue(sfx::kConfirm);
                break;
            }
            case Room::FortuneTeller:
                if (const auto reading = village.controller.ConsultFortuneTeller(room_idx)) {
                    host.ShowToast(reading->message);
                    host.PlaySfxCue(sfx::kConfirm);
                }
                break;
            case Room::FortuneGift:
                if (const auto gift = village.controller.ClaimFortuneGift(room_idx, &host.Inventory())) {
                    host.PlaySfxCue(sfx::kVictory);
                    host.ShowToast("Claimed Fairy Gift!");
                }
                break;
            default:
                (void)village.controller.CollectCompletedExpeditions(&host.Inventory());
                break;
            }
        }
    }
}

} // namespace

void SceneHost::StepCampScene(CampSceneState& camp, const SceneTickInput& in) {
    if ((in.pressed & sdk::kInputMenu) != 0u) {
        PlaySfxCue(sfx::kConfirm);
        EnterMenu(menu::CampMenuTab::Item, false);
        return;
    }
    const f32 ax = ResolveMoveAxis(in.held, sdk::kInputLeft, sdk::kInputRight, in.move_x);
    const f32 ay = ResolveMoveAxis(in.held, sdk::kInputUp, sdk::kInputDown, in.move_y);
    const auto out = camp.scene.Tick(in.fixed_dt, ax, ay, in.pressed, m_roster);
    HandleCampAction(*this, camp.scene, out);
}

void SceneHost::StepMenuScene(MenuScene& menu_scene, const SceneTickInput& in) {
    auto& persist = PersistenceFor(*this);
    menu::CampMenuBindings bindings{&m_roster,
                                    &m_inventory,
                                    m_content,
                                    &menu_scene.config,
                                    menu_scene.in_dungeon,
                                    false,
                                    CanEnterDevRoom() == DevRoomEntryVerdict::Allowed,
                                    &m_camp_cursor_memory,
                                    &persist.skill_notes,
                                    menu::CampMenu::DefaultWarpDestinations(),
                                    false,
                                    true,
                                    persist.unlocked_formations_mask};
    const auto res = menu_scene.camp_menu.Tick(in.repeated, in.pressed, bindings);
    EmitCampMenuSfx(*this, menu_scene.camp_menu.LastSfx());
    ApplyMenuConfig(menu_scene.config, menu_scene.camp_menu.SelectedFormation());
    if (m_cursor_memory) m_camp_cursor_memory = menu_scene.camp_menu.CursorMemory();
    if (res == menu::CampMenuResult::EnterDevRoom) {
        (void)TryEnterDevRoom();
    } else if (res == menu::CampMenuResult::WarpRequested) {
        const auto& req = menu_scene.camp_menu.LastFieldMagic();
        const u16 dst = req.target_area != 0u ? req.target_area : kDefaultWorldAreaId;
        const Str slug = req.to_world_map ? Str{"world"} : std::format("area{:03d}", dst);
        BeginFieldWarpFade(dst, slug, req.target_pos, req.to_world_map);
    } else if (res == menu::CampMenuResult::EscapeRequested) {
        BeginFieldWarpFade(kDefaultWorldAreaId, "world", {}, true);
    } else if (res != menu::CampMenuResult::Active) {
        ReturnToField();
    }
}

void SceneHost::StepInnScene(InnScene& inn, const SceneTickInput& in) {
    EmitMenuNavigationSfx(*this, in.repeated, in.pressed);
    const auto outcome = inn.controller.Tick(in.repeated, in.pressed, m_roster, m_inventory, &Bus());
    if (outcome == menu::InnOutcome::SaveRequested) {
        const auto port =
            inn.controller.SavePortIndex() == 0u ? save::MemoryCardPort::Port1 : save::MemoryCardPort::Port2;
        if (SaveToSlot(inn.controller.SaveSlot(), port)) {
            ShowToast(std::format("Saved Slot {} (Port {}).", inn.controller.SaveSlot(),
                                  inn.controller.SavePortIndex() + 1u));
            PlaySfxCue(sfx::kConfirm);
        } else {
            ShowToast("Save failed.");
            PlaySfxCue(sfx::kError);
        }
    }
    if (!inn.controller.IsOpen()) ReturnToField();
}

void SceneHost::StepShopScene(ShopScene& shop, const SceneTickInput& in) {
    EmitMenuNavigationSfx(*this, in.repeated, in.pressed);
    shop.controller.SetCatalog(&m_catalog_view);
    if (m_content != nullptr) shop.controller.Tick(in.repeated, in.pressed, *m_content, m_inventory, &m_roster);
    if (!shop.controller.IsOpen()) ReturnToField();
}

void SceneHost::StepWorldMapScene(WorldMapScene& wm, const SceneTickInput& in) {
    const u16 warea = wm.world_area_id;
    const f32 ax = ResolveMoveAxis(in.held, sdk::kInputLeft, sdk::kInputRight, in.move_x);
    const f32 az = ResolveMoveAxis(in.held, sdk::kInputUp, sdk::kInputDown, in.move_y);
    wm.controller.SetChapter(m_chapter);
    const auto* map = wm.controller.ActiveFieldMap();
    const f32 rate = map && !map->units.empty() ? static_cast<f32>(m_enhanced.encounter_rate_pct) / 100.0f : 0.0f;
    const bool has_ship = m_flags.Test(kShipUnlockedFlag);
    const bool has_black_ship = m_flags.Test(kBlackShipUnlockedFlag);
    const auto res = wm.controller.Step({.move_x = ax,
                                         .move_z = az,
                                         .pressed_mask = in.pressed,
                                         .encounter_rate_scale = rate,
                                         .camp_locked = m_scenario_state.script_active,
                                         .flags = &m_flags,
                                         .has_ship = has_ship,
                                         .has_black_ship = has_black_ship,
                                         .toggle_ship = (in.pressed & sdk::kInputAction) != 0u},
                                        in.fixed_dt, &m_game_rand, &Bus());
    if (res.action == world::WorldMapAction::EnterFairyVillage) {
        m_return_location = {
            .area_id = warea, .area_slug = "world", .position = wm.controller.LeaderPosition(), .valid = true};
    }
    HandleWorldMapOutcome(*this, warea, wm.controller.ActiveFieldMap(), res);
}

void SceneHost::StepFishingScene(FishingScene& fishing, const SceneTickInput& in) {
    auto& persist = PersistenceFor(*this);
    if (persist.fishing_initialized && fishing.controller.TotalPoints() == 0u && persist.fishing.total_points > 0u) {
        fishing.controller.ImportState(persist.fishing);
    }
    fishing.controller.SyncFromInventory(m_inventory);
    if ((in.pressed & sdk::kInputMenu) != 0u) {
        persist.fishing = fishing.controller.ExportState();
        persist.fishing_initialized = true;
        PlaySfxCue(sfx::kCancel);
        ReturnToField();
        return;
    }
    const auto prev_phase = fishing.controller.Phase();
    const u8 tech_btn = ResolveFishingTechButton(in.pressed);
    if (tech_btn != 0u) PlaySfxCue(sfx::kCursor);
    const bool open_manillo =
        (prev_phase == field::FishingPhase::CastRadar || prev_phase == field::FishingPhase::TackleSelect) &&
        ((in.pressed & sdk::kInputAuxNorth) != 0u);
    const f32 ax = ResolveMoveAxis(in.held, sdk::kInputLeft, sdk::kInputRight, in.move_x);
    const f32 ay = ResolveMoveAxis(in.held, sdk::kInputUp, sdk::kInputDown, in.move_y);
    fishing.controller.Step({.axis_x = ax,
                             .axis_y = ay,
                             .pressed_mask = in.pressed,
                             .held_mask = in.held,
                             .tech_button = tech_btn,
                             .open_manillo_shop = open_manillo},
                            static_cast<f32>(in.fixed_dt), &Bus(), &m_inventory);
    persist.fishing = fishing.controller.ExportState();
    persist.fishing_initialized = true;
    if (fishing.controller.Phase() != prev_phase) {
        PlaySfxCue(fishing.controller.Phase() == field::FishingPhase::CatchCard ? sfx::kVictory : sfx::kConfirm);
    }
}

void SceneHost::StepFairyVillageScene(FairyVillageScene& village, const SceneTickInput& in) {
    auto& persist = PersistenceFor(*this);
    if (persist.village_initialized && village.controller.Culture() <= 1u && persist.village.culture > 1u) {
        village.controller.ImportState(persist.village);
    }
    if ((in.pressed & (sdk::kInputCancel | sdk::kInputMenu)) != 0u) {
        persist.village = village.controller.ExportState();
        persist.village_initialized = true;
        PlaySfxCue(sfx::kCancel);
        ReturnToField();
        return;
    }
    StepFairyVillageInput(*this, village, in);
    persist.village = village.controller.ExportState();
    persist.village_initialized = true;
}

} // namespace bof3::scene
