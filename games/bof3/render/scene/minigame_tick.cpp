#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/party/masters.hpp>

#include "host_internal.hpp"

#include <algorithm>
#include <array>
#include <format>

namespace bof3::scene {

[[nodiscard]] f32 ResolveMoveAxis(u32 held, u32 neg_mask, u32 pos_mask, f32 analog) noexcept;
void TriggerAreaEncounter(SceneHost& host, const FieldMap& area, Opt<u32> formation);

namespace {

constexpr u16 kDefaultWorldAreaId = 16u;
constexpr u32 kShipUnlockedFlag = 120u;
constexpr u32 kBlackShipUnlockedFlag = 125u;
constexpr u32 kDragonGeneFlagBase = 1024u;
constexpr u32 kTotalDragonGenes = 18u;
constexpr u32 kWisdomFruitItemId = 15u;
constexpr u32 kFlowerJewelItemId = 41u;
constexpr usize kVillageRoomKindCount = 12u;

[[nodiscard]] StrView VillageRoomKindLabel(field::VillageRoomKind kind) noexcept {
    switch (kind) {
    case field::VillageRoomKind::Inn:
        return "Inn";
    case field::VillageRoomKind::WeaponShop:
        return "Weapon Shop";
    case field::VillageRoomKind::ItemShop:
        return "Item Shop";
    case field::VillageRoomKind::AntiqueShop:
        return "Antique Shop";
    case field::VillageRoomKind::CopyShop:
        return "Copy Shop";
    case field::VillageRoomKind::Casino:
        return "Casino";
    case field::VillageRoomKind::Jukebox:
        return "Jukebox";
    case field::VillageRoomKind::ArtGallery:
        return "Art Gallery";
    case field::VillageRoomKind::Expeditions:
        return "Expeditions";
    case field::VillageRoomKind::Scholar:
        return "Scholar";
    case field::VillageRoomKind::FortuneGift:
        return "Fortune Gift";
    case field::VillageRoomKind::FortuneTeller:
        return "Fortune Teller";
    case field::VillageRoomKind::Empty:
        break;
    }
    return "Empty";
}

[[nodiscard]] u32 CountDistinctOwnedWeapons(const SceneHost& host) noexcept {
    std::vector<u32> seen{};
    auto record = [&](u32 item_id) {
        if (item_id != 0u && !std::ranges::contains(seen, item_id)) seen.push_back(item_id);
    };
    if (const GameContent* content = host.Content()) {
        for (const auto& st : host.Inventory().stacks) {
            if (st.quantity <= 0) continue;
            if (const Item* it = menu::CampMenu::FindItemByStackId(content, st.item_id);
                it != nullptr && it->category == 1u) {
                record(it->id);
            }
        }
    }
    auto scan_roster = [&](Span<const CharacterId> ids) {
        for (const CharacterId cid : ids) {
            if (const auto* ch = host.Roster().Find(cid)) {
                record(ch->equipment.Get(party::EquipSlot::Weapon));
            }
        }
    };
    scan_roster(host.Roster().active_members);
    scan_roster(host.Roster().reserve_members);
    return static_cast<u32>(seen.size());
}

[[nodiscard]] u32 CountUnlockedDragonGenes(const SceneHost& host) noexcept {
    u32 flag_count = 0u;
    for (u32 g = 0u; g < kTotalDragonGenes; ++g) {
        if (host.Flags().Test(kDragonGeneFlagBase + g)) ++flag_count;
    }
    u32 member_count = 0u;
    for (const CharacterId cid : host.Roster().active_members) {
        if (const auto* ch = host.Roster().Find(cid)) {
            member_count = std::max<u32>(member_count, static_cast<u32>(ch->dragon_genes.unlocked_genes.size()));
        }
    }
    return std::max(flag_count, member_count);
}

[[nodiscard]] party::MasterEnrollContext BuildMasterEnrollContext(SceneHost& host) {
    const auto& inv = host.Inventory();
    const auto& mg = host.MinigameState();
    party::MasterEnrollContext ctx{};
    ctx.zenny = inv.currency;
    ctx.distinct_weapons = CountDistinctOwnedWeapons(host);
    ctx.battles_without_rest = mg.battles_without_rest;
    ctx.fishing_points = mg.fishing.total_points;
    ctx.unlocked_genes = CountUnlockedDragonGenes(host);
    ctx.hachio_food_mask = mg.hachio_food_mask;
    ctx.has_wisdom_fruit = party::StackCount(inv, party::MakeItemStackId(0u, kWisdomFruitItemId)) > 0;
    ctx.has_flower_jewel = party::StackCount(inv, party::MakeItemStackId(0u, kFlowerJewelItemId)) > 0;
    ctx.deis_awakened = host.Flags().Test(story::Id(story::StoryFlag::DeisMeetingCleared));
    ctx.hide_and_seek_won = host.Flags().Test(story::Id(story::StoryFlag::HideSeekCleared));
    ctx.emitai_defeated = host.Flags().Test(story::Id(story::StoryFlag::EmitaiDefeated));
    ctx.inventory = &host.Inventory();
    return ctx;
}

struct CopyableItemCandidate {
    u32 item_id = 1u;
    u32 price = 100u;
    Str name{"Heal Herb"};
};

[[nodiscard]] std::vector<CopyableItemCandidate> CollectCopyShopCandidates(const SceneHost& host) {
    std::vector<CopyableItemCandidate> out{};
    if (const GameContent* content = host.Content()) {
        for (const auto& st : host.Inventory().stacks) {
            if (st.quantity <= 0) continue;
            if (const Item* it = menu::CampMenu::FindItemByStackId(content, st.item_id); it != nullptr && it->id > 0u) {
                out.push_back(CopyableItemCandidate{
                    .item_id = it->id,
                    .price = static_cast<u32>(std::max<i32>(10, it->price)),
                    .name = it->name.empty() ? std::format("Item #{}", it->id) : it->name,
                });
            }
        }
    }
    if (out.empty()) out.push_back(CopyableItemCandidate{});
    return out;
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
        host.MinigameState().battles_without_rest = 0u;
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
            party::MasterEnrollContext enroll_ctx = BuildMasterEnrollContext(host);
            const auto res = host.Masters().TryEnrollWithPrerequisite(host.Roster(), leader, mid, enroll_ctx);
            const auto& rec = host.Masters().Get(mid);
            const StrView master_name = rec.name.empty() ? StrView{rec.slug} : StrView{rec.name};
            if (res.satisfied) {
                if (auto* ch = host.Roster().Find(leader)) {
                    host.Masters().ApplySecondaryMods(*ch);
                    (void)host.Roster().RecomputeStats(leader);
                }
                camp.SetDialogue(std::format("Apprenticed under Master {}!", master_name));
                host.PlaySfxCue(sfx::kConfirm);
            } else {
                camp.SetDialogue(std::format("Master {}: {}", master_name, res.reason));
                host.PlaySfxCue(sfx::kError);
            }
            return;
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
        host.MinigameState().battles_without_rest = 0u;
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
    constexpr std::array<Room, kVillageRoomKindCount> kAllBuildableRooms{{
        Room::Inn,
        Room::WeaponShop,
        Room::ItemShop,
        Room::AntiqueShop,
        Room::CopyShop,
        Room::Casino,
        Room::Jukebox,
        Room::ArtGallery,
        Room::Expeditions,
        Room::Scholar,
        Room::FortuneGift,
        Room::FortuneTeller,
    }};
    auto& mg = host.MinigameState();
    if (mg.selected_build_room_kind == 0u || mg.selected_build_room_kind > kVillageRoomKindCount) {
        mg.selected_build_room_kind = static_cast<u8>(Room::Inn);
    }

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

    // L1 cycles across all 12 Fairy Village room types so every facility can be constructed in any plot.
    if ((in.pressed & sdk::kInputPrevious) != 0u) {
        const usize next_idx = static_cast<usize>(mg.selected_build_room_kind) % kAllBuildableRooms.size();
        const Room next_kind = kAllBuildableRooms[next_idx];
        mg.selected_build_room_kind = static_cast<u8>(next_kind);
        host.PlaySfxCue(sfx::kCursor);
        host.ShowToast(std::format("Build blueprint: {}", VillageRoomKindLabel(next_kind)));
        return;
    }

    const u32 room_idx = static_cast<u32>(village.zone);
    if ((in.pressed & sdk::kInputAction) != 0u) {
        const Room target_kind = static_cast<Room>(mg.selected_build_room_kind);
        if (village.controller.BuildRoom(room_idx, target_kind)) {
            host.PlaySfxCue(sfx::kConfirm);
            host.ShowToast(std::format("Built/upgraded {}!", VillageRoomKindLabel(target_kind)));
        } else {
            host.PlaySfxCue(sfx::kError);
        }
        return;
    }

    // R1 provides facility-specific secondary actions: CopyShop item picker, Casino Numbers, or Shop UI.
    if ((in.pressed & sdk::kInputNext) != 0u) {
        if (const auto* room = village.controller.FindRoom(room_idx); room != nullptr && room->built) {
            if (room->kind == Room::CopyShop) {
                const auto items = CollectCopyShopCandidates(host);
                mg.selected_copy_item_index = (mg.selected_copy_item_index + 1u) % static_cast<u32>(items.size());
                const auto& picked = items[mg.selected_copy_item_index];
                host.PlaySfxCue(sfx::kCursor);
                host.ShowToast(std::format("Copy item: {} ({} Z)", picked.name, picked.price));
                return;
            }
            if (room->kind == Room::Casino) {
                mg.casino_numbers_guess = (mg.casino_numbers_guess + 1u) % 10u;
                const auto num =
                    village.controller.PlayNumbersGame(room_idx, mg.casino_numbers_guess, 0u, &host.Inventory());
                host.PlaySfxCue(num.won ? sfx::kVictory : sfx::kConfirm);
                host.ShowToast(num.won ? std::format("Numbers HIT {}! Won prize #{}", num.target, num.prize.item_id)
                                       : std::format("Numbers guess {} (target {})", num.guess, num.target));
                return;
            }
            if ((room->kind == Room::WeaponShop || room->kind == Room::ItemShop || room->kind == Room::AntiqueShop) &&
                host.Content() != nullptr) {
                menu::ShopConfig cfg{};
                cfg.antique_buyer = (room->kind == Room::AntiqueShop);
                cfg.offers_equip_on_buy = (room->kind == Room::WeaponShop);
                host.PlaySfxCue(sfx::kConfirm);
                host.EnterShop(room_idx, *host.Content(), cfg);
                return;
            }
        }
    }

    if ((in.pressed & sdk::kInputAuxNorth) != 0u) {
        if (const auto* room = village.controller.FindRoom(room_idx); room != nullptr && room->built) {
            switch (room->kind) {
            case Room::Inn:
                if (village.controller.RestAtInn(room_idx, host.Roster(), host.Inventory())) {
                    mg.battles_without_rest = 0u;
                    host.PlaySfxCue(sfx::kConfirm);
                    host.ShowToast("Rested at Fairy Inn!");
                }
                break;
            case Room::WeaponShop:
            case Room::ItemShop:
            case Room::AntiqueShop:
                if (village.controller.BuyFromVillageShop(room_idx, 0u, host.Inventory())) {
                    host.PlaySfxCue(sfx::kConfirm);
                    host.ShowToast(std::format("Bought from Fairy {}!", VillageRoomKindLabel(room->kind)));
                }
                break;
            case Room::Casino: {
                if (village.controller.CasinoCoins() < 10u) {
                    (void)village.controller.BuyCasinoCoins(room_idx, 20u, host.Inventory());
                }
                const auto spin = village.controller.SpinSlots(room_idx, 10u);
                host.PlaySfxCue(spin.payout > 0u ? sfx::kVictory : sfx::kConfirm);
                host.ShowToast(std::format("Slots [{}-{}-{}] payout: {} coins (R1: Numbers)", spin.reels[0],
                                           spin.reels[1], spin.reels[2], spin.payout));
                break;
            }
            case Room::CopyShop: {
                if (const auto ready = village.controller.CollectCopyOrder(room_idx, &host.Inventory())) {
                    host.PlaySfxCue(sfx::kVictory);
                    host.ShowToast(std::format("Collected {} copies of item #{}!", ready->copies, ready->item_id));
                } else {
                    const auto items = CollectCopyShopCandidates(host);
                    const auto& picked = items[mg.selected_copy_item_index % items.size()];
                    if (village.controller.SubmitCopyOrder(room_idx, picked.item_id, picked.price, 3u)) {
                        host.PlaySfxCue(sfx::kConfirm);
                        host.ShowToast(std::format("Copying {} (R1 to pick item)", picked.name));
                    }
                }
                break;
            }
            case Room::Jukebox: {
                constexpr u32 kMaxJukeboxTracks = 48u;
                const u32 next_track = (village.controller.SelectedJukeboxTrack() + 1u) % kMaxJukeboxTracks;
                if (village.controller.SelectJukeboxTrack(room_idx, next_track)) {
                    host.PlaySfxCue(sfx::kConfirm);
                    host.ShowToast(std::format("Jukebox Track #{:02d}", next_track));
                }
                break;
            }
            case Room::ArtGallery: {
                const u32 next_art = static_cast<u32>(village.controller.UnlockedArtworks().size() + 1u);
                if (village.controller.UnlockArtwork(room_idx, next_art)) {
                    host.PlaySfxCue(sfx::kVictory);
                    host.ShowToast(std::format("Art Gallery unlocked #{}", next_art));
                }
                break;
            }
            case Room::Expeditions: {
                const u32 collected = village.controller.CollectCompletedExpeditions(&host.Inventory());
                if (collected > 0u) {
                    host.PlaySfxCue(sfx::kVictory);
                    host.ShowToast(std::format("Collected {} expedition rewards!", collected));
                } else if (!roster.empty()) {
                    const auto& f = roster[village.fairy_cursor % roster.size()];
                    if (village.controller.LaunchExpedition(f.id, field::ExpeditionTier::Nearby, 3u)) {
                        host.PlaySfxCue(sfx::kConfirm);
                        host.ShowToast(std::format("{} sent on expedition!", f.name));
                    }
                }
                break;
            }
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
                    host.ShowToast(std::format("Claimed Fairy Gift item #{}!", gift->item_id));
                } else {
                    host.PlaySfxCue(sfx::kError);
                    host.ShowToast("No Fortune Gift ready yet.");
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
    menu::SkillNoteBook skill_notes{};
    skill_notes.skill_ids = m_minigame_state.skill_notes;
    menu::CampMenuBindings bindings{&m_roster,
                                    &m_inventory,
                                    m_content,
                                    &menu_scene.config,
                                    menu_scene.in_dungeon,
                                    false,
                                    CanEnterDevRoom() == DevRoomEntryVerdict::Allowed,
                                    &m_camp_cursor_memory,
                                    &skill_notes,
                                    menu::CampMenu::DefaultWarpDestinations(),
                                    false,
                                    true,
                                    m_minigame_state.unlocked_formations_mask};
    const auto res = menu_scene.camp_menu.Tick(in.repeated, in.pressed, bindings);
    m_minigame_state.skill_notes = std::move(skill_notes.skill_ids);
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
    if (outcome == menu::InnOutcome::Rested) {
        m_minigame_state.battles_without_rest = 0u;
    } else if (outcome == menu::InnOutcome::SaveRequested) {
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
    if (!shop.controller.IsOpen()) {
        if (m_scene_stack.Depth() >= 2u) {
            if (const IScene* below_scene = m_scene_stack.At(m_scene_stack.Depth() - 2u); below_scene != nullptr) {
                const auto below = below_scene->BuiltinKind();
                if (below == SceneKind::Fishing || below == SceneKind::FairyVillage) {
                    (void)PopScene();
                    return;
                }
            }
        }
        ReturnToField();
    }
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
    auto& saved_fish = m_minigame_state.fishing;
    if (saved_fish.initialized &&
        (fishing.controller.TotalPoints() < saved_fish.total_points || fishing.controller.Coins() < saved_fish.coins ||
         fishing.controller.TradesCompleted() < saved_fish.trades_completed ||
         fishing.controller.SelectedRodId() != saved_fish.selected_rod_id ||
         fishing.controller.SelectedLureId() != saved_fish.selected_lure_id)) {
        fishing.controller.ImportState(save::RestoreFishingState(saved_fish));
    }
    fishing.controller.SyncFromInventory(m_inventory);
    if ((in.pressed & sdk::kInputMenu) != 0u) {
        saved_fish = save::CaptureFishingState(fishing.controller.ExportState());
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
    if (open_manillo && m_content != nullptr) {
        saved_fish = save::CaptureFishingState(fishing.controller.ExportState());
        PlaySfxCue(sfx::kConfirm);
        EnterShop(0u, *m_content,
                  menu::ShopConfig{
                      .offers_equip_on_buy = true, .manillo_barter = true, .manillo_spot_index = fishing.spot_index});
        return;
    }
    const f32 ax = ResolveMoveAxis(in.held, sdk::kInputLeft, sdk::kInputRight, in.move_x);
    const f32 ay = ResolveMoveAxis(in.held, sdk::kInputUp, sdk::kInputDown, in.move_y);
    fishing.controller.Step({.axis_x = ax,
                             .axis_y = ay,
                             .pressed_mask = in.pressed,
                             .held_mask = in.held,
                             .tech_button = tech_btn,
                             .open_manillo_shop = open_manillo},
                            static_cast<f32>(in.fixed_dt), &Bus(), &m_inventory);
    saved_fish = save::CaptureFishingState(fishing.controller.ExportState());
    if (fishing.controller.Phase() != prev_phase) {
        PlaySfxCue(fishing.controller.Phase() == field::FishingPhase::CatchCard ? sfx::kVictory : sfx::kConfirm);
    }
}

void SceneHost::StepFairyVillageScene(FairyVillageScene& village, const SceneTickInput& in) {
    auto& saved_village = m_minigame_state.fairy_village;
    auto count_built_live = [](Span<const field::VillageRoomSlot> rooms) noexcept -> usize {
        usize n = 0u;
        for (const auto& r : rooms) {
            if (r.built) ++n;
        }
        return n;
    };
    auto count_built_saved = [](Span<const save::SavedVillageRoom> rooms) noexcept -> usize {
        usize n = 0u;
        for (const auto& r : rooms) {
            if (r.built) ++n;
        }
        return n;
    };
    if (saved_village.initialized &&
        (village.controller.TotalBattles() < saved_village.total_battles ||
         village.controller.Culture() != saved_village.culture ||
         village.controller.FairyCount() != saved_village.roster.size() ||
         village.controller.CasinoCoins() != saved_village.casino_coins ||
         village.controller.SelectedJukeboxTrack() != saved_village.jukebox_track ||
         village.controller.UnlockedArtworks().size() != saved_village.unlocked_artworks.size() ||
         village.controller.ActiveCopyOrders().size() != saved_village.copy_orders.size() ||
         village.controller.ActiveExpeditions().size() != saved_village.active_expeditions.size() ||
         count_built_live(village.controller.Rooms()) != count_built_saved(saved_village.rooms))) {
        village.controller.ImportState(save::RestoreFairyVillageState(saved_village));
    }
    if ((in.pressed & (sdk::kInputCancel | sdk::kInputMenu)) != 0u) {
        saved_village = save::CaptureFairyVillageState(village.controller.ExportState());
        PlaySfxCue(sfx::kCancel);
        ReturnToField();
        return;
    }
    StepFairyVillageInput(*this, village, in);
    saved_village = save::CaptureFairyVillageState(village.controller.ExportState());
}

} // namespace bof3::scene
