#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/party/growth_table.hpp>

#include "scene_host_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace bof3::scene {
namespace {

constexpr u32 kOpeningDaunaScene = 5u;
constexpr f64 kDefaultEngineDt = 1.0 / 60.0;
constexpr f32 kAxisThreshold = 0.25f;
constexpr f32 kMaxInteractDistSq = 4.0f;     // 2.0 tiles realistic retail interaction radius
constexpr f32 kCloseInteractDistSq = 0.75f;  // Point-blank omnidirectional interaction
constexpr f32 kInteractFacingDotMin = 0.15f; // Forward facing cone
constexpr f32 kWarpTriggerDistSq = 0.64f;    // 0.8 tile portal overlap radius
constexpr f32 kFadeRatePerSec = 3.0f;        // 20 frames @ 60 Hz fade half-cycle
constexpr u32 kChestFlagBase = 512u;
constexpr u32 kGeneFlagBase = 1024u;
constexpr u32 kGeneSlotMask = 31u;
constexpr u32 kByteMask = 0xFFu;
constexpr u32 kMinInnCost = 10u;
constexpr u8 kFacingLeftDirMin = 5u;
constexpr f32 kPatrolArrivalEpsilon = 1e-4f;
constexpr usize kInitialScenarioActions = 16u;
constexpr usize kInitialScenarioFlags = 64u;
constexpr usize kInitialActorScriptEvents = 16u;
constexpr u16 kDefaultWorldAreaId = 16u;
constexpr f32 kCameraShakeOffset = 0.25f;

constexpr std::array<const char*, 10> kSceneKindNames{
    "Title", "Field", "Battle", "Camp", "Menu", "Inn", "Shop", "WorldMap", "Fishing", "FairyVillage",
};

constexpr std::array<Vec2, 8> kFacingDirs{{
    {-0.7071f, 0.7071f},
    {0.0f, 1.0f},
    {0.7071f, 0.7071f},
    {1.0f, 0.0f},
    {0.7071f, -0.7071f},
    {0.0f, -1.0f},
    {-0.7071f, -0.7071f},
    {-1.0f, 0.0f},
}};

[[nodiscard]] const char* TitleStageName(ui::title::TitleStage stage) noexcept {
    switch (stage) {
    case ui::title::TitleStage::LogoFmv:
        return "Logo";
    case ui::title::TitleStage::OpeningFmv:
        return "OpeningMovie";
    case ui::title::TitleStage::TitleScreen:
        return "Title";
    case ui::title::TitleStage::StartMenu:
    case ui::title::TitleStage::LoadBrowser:
        return "StartMenu";
    case ui::title::TitleStage::NameEntry:
        return "NameEntry";
    case ui::title::TitleStage::Config:
        return "Config";
    }
    return "Title";
}

[[nodiscard]] i32 QuantizeAxis(f32 value) noexcept {
    if (value > kAxisThreshold) return 1;
    if (value < -kAxisThreshold) return -1;
    return 0;
}

[[nodiscard]] f32 ResolveAxis(u32 held, u32 neg_mask, u32 pos_mask, f32 analog) noexcept {
    f32 digital = 0.0f;
    if ((held & neg_mask) != 0u) digital -= 1.0f;
    if ((held & pos_mask) != 0u) digital += 1.0f;
    if (digital != 0.0f) return digital;
    return std::abs(analog) > kAxisThreshold ? std::clamp(analog, -1.0f, 1.0f) : 0.0f;
}

[[nodiscard]] field::FieldInput BuildFieldInput(u32 held, u32 pressed, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                                                const field::FieldCamera& camera, bof3::core::PrecisionPolicy precision,
                                                bool autorun) noexcept {
    field::FieldInput fi{};
    fi.camera.view_held = (held & sdk::kInputAuxNorth) != 0u;
    if (fi.camera.view_held) {
        fi.camera.up = (held & sdk::kInputUp) != 0u;
        fi.camera.down = (held & sdk::kInputDown) != 0u;
        fi.camera.left = (held & sdk::kInputLeft) != 0u;
        fi.camera.right = (held & sdk::kInputRight) != 0u;
    } else {
        const f32 ax = ResolveAxis(held, sdk::kInputLeft, sdk::kInputRight, move_x);
        const f32 ay = ResolveAxis(held, sdk::kInputUp, sdk::kInputDown, move_y);

        if (ax != 0.0f || ay != 0.0f) {
            const f32 yaw = camera.YawRadians();
            const f32 c = std::cos(yaw);
            const f32 s = std::sin(yaw);
            const f32 rx = ax * c + ay * s;
            const f32 rz = -ax * s + ay * c;
            fi.move_x = QuantizeAxis(rx);
            fi.move_y = QuantizeAxis(rz);
            if (precision.IsModernContinuous()) {
                fi.analog_x = rx;
                fi.analog_y = rz;
            }
        }
    }

    const bool cancel_held = (held & sdk::kInputCancel) != 0u;
    fi.dash = autorun ? !cancel_held : cancel_held;
    fi.interact = (pressed & sdk::kInputConfirm) != 0u;
    fi.personal_action = (pressed & sdk::kInputAction) != 0u;
    fi.switch_leader = (pressed & sdk::kInputLeader) != 0u;
    fi.camera.snap_right_90 = (pressed & sdk::kInputNext) != 0u;
    fi.camera.snap_left_90 = (pressed & sdk::kInputPrevious) != 0u;
    fi.camera.analog_yaw = look_x;
    fi.camera.analog_pitch = look_y;
    return fi;
}

[[nodiscard]] bool WithinInteractCone(Vec3 leader_pos, u8 facing, Vec2 target_pos, f32& out_dist_sq) noexcept {
    const f32 dx = target_pos.x - leader_pos.x;
    const f32 dz = target_pos.y - leader_pos.z;
    out_dist_sq = dx * dx + dz * dz;
    if (out_dist_sq > kMaxInteractDistSq) return false;
    if (out_dist_sq <= kCloseInteractDistSq) return true;
    const f32 inv_len = 1.0f / std::sqrt(out_dist_sq);
    const Vec2 dir = kFacingDirs[facing & 7u];
    const f32 dot = (dx * inv_len) * dir.x + (dz * inv_len) * dir.y;
    return dot >= kInteractFacingDotMin;
}

[[nodiscard]] usize PickWeightedFormation(const FieldMap& area, bof3::core::GameRand& rng) noexcept {
    if (area.formations.size() <= 1u) return 0u;
    u32 total_weight = 0u;
    for (usize i = 0u; i < area.formations.size(); ++i) {
        total_weight +=
            (i < area.formation_weights.size() && area.formation_weights[i] > 0u) ? area.formation_weights[i] : 1u;
    }
    if (total_weight == 0u) return 0u;
    u32 roll = rng.NextU32() % total_weight;
    for (usize i = 0u; i < area.formations.size(); ++i) {
        const u32 w =
            (i < area.formation_weights.size() && area.formation_weights[i] > 0u) ? area.formation_weights[i] : 1u;
        if (roll < w) return i;
        roll -= w;
    }
    return 0u;
}

void TriggerAreaEncounter(ShellHost& host, const FieldMap& area) {
    std::vector<Enemy> foes{};
    if (!area.formations.empty()) {
        const usize pick = PickWeightedFormation(area, host.Rng());
        for (const u32 idx : area.formations[pick]) {
            if (idx < area.units.size()) foes.push_back(area.units[idx]);
        }
    }
    if (foes.empty() && !area.units.empty()) foes.push_back(area.units.front());
    if (!foes.empty()) host.EnterBattle(0u, foes, false);
}

void HandleWorldMapOutcome(ShellHost& host, u16 world_area_id, const FieldMap* world_map,
                           const world::WorldMapStepResult& res) {
    switch (res.action) {
    case world::WorldMapAction::EnterLocation:
        host.BeginFieldWarpFade(res.target_area, std::format("area{:03d}", res.target_area));
        return;
    case world::WorldMapAction::EnterCamp:
    case world::WorldMapAction::EnterDesertCamp:
        host.EnterCamp(world_area_id);
        return;
    case world::WorldMapAction::EnterFishingSpot:
        (void)host.EnterFishing(res.fishing_spot > 0u ? res.fishing_spot - 1u : 0u);
        return;
    case world::WorldMapAction::EnterFairyVillage:
        host.EnterFairyVillage();
        return;
    case world::WorldMapAction::StartQuestionEncounter:
        if (world_map != nullptr && !world_map->units.empty()) {
            TriggerAreaEncounter(host, *world_map);
        } else {
            constexpr i32 kWorldFallbackHp = 40;
            constexpr i32 kWorldFallbackPwr = 10;
            constexpr i32 kWorldFallbackDef = 5;
            constexpr i32 kWorldFallbackAgl = 8;
            Enemy wild{};
            wild.id = std::max<u32>(1u, res.encounter_slot + 1u);
            wild.name = "Wild Foe";
            wild.hp = kWorldFallbackHp;
            wild.pwr = kWorldFallbackPwr;
            wild.def = kWorldFallbackDef;
            wild.agl = kWorldFallbackAgl;
            const std::array<Enemy, 1> foes{wild};
            host.EnterBattle(static_cast<u16>(res.encounter_slot), foes, false);
        }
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

struct TickInputFrame {
    u32 held = 0u;
    u32 pressed = 0u;
    u32 repeated = 0u;
    f32 move_x = 0.0f;
    f32 move_y = 0.0f;
    f32 look_x = 0.0f;
    f32 look_y = 0.0f;
    f64 fixed_dt = bof3::core::kRetailGameplayDt;
};

void HandleCampAction(ShellHost& host, menu::CampScene& camp, const menu::CampOutcome& out) {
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
        const sim::Entity leader =
            !host.Roster().active_members.empty() ? host.Roster().active_members.front() : host.Roster().leader;
        if (leader != sim::kNullEntity && out.master_id < party::kMasterCount) {
            const auto mid = static_cast<party::MasterId>(out.master_id);
            party::MasterRoster::Enroll(host.Registry(), leader, mid);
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
            const sim::Entity outgoing = roster.active_members.back();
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

void EmitMenuNavigationSfx(ShellHost& host, u32 repeated, u32 pressed) noexcept {
    if ((pressed & sdk::kInputConfirm) != 0u) {
        host.PlaySfxCue(sfx::kConfirm);
    } else if ((pressed & sdk::kInputCancel) != 0u) {
        host.PlaySfxCue(sfx::kCancel);
    } else if ((repeated & (sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        host.PlaySfxCue(sfx::kCursor);
    }
}

void EmitCampMenuSfx(ShellHost& host, menu::CampMenuSfx sfx_kind) noexcept {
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

bool StepOverlaySceneTick(ShellHost& host, SceneVariant& scene, const TickInputFrame& in) {
    if (auto* camp = std::get_if<CampSceneState>(&scene)) {
        if ((in.pressed & sdk::kInputMenu) != 0u) {
            host.PlaySfxCue(sfx::kConfirm);
            host.EnterMenu(menu::CampMenuTab::Item, false);
            return true;
        }
        const f32 ax = ResolveAxis(in.held, sdk::kInputLeft, sdk::kInputRight, in.move_x);
        const f32 ay = ResolveAxis(in.held, sdk::kInputUp, sdk::kInputDown, in.move_y);
        const auto out = camp->scene.Tick(in.fixed_dt, ax, ay, in.pressed, host.Registry(), host.Roster());
        HandleCampAction(host, camp->scene, out);
        return true;
    }
    if (auto* menu_scene = std::get_if<MenuScene>(&scene)) {
        menu::CampMenuBindings bindings{&host.Registry(),
                                        &host.Roster(),
                                        &host.Inventory(),
                                        host.Content(),
                                        &menu_scene->config,
                                        menu_scene->in_dungeon,
                                        false,
                                        host.CanEnterDevRoom() == DevRoomEntryVerdict::Allowed};
        const auto res = menu_scene->camp_menu.Tick(in.repeated, in.pressed, bindings);
        EmitCampMenuSfx(host, menu_scene->camp_menu.LastSfx());
        host.ApplyMenuConfig(menu_scene->config, menu_scene->camp_menu.SelectedFormation());
        if (res == menu::CampMenuResult::EnterDevRoom) {
            (void)host.TryEnterDevRoom();
        } else if (res == menu::CampMenuResult::WarpRequested || res == menu::CampMenuResult::EscapeRequested) {
            host.BeginFieldWarpFade(kDefaultWorldAreaId, "world", {}, true);
        } else if (res != menu::CampMenuResult::Active) {
            host.ReturnToField();
        }
        return true;
    }
    if (auto* inn = std::get_if<InnScene>(&scene)) {
        EmitMenuNavigationSfx(host, in.repeated, in.pressed);
        (void)inn->controller.Tick(in.pressed, host.Registry(), host.Roster(), host.Inventory());
        if (!inn->controller.IsOpen()) host.ReturnToField();
        return true;
    }
    if (auto* shop = std::get_if<ShopScene>(&scene)) {
        EmitMenuNavigationSfx(host, in.repeated, in.pressed);
        if (host.Content() != nullptr)
            shop->controller.Tick(in.repeated, in.pressed, *host.Content(), host.Inventory());
        if (!shop->controller.IsOpen()) host.ReturnToField();
        return true;
    }
    return false;
}

[[nodiscard]] const Placement* FindPlacement(const FieldMap& area, u32 placement_id) noexcept {
    for (const auto& cand : area.placements) {
        if (cand.id == placement_id) return &cand;
    }
    return nullptr;
}

[[nodiscard]] const Placement* ResolvePlacement(const FieldMap& area, const NpcRuntimeState& st) noexcept {
    if (st.placement_index < area.placements.size()) {
        const auto& cand = area.placements[st.placement_index];
        if (cand.id == st.placement_id) return &cand;
    }
    return FindPlacement(area, st.placement_id);
}

void AdvanceWaypointIndex(NpcRuntimeState& st, const Placement& p) noexcept {
    if (p.route_loops) {
        st.waypoint_index = (st.waypoint_index + 1u) % p.waypoints.size();
        return;
    }
    if (!st.reverse) {
        if (st.waypoint_index + 1u >= p.waypoints.size()) {
            st.reverse = true;
            if (st.waypoint_index > 0u) --st.waypoint_index;
        } else {
            ++st.waypoint_index;
        }
        return;
    }
    if (st.waypoint_index == 0u) {
        st.reverse = false;
        ++st.waypoint_index;
    } else {
        --st.waypoint_index;
    }
}

[[nodiscard]] const Placement* FindBestInteractTarget(const FieldMap& area, const FieldStory& story, Vec3 leader_pos,
                                                      u8 facing) noexcept {
    const Placement* best = nullptr;
    f32 best_d2 = kMaxInteractDistSq;
    for (const auto& p : area.placements) {
        if (!p.Active(story, area)) continue;
        if (p.kind == PlacementKind::Entrance || p.kind == PlacementKind::Decoration) continue;
        f32 d2 = 0.0f;
        if (WithinInteractCone(leader_pos, facing, p.position, d2) && d2 < best_d2) {
            best_d2 = d2;
            best = &p;
        }
    }
    return best;
}

void OpenSimpleDialogue(FieldScene& field, const Str& hero_name, StrView text) {
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.speaker = {};
    req.portrait_id = -1;
    req.raw_text = text;
    field.dialogue_box.Open(req, {.hero_name = hero_name});
}

[[nodiscard]] const Item* FindItemById(const GameContent* content, u32 item_id) noexcept {
    if (content == nullptr || item_id == 0u) return nullptr;
    for (const auto& it : content->items) {
        if (it.id == item_id) return &it;
    }
    return nullptr;
}

[[nodiscard]] const Enemy* MatchCatalogEnemyByBoss(const GameContent* content, u32 encounter_id,
                                                   StrView part_name) noexcept {
    if (content == nullptr) return nullptr;
    for (const auto& e : content->enemy_catalog) {
        if (!part_name.empty() && e.name == part_name) return &e;
    }
    for (const auto& e : content->enemy_catalog) {
        if (e.special_id == encounter_id && encounter_id != 0u) return &e;
    }
    return nullptr;
}

[[nodiscard]] std::vector<Enemy>
BuildScenarioBattleFoes(const FieldMap* area, const story::ProgramRegistry<story::boss::BossOverlayProgram>& bosses,
                        const GameContent* content, u32 encounter_id) {
    std::vector<Enemy> foes{};
    if (area != nullptr && !area->scripted_formations.empty()) {
        usize form_idx = 0u;
        for (usize i = 0u; i < area->scripted_slots.size() && i < area->scripted_formations.size(); ++i) {
            if (area->scripted_slots[i] == encounter_id) {
                form_idx = i;
                break;
            }
        }
        for (const u32 unit_idx : area->scripted_formations[form_idx]) {
            if (unit_idx < area->units.size()) foes.push_back(area->units[unit_idx]);
        }
        if (!foes.empty()) return foes;
    }
    constexpr i32 kFallbackBossHp = 90;
    constexpr i32 kFallbackBossPwr = 14;
    constexpr i32 kFallbackBossDef = 6;
    constexpr i32 kFallbackBossAgl = 11;
    if (const auto* bprog = bosses.Find(encounter_id); bprog != nullptr && bprog->part_count > 0u) {
        const usize parts = std::min<usize>(bprog->part_count, story::boss::kMaxBossParts);
        for (usize i = 0u; i < parts; ++i) {
            const StrView pname = bprog->parts[i].name;
            if (const Enemy* cat = MatchCatalogEnemyByBoss(content, encounter_id, pname); cat != nullptr) {
                foes.push_back(*cat);
                continue;
            }
            Enemy part{};
            part.id = std::max<u32>(1u, encounter_id);
            part.name = pname.empty() ? Str{bprog->display_name} : Str{pname};
            part.hp = kFallbackBossHp;
            part.pwr = kFallbackBossPwr;
            part.def = kFallbackBossDef;
            part.agl = kFallbackBossAgl;
            part.boss = true;
            part.special_id = encounter_id;
            foes.push_back(std::move(part));
        }
        if (!foes.empty()) return foes;
    }
    if (area != nullptr && !area->units.empty()) {
        foes.push_back(area->units.front());
        return foes;
    }
    Enemy boss{};
    boss.id = std::max<u32>(1u, encounter_id);
    boss.name = "Boss";
    boss.hp = kFallbackBossHp;
    boss.pwr = kFallbackBossPwr;
    boss.def = kFallbackBossDef;
    boss.agl = kFallbackBossAgl;
    boss.boss = true;
    foes.push_back(std::move(boss));
    return foes;
}

[[nodiscard]] bool IsSaveStatueMessage(StrView text) noexcept {
    return text.find("Record") != StrView::npos || text.find("record") != StrView::npos ||
           text.find("Save") != StrView::npos || text.find("Dragon Statue") != StrView::npos;
}

void OpenPlacementDialogue(FieldScene& field, const FieldMap& area, const Placement& best, const Str& hero_name) {
    const StrView raw = area.messages[*best.message_index];
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.message_index = *best.message_index;
    req.speaker = {};
    req.portrait_id = -1;
    req.raw_text = raw;
    if (*best.message_index < area.message_choices.size()) {
        req.choices = area.message_choices[*best.message_index];
    }
    if (IsSaveStatueMessage(raw)) {
        if (req.choices.empty()) req.choices = {"Yes", "No"};
        field.pending_dialogue_action = FieldDialogueAction::SaveStatue;
        field.pending_dialogue_param = best.value > 0u ? best.value : 1u;
    } else if (!req.choices.empty()) {
        field.pending_dialogue_action = FieldDialogueAction::StoryChoice;
    }
    field.dialogue_box.Open(req, {.hero_name = hero_name});
}

void SyncPartyPosArray(FieldScene& field, bool update_prev, bool dashing = false) noexcept {
    constexpr f32 kMoveEpsSq = 1e-6f;
    const auto party = field.controller.Party();
    for (usize i = 0u; i < field::kMaxFieldPartySlots; ++i) {
        if (update_prev) {
            field.prev_party_pos[i] = field.curr_party_pos[i];
            field.party_move_mode[i] = 0u;
        }
        if (i < party.size()) {
            field.curr_party_pos[i] = party[i].position;
            if (!update_prev) {
                const f32 dx = field.curr_party_pos[i].x - field.prev_party_pos[i].x;
                const f32 dz = field.curr_party_pos[i].z - field.prev_party_pos[i].z;
                const u8 move_mode = dashing ? 2u : 1u;
                field.party_move_mode[i] = ((dx * dx + dz * dz) > kMoveEpsSq) ? move_mode : 0u;
            }
        }
    }
}

void SnapshotNpcPrevPositions(FieldScene& field) noexcept {
    for (auto& st : field.npc_states) {
        st.prev_position = st.position;
    }
}

void AppendPartyMemberEntity(sim::EntityStore& reg, party::PartyRoster& roster, const bof3::core::CatalogView& catalog,
                             u32 char_id, StrView name, StrView slug, i64 level = 1) {
    for (const sim::Entity e : roster.active_members) {
        if (const auto* id = reg.try_get<CharacterIdentity>(e); id != nullptr && id->character_id == char_id) return;
    }
    const sim::Entity e = reg.create();
    CharacterIdentity ident{};
    ident.character_id = char_id;
    ident.joined = true;
    ident.name.fill('\0');
    const usize n = std::min<usize>(name.size(), CharacterIdentity::kNameCapacity - 1u);
    std::memcpy(ident.name.data(), name.data(), n);
    reg.emplace<CharacterIdentity>(e, ident);
    reg.emplace<Combatant>(e, Combatant{.slot = static_cast<u32>(roster.ActiveCount()), .is_ally = true});
    constexpr i64 kDefaultMemberHp = 45;
    constexpr i64 kDefaultMemberAp = 12;
    constexpr i64 kDefaultMemberPwr = 12;
    constexpr i64 kDefaultMemberDef = 9;
    constexpr i64 kDefaultMemberAgl = 10;
    constexpr i64 kDefaultMemberInt = 9;
    constexpr f64 kDefaultMemberAccuracy = 100.0;
    constexpr usize kMaxActivePartySize = 3u;

    const auto step = party::GrowthService::QueryStep(catalog, slug, std::max<i64>(1, level));
    party::BaseAttributes base{};
    base.max_hp = step.hp > 0 ? step.hp : kDefaultMemberHp;
    base.max_ap = step.ap > 0 ? step.ap : kDefaultMemberAp;
    base.power = step.power > 0 ? step.power : kDefaultMemberPwr;
    base.defense = step.defense > 0 ? step.defense : kDefaultMemberDef;
    base.agility = step.agility > 0 ? step.agility : kDefaultMemberAgl;
    base.intelligence = step.intelligence > 0 ? step.intelligence : kDefaultMemberInt;
    base.level = std::max<i64>(1, level);
    reg.emplace<party::BaseAttributes>(e, base);

    party::ResolvedAttributes attrs{};
    attrs.max_hp = base.max_hp;
    attrs.max_ap = base.max_ap;
    attrs.power = base.power;
    attrs.defense = base.defense;
    attrs.agility = base.agility;
    attrs.intelligence = base.intelligence;
    attrs.level = base.level;
    attrs.accuracy = kDefaultMemberAccuracy;
    reg.emplace<party::ResolvedAttributes>(e, attrs);
    reg.emplace<party::Vitals>(e, party::Vitals{.hp = attrs.max_hp, .ap = attrs.max_ap});
    reg.emplace<bof3::party::CharacterProgression>(e);
    reg.emplace<bof3::party::EquipmentLoadout>(e);
    (void)party::AddPartyMember(roster, e, roster.ActiveCount() < kMaxActivePartySize);
}

void StepNpcFacingForInteract(FieldScene& field, u32 placement_id, f32 leader_x) noexcept {
    for (auto& st : field.npc_states) {
        if (st.placement_id == placement_id) {
            st.facing_left = (leader_x < st.position.x);
            return;
        }
    }
}

[[nodiscard]] bool IsTitleMovieOrFade(const ui::title::TitleOverlay& ov) noexcept {
    if (ov.Stage() == ui::title::TitleStage::LogoFmv || ov.Stage() == ui::title::TitleStage::OpeningFmv) return true;
    return ov.Stage() == ui::title::TitleStage::TitleScreen && ov.AnimPhase() == ui::title::TitleAnimPhase::FadeOut;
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

void StepFairyVillageInput(ShellHost& host, FairyVillageScene& village, const TickInputFrame& in) {
    constexpr usize kFairyJobCount = 5u;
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
            const auto next_job = static_cast<field::FairyJob>((static_cast<usize>(f.job) + 1u) % kFairyJobCount);
            (void)village.controller.AssignJob(f.id, next_job);
            host.PlaySfxCue(sfx::kConfirm);
        }
    }
    village.controller.StepTicks(1u, &host.Inventory());
}

bool StepWorldOrMinigameTick(ShellHost& host, SceneVariant& scene, const TickInputFrame& in) {
    if (auto* wm = std::get_if<WorldMapScene>(&scene)) {
        const u16 warea = wm->world_area_id;
        const f32 ax = ResolveAxis(in.held, sdk::kInputLeft, sdk::kInputRight, in.move_x);
        const f32 az = ResolveAxis(in.held, sdk::kInputUp, sdk::kInputDown, in.move_y);
        const auto res = wm->controller.Step({.move_x = ax, .move_z = az, .pressed_mask = in.pressed}, in.fixed_dt,
                                             &host.Rng(), &host.Bus());
        HandleWorldMapOutcome(host, warea, wm->controller.ActiveFieldMap(), res);
        return true;
    }
    if (auto* fishing = std::get_if<FishingScene>(&scene)) {
        if ((in.pressed & sdk::kInputMenu) != 0u) {
            host.PlaySfxCue(sfx::kCancel);
            host.ReturnToField();
            return true;
        }
        const auto prev_phase = fishing->controller.Phase();
        const u8 tech_btn = ResolveFishingTechButton(in.pressed);
        if (tech_btn != 0u) host.PlaySfxCue(sfx::kCursor);
        const f32 ax = ResolveAxis(in.held, sdk::kInputLeft, sdk::kInputRight, in.move_x);
        const f32 ay = ResolveAxis(in.held, sdk::kInputUp, sdk::kInputDown, in.move_y);
        fishing->controller.Step(
            {.axis_x = ax, .axis_y = ay, .pressed_mask = in.pressed, .held_mask = in.held, .tech_button = tech_btn},
            static_cast<f32>(in.fixed_dt), &host.Bus());
        if (fishing->controller.Phase() != prev_phase) {
            host.PlaySfxCue(fishing->controller.Phase() == field::FishingPhase::CatchCard ? sfx::kVictory
                                                                                          : sfx::kConfirm);
        }
        return true;
    }
    if (auto* village = std::get_if<FairyVillageScene>(&scene)) {
        if ((in.pressed & (sdk::kInputCancel | sdk::kInputMenu)) != 0u) {
            host.PlaySfxCue(sfx::kCancel);
            host.ReturnToField();
            return true;
        }
        StepFairyVillageInput(host, *village, in);
        return true;
    }
    return false;
}

} // namespace

ShellHost::ShellHost() {
    m_render.PreReserve();
    m_scenario_host.actions.reserve(kInitialScenarioActions);
    m_scenario_host.flags.reserve(kInitialScenarioFlags);
    m_actor_script_host.events.reserve(kInitialActorScriptEvents);
    for (auto& card : m_memcards) {
        card = save::MakeBlankMemoryCard();
    }
    HydrateDefaultSpuBank();
    RegisterAllOverlays();
    EnsureDefaultParty();
    EnterTitle(nullptr);
}

ShellHost::~ShellHost() {
    Unload(m_services, false);
}

bool ShellHost::Load(const sdk::HostServiceTable* services, bool is_reload) {
    m_services = services;
    AttachContentFromServices(services);
    EnsureDefaultParty();
    InitializeModdingAndAudio(services);
    m_render.ReleaseRetainedMeshes(services);
    m_render.uploaded_stamps.clear();
    m_ui_presenter.Unload(services);
    if (m_content != nullptr && sdk::SupportsRender(services)) {
        (void)m_ui_presenter.Upload(services, *m_content);
    }
    if (is_reload) {
        ++m_reload_count;
    } else {
        EnterTitle(nullptr);
    }
    EmitFrameHud(services);
    return true;
}

void ShellHost::Quiesce(const sdk::HostServiceTable* services, bool /*is_reload*/) noexcept {
    CloseVideoStream(services);
}

void ShellHost::Unload(const sdk::HostServiceTable* services, bool /*is_reload*/) noexcept {
    CloseVideoStream(services);
    m_ui_presenter.Unload(services);
    m_spu_attached = false;
    m_services = nullptr;
    m_render.ReleaseRetainedMeshes(services);
    m_render.uploaded_stamps.clear();
}

SceneKind ShellHost::ActiveSceneKind() const noexcept {
    const usize idx = m_scene.index();
    return idx <= static_cast<usize>(SceneKind::FairyVillage) ? static_cast<SceneKind>(idx) : SceneKind::Title;
}

const char* ShellHost::ActiveModeName() const noexcept {
    if (const auto* title = std::get_if<TitleScene>(&m_scene)) {
        return TitleStageName(title->overlay.Stage());
    }
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        return field->dialogue_box.Active() ? "Dialogue" : "Field";
    }
    const auto idx = static_cast<usize>(ActiveSceneKind());
    return idx < kSceneKindNames.size() ? kSceneKindNames[idx] : "Title";
}

void ShellHost::SetPrecisionPolicy(bof3::core::PrecisionPolicy policy) noexcept {
    m_precision = policy;
    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        field->controller.SetPrecisionPolicy(policy);
    }
}

bool ShellHost::SetPrecisionFromName(StrView name) noexcept {
    const auto parsed = bof3::core::ParseQuantizationMode(name);
    if (!parsed.has_value()) return false;
    SetPrecisionMode(*parsed);
    return true;
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
void ShellHost::StepNpcPatrols(FieldScene& field, const FieldMap& area, f64 fixed_dt) {
    if (field.patrol_npc_indices.empty()) return;
    const f32 dt_f = static_cast<f32>(fixed_dt);
    for (const u32 npc_idx : field.patrol_npc_indices) {
        if (npc_idx >= field.npc_states.size()) continue;
        auto& st = field.npc_states[npc_idx];
        const Placement* p = ResolvePlacement(area, st);
        if (p == nullptr || p->waypoints.size() < 2u || p->speed <= 0.0f) continue;
        if (st.pause_timer > 0.0f) {
            st.pause_timer = std::max(0.0f, st.pause_timer - dt_f);
            continue;
        }
        const Vec2 target = p->waypoints[st.waypoint_index % p->waypoints.size()];
        const f32 dx = target.x - st.position.x;
        const f32 dz = target.y - st.position.y;
        const f32 dist = std::sqrt(dx * dx + dz * dz);
        const f32 step = p->speed * dt_f;
        if (dist <= step || dist < kPatrolArrivalEpsilon) {
            st.position = target;
            st.pause_timer = p->pause_seconds;
            AdvanceWaypointIndex(st, *p);
        } else {
            st.position.x += (dx / dist) * step;
            st.position.y += (dz / dist) * step;
            st.facing_left = (dx < 0.0f);
        }
    }
}

void ShellHost::StepFieldActorScripts(FieldScene& field, const FieldMap& area) {
    if (field.script_npc_indices.empty()) return;
    m_actor_script_host.party_position = field.controller.Leader().position;
    m_actor_script_host.leader_facing = field.controller.Leader().facing;
    m_actor_script_host.message_busy = field.dialogue_box.Active();
    m_actor_script_host.prim_emitter = &m_render.emitter;
    for (const u32 npc_idx : field.script_npc_indices) {
        if (npc_idx >= field.npc_states.size()) continue;
        auto& st = field.npc_states[npc_idx];
        if (st.script_state.ended) continue;
        const Placement* p = ResolvePlacement(area, st);
        if (p == nullptr || p->script_program.empty()) continue;
        m_actor_script_host.events.clear();
        (void)script::ActorScriptVM::Step(p->script_program, st.script_state, m_actor_script_host);
        st.position = Vec2{st.script_state.position.x, st.script_state.position.z};
        st.facing_left = (st.script_state.direction >= kFacingLeftDirMin);
        for (const auto& ev : m_actor_script_host.events) {
            if (ev.kind == script::ActorScriptEvent::Kind::PlaySe) {
                PlaySfxCue(static_cast<u8>(ev.param_a & kByteMask));
            } else if (ev.kind == script::ActorScriptEvent::Kind::WarpArea) {
                const u16 dst = static_cast<u16>(ev.param_a);
                BeginFieldWarpFade(dst, std::format("area{:03d}", dst), ev.target_pos, false);
                return;
            }
        }
    }
}

void ShellHost::SyncScenarioHostFromShell(const FieldScene* field, u32 pressed_mask) noexcept {
    auto& st = m_scenario_state;
    st.scenario_id = static_cast<u8>(m_active_scenario_id & kByteMask);
    st.step = static_cast<u8>(m_scene_step & kByteMask);
    st.area_id = field != nullptr ? field->area_id : m_current_area_index;
    st.party_size = static_cast<u32>(m_roster.ActiveCount());
    st.pressed_mask = pressed_mask;
    st.fade_busy = m_fade.active;
    st.message_busy = field != nullptr && field->dialogue_box.Active();
    st.battle_busy = ActiveSceneKind() == SceneKind::Battle;
    m_scenario_host.state = st;
    m_scenario_host.prim_emitter = &m_render.emitter;
    m_scenario_host.actions.clear();
}

void ShellHost::ApplyStoryPartySetup(u32 preset_id) {
    EnsureDefaultParty();
    struct CompanionPreset {
        u32 char_id;
        StrView name;
        StrView slug;
    };
    constexpr std::array<CompanionPreset, kPartySpriteSlotCount> kCompanionPresets{{
        {0u, "Ryu", "ryu"},
        {2u, "Rei", "rei"},
        {3u, "Teepo", "teepo"},
        {1u, "Nina", "nina"},
        {4u, "Momo", "momo"},
        {6u, "Garr", "garr"},
        {5u, "Peco", "peco"},
    }};
    constexpr u32 kCharIdNina = 1u;
    constexpr u32 kCharIdGarr = 6u;
    const i64 era_level = (m_active_scenario_id >= story::kScenarioIdAdultTimeskip) ? 18 : 1;
    if (preset_id >= 1u && preset_id < kCompanionPresets.size()) {
        const auto& p = kCompanionPresets[preset_id];
        AppendPartyMemberEntity(m_world.Registry(), m_roster, m_catalog_view, p.char_id, p.name, p.slug, era_level);
    } else if (preset_id >= kCompanionPresets.size()) {
        AppendPartyMemberEntity(m_world.Registry(), m_roster, m_catalog_view, kCharIdNina, "Nina", "nina", era_level);
        AppendPartyMemberEntity(m_world.Registry(), m_roster, m_catalog_view, kCharIdGarr, "Garr", "garr", era_level);
    }
    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        SyncFieldPartyForms(*field);
    }
}

[[nodiscard]] StrView ResolveAreaMessage(const FieldMap* area, u32 msg_idx) noexcept {
    if (area != nullptr && msg_idx < area->messages.size() && !area->messages[msg_idx].empty()) {
        return area->messages[msg_idx];
    }
    return "The story unfolds...";
}

[[nodiscard]] u64 ResolveScoreTrackId(const GameContent* content, u32 score_idx) noexcept {
    if (content != nullptr && score_idx < content->score_media_ids.size()) {
        return content->score_media_ids[score_idx];
    }
    return score_idx;
}

void PlayAudioScoreTrack(const sdk::HostServiceTable* services, const GameContent* content, u32 score_idx, bool loop,
                         u64& active_track) noexcept {
    if (!sdk::SupportsAudio(services) || services->audio->play_music == nullptr) return;
    if (const u64 tid = ResolveScoreTrackId(content, score_idx); tid != 0u) {
        (void)services->audio->play_music(services->host, tid, 1.0f, loop);
        active_track = tid;
    }
}

bool ShellHost::ExecuteSingleScenarioAction(const story::ScenarioAction& act, FieldScene* field) {
    switch (act.kind) {
    case story::ScenarioAction::Kind::WarpArea: {
        const u16 dst = static_cast<u16>(act.area_id);
        const Opt<Vec3> pos = (act.param_a != 0u || act.param_b != 0u)
                                  ? Opt<Vec3>{Vec3{static_cast<f32>(act.param_a), 0.0f, static_cast<f32>(act.param_b)}}
                                  : Opt<Vec3>{};
        BeginFieldWarpFade(dst, std::format("area{:03d}", dst), pos, false);
        return true;
    }
    case story::ScenarioAction::Kind::StartBattle: {
        const auto foes = BuildScenarioBattleFoes(m_current_area, m_bosses, m_content, act.param_a);
        EnterBattle(static_cast<u16>(act.param_a), foes, true);
        return true;
    }
    case story::ScenarioAction::Kind::RequestMessage:
        if (field != nullptr) OpenSimpleDialogue(*field, m_hero_name, ResolveAreaMessage(m_current_area, act.param_a));
        return false;
    case story::ScenarioAction::Kind::FadeOut:
    case story::ScenarioAction::Kind::FadeIn: {
        const bool out = act.kind == story::ScenarioAction::Kind::FadeOut;
        m_fade.active = true;
        m_fade.fading_out = out;
        m_fade.fade_only = true;
        m_fade.alpha = out ? 0.0f : 1.0f;
        m_game_clock.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
        return false;
    }
    case story::ScenarioAction::Kind::PlayBgm:
        PlayAudioScoreTrack(m_services, m_content, act.param_a, true, m_active_music_track);
        return false;
    case story::ScenarioAction::Kind::PlaySe:
        PlaySfxCue(static_cast<u8>(act.param_a & kByteMask));
        return false;
    case story::ScenarioAction::Kind::StartXa:
        PlayAudioScoreTrack(m_services, m_content, act.param_a, false, m_active_music_track);
        PlaySfxCue(static_cast<u8>(act.param_a & kByteMask));
        return false;
    case story::ScenarioAction::Kind::SetFlag:
        if (act.param_b != 0u)
            m_flags.Set(act.param_a);
        else
            m_flags.Clear(act.param_a);
        return false;
    case story::ScenarioAction::Kind::SetupParty:
        ApplyStoryPartySetup(act.param_a);
        return false;
    case story::ScenarioAction::Kind::SetCellPalette:
        m_render.emitter.CellSetPalette(static_cast<u16>(act.param_a), static_cast<u16>(act.param_b),
                                        static_cast<u16>(act.param_c));
        return false;
    case story::ScenarioAction::Kind::ShakeCamera:
        if (field != nullptr) {
            const f32 amp = std::max<f32>(1.0f, static_cast<f32>(act.param_a)) * kCameraShakeOffset;
            const f32 sign = (m_tick_count & 1u) == 0u ? 1.0f : -1.0f;
            const Vec3 cur = field->controller.Camera().Target();
            field->controller.Camera().SnapCut(Vec3{cur.x + sign * amp, cur.y, cur.z - sign * amp});
        }
        return false;
    case story::ScenarioAction::Kind::AdvanceScenario:
        RunScenarioInit(act.param_a > 0u ? act.param_a : (m_active_scenario_id + 1u));
        return true;
    default:
        return false;
    }
}

void ShellHost::ExecuteScenarioActions(FieldScene* field) {
    m_scenario_state = m_scenario_host.state;
    m_scene_step = m_scenario_state.step;
    m_story.scene = m_scene_number;
    m_story.step = m_scene_step;
    if (m_scenario_host.actions.empty()) return;

    const auto actions = m_scenario_host.actions;
    for (const auto& act : actions) {
        if (ExecuteSingleScenarioAction(act, field)) return;
    }
}

void ShellHost::RunScenarioInit(u32 scenario_id) {
    m_active_scenario_id = scenario_id;
    m_scene_number = scenario_id;
    m_scene_step = 0u;
    m_story.scene = m_scene_number;
    m_story.step = 0u;
    m_scenario_state.scenario_id = static_cast<u8>(scenario_id & kByteMask);
    m_scenario_state.step = 0u;
    m_scenario_state.sub_step = 0u;
    if (scenario_id == story::kScenarioIdEndingCredits) {
        m_ending_credits_active = true;
        m_ending_credits_ticks = 0u;
    } else if (scenario_id == story::kScenarioIdNewGamePlus) {
        m_ending_credits_active = false;
        m_flags.Set(story::kScenarioIdNewGamePlus);
    }
    auto* field = std::get_if<FieldScene>(&m_scene);
    if (field != nullptr) {
        SyncFieldPartyForms(*field);
    }
    SyncScenarioHostFromShell(field, 0u);
    if (const auto* scen = m_scenarios.Find(scenario_id); scen != nullptr && scen->on_init != nullptr) {
        scen->on_init(m_scenario_host);
        ExecuteScenarioActions(field);
    }
}

void ShellHost::InteractWithChest(FieldScene& field, const Placement& chest) {
    PlaySfxCue(sfx::kChest);
    if (const Item* item = FindItemById(m_content, chest.value); item != nullptr) {
        const ::core::StrID stack_key(std::format("item.{}.{}", item->category, item->id));
        (void)party::AddStack(m_inventory, stack_key, 1);
        OpenSimpleDialogue(field, m_hero_name, "Obtained " + item->name + "!");
        return;
    }
    const u32 zenny = chest.value > 0u ? chest.value : 50u;
    m_inventory.currency += static_cast<i64>(zenny);
    OpenSimpleDialogue(field, m_hero_name, "Found " + std::to_string(zenny) + " Zenny!");
}

bool ShellHost::TryFieldInteract(FieldScene& field, const FieldMap& area) {
    const Vec3 lp = field.controller.Leader().position;
    const Placement* best = FindBestInteractTarget(area, m_story, lp, field.controller.Leader().facing);
    if (best == nullptr) return false;

    if (IsDevRoomArea(field.area_id)) {
        StepNpcFacingForInteract(field, best->id, lp.x);
        return HandleDevRoomInteract(field, *best);
    }

    if (best->kind == PlacementKind::Chest) {
        const u32 flag_bit = kChestFlagBase + (u32{field.area_id} * 32u + (best->id & 31u));
        if (m_flags.Test(flag_bit)) return false;
        m_flags.Set(flag_bit);
        InteractWithChest(field, *best);
        return true;
    }
    if (best->kind == PlacementKind::Shop && m_content != nullptr) {
        EnterShop(best->value, *m_content);
        return true;
    }
    if (best->kind == PlacementKind::Inn) {
        EnterInn(menu::InnOffer{.base_cost = std::max<u32>(kMinInnCost, best->value)});
        return true;
    }
    if (best->kind == PlacementKind::Gene) {
        m_flags.Set(kGeneFlagBase + (best->value & kGeneSlotMask));
        PlaySfxCue(sfx::kChest);
        OpenSimpleDialogue(field, m_hero_name, "Discovered a Dragon Gene!");
        return true;
    }
    if (!best->script_program.empty()) {
        for (auto& st : field.npc_states) {
            if (st.placement_id == best->id) {
                st.script_state.ended = false;
                st.script_state.pc = 0u;
                st.script_state.script_active = true;
                break;
            }
        }
        StepFieldActorScripts(field, area);
        if (!best->message_index.has_value()) return true;
    }
    if (!best->message_index.has_value() || *best->message_index >= area.messages.size() ||
        area.messages[*best->message_index].empty()) {
        return false;
    }
    StepNpcFacingForInteract(field, best->id, lp.x);
    OpenPlacementDialogue(field, area, *best, m_hero_name);
    return true;
}

void ShellHost::CheckFieldPortalsAndMusic(FieldScene& field, const FieldMap& area) {
    const Vec3 lp = field.controller.Leader().position;
    if (const MusicZone* mz = area.Zone({lp.x, lp.z}); mz != nullptr) {
        const u32 track = mz->Track(m_story, m_chapter);
        if (track != field.active_music_zone_track) {
            field.active_music_zone_track = track;
            PlayAreaMusic(area, {lp.x, lp.z});
        }
    }
    ApplyZoneEncounterRate(field, area, {lp.x, lp.z});
    if (m_fade.active) return;
    for (const auto& p : area.placements) {
        if (p.kind != PlacementKind::Warp || !p.Active(m_story, area)) continue;
        const f32 dx = p.position.x - lp.x;
        const f32 dz = p.position.y - lp.z;
        if (dx * dx + dz * dz <= kWarpTriggerDistSq) {
            PlaySfxCue(sfx::kPortal);
            if (p.return_to_previous) {
                BeginFieldWarpFade(kDefaultWorldAreaId, "world", {}, true);
            } else {
                const u16 dst = static_cast<u16>(p.value);
                BeginFieldWarpFade(dst, std::format("area{:03d}", dst), Vec3{p.destination.x, 0.0f, p.destination.y},
                                   false);
            }
            return;
        }
    }
}

void ShellHost::StepFadeTick(f64 fixed_dt) {
    if (!m_fade.active) return;
    const f32 delta = static_cast<f32>(fixed_dt) * kFadeRatePerSec;
    if (m_fade.fading_out) {
        m_fade.alpha = std::min(1.0f, m_fade.alpha + delta);
        if (m_fade.alpha >= 1.0f) {
            m_fade.fading_out = false;
            if (m_fade.fade_only) {
                m_fade.active = false;
                m_fade.fade_only = false;
                m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
                return;
            }
            if (m_fade.to_world_map) {
                (void)EnterWorldMap(m_fade.target_area, nullptr, nullptr);
            } else {
                EnterField(m_fade.target_area, m_fade.target_slug, m_fade.target_pos);
            }
            m_game_clock.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
        }
    } else {
        m_fade.alpha = std::max(0.0f, m_fade.alpha - delta);
        if (m_fade.alpha <= 0.0f) {
            m_fade.active = false;
            m_fade.fade_only = false;
            m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
        }
    }
}

void ShellHost::StepFieldDialogue(FieldScene& field, u32 repeated, u32 pressed, f64 fixed_dt) {
    EmitMenuNavigationSfx(*this, repeated, pressed);
    dialogue::BoxConfig cfg = field.dialogue_box.Config();
    cfg.message_speed = m_message_speed;
    field.dialogue_box.SetConfig(cfg);
    (void)field.dialogue_box.Tick(fixed_dt, repeated, pressed);
    if (field.dialogue_box.Active()) return;

    const i32 choice = field.dialogue_box.LastChoice();
    field.last_dialogue_choice = choice;
    const auto action = field.pending_dialogue_action;
    const u32 param = field.pending_dialogue_param;
    field.pending_dialogue_action = FieldDialogueAction::None;
    field.pending_dialogue_param = 0u;
    if (action == FieldDialogueAction::SaveStatue && choice == 0) {
        (void)SaveToSlot(std::clamp<u32>(param, 1u, static_cast<u32>(save::kPs1MemCardSlotCount)));
        OpenSimpleDialogue(field, m_hero_name, "Recorded your adventure.");
    } else if (action == FieldDialogueAction::InnConfirm && choice == 0) {
        EnterInn(menu::InnOffer{.base_cost = std::max<u32>(kMinInnCost, param)});
    } else if (action == FieldDialogueAction::StoryChoice && choice >= 0) {
        m_scenario_state.script_vars[0] = static_cast<u8>(static_cast<u32>(choice) & kByteMask);
    } else if (action == FieldDialogueAction::DevRoomExitConfirm && choice == 0) {
        ExitDevRoom();
    }
}

void ShellHost::StepFieldScenarioAndArea(FieldScene& field, u32 pressed) {
    if (const auto* scen = m_scenarios.Find(m_active_scenario_id); scen != nullptr) {
        SyncScenarioHostFromShell(&field, pressed);
        const Vec3 lp = field.controller.Leader().position;
        const auto tx = static_cast<u16>(std::max(0.0f, std::floor(lp.x)));
        const auto tz = static_cast<u16>(std::max(0.0f, std::floor(lp.z)));
        if (scen->probe_position != nullptr && (tx != field.last_probe_tile_x || tz != field.last_probe_tile_z)) {
            field.last_probe_tile_x = tx;
            field.last_probe_tile_z = tz;
            (void)scen->probe_position(m_scenario_host, tx, tz);
        }
        if (scen->on_frame != nullptr) scen->on_frame(m_scenario_host);
        ExecuteScenarioActions(&field);
        if (!std::holds_alternative<FieldScene>(m_scene)) return;
    }
    if (const auto* area_prog = m_areas.Find(field.area_id); area_prog != nullptr && area_prog->on_tick != nullptr) {
        const Vec3 lp = field.controller.Leader().position;
        story::AreaScriptContext actx{};
        actx.area_id = field.area_id;
        actx.frame_count = static_cast<u32>(m_tick_count);
        actx.player_cell_x = static_cast<i32>(std::floor(lp.x));
        actx.player_cell_y = static_cast<i32>(std::floor(lp.z));
        actx.prim_emitter = &m_render.emitter;
        area_prog->on_tick(actx);
        if (actx.camera_locked) {
            field.controller.Camera().Reset(lp, actx.camera_yaw, actx.camera_pitch);
        }
    }
}

namespace {

[[nodiscard]] ::core::StrID FindBerryItemKey(const GameContent* content) {
    if (content != nullptr) {
        for (const auto& it : content->items) {
            if (it.name.find("Berr") != Str::npos || it.name.find("Apple") != Str::npos) {
                return ::core::StrID(std::format("item.{}.{}", it.category, it.id));
            }
        }
    }
    return ::core::StrID("item.0.1");
}

void ApplyPersonalActionHits(ShellHost& host, FieldScene& field, const FieldMap& area,
                             Span<const field::PersonalActionHitResult> hits) {
    constexpr f32 kHitMatchDistSq = 2.5f;
    for (const auto& hit : hits) {
        if (hit.unlocked_chest) {
            for (const auto& p : area.placements) {
                if (p.kind != PlacementKind::Chest) continue;
                const f32 dx = p.position.x - hit.hit_cell.x;
                const f32 dz = p.position.y - hit.hit_cell.y;
                if ((dx * dx + dz * dz) > kHitMatchDistSq) continue;
                const u32 flag_bit = kChestFlagBase + (u32{field.area_id} * 32u + (p.id & 31u));
                if (!host.Flags().Test(flag_bit)) {
                    host.Flags().Set(flag_bit);
                    host.PlaySfxCue(sfx::kChest);
                    if (const Item* item = FindItemById(host.Content(), p.value); item != nullptr) {
                        const ::core::StrID key(std::format("item.{}.{}", item->category, item->id));
                        (void)party::AddStack(host.Inventory(), key, 1);
                        OpenSimpleDialogue(field, host.HeroName(), "Unlocked " + item->name + "!");
                    } else {
                        const u32 zenny = p.value > 0u ? p.value : 50u;
                        host.Inventory().currency += static_cast<i64>(zenny);
                        OpenSimpleDialogue(field, host.HeroName(), "Unlocked " + std::to_string(zenny) + " Zenny!");
                    }
                    break;
                }
            }
        }
        if (hit.forage_berries) {
            (void)party::AddStack(host.Inventory(), FindBerryItemKey(host.Content()), 1);
            host.PlaySfxCue(sfx::kChest);
            OpenSimpleDialogue(field, host.HeroName(), "Foraged Berries!");
        } else if (hit.forage_caterpillar) {
            host.PlaySfxCue(sfx::kCancel);
            OpenSimpleDialogue(field, host.HeroName(), "A caterpillar fell out!");
        }
        if (hit.bonus_coins > 0u) {
            host.Inventory().currency += static_cast<i64>(hit.bonus_coins);
            host.PlaySfxCue(sfx::kChest);
            OpenSimpleDialogue(field, host.HeroName(), std::format("Found {} Zenny!", hit.bonus_coins));
        }
        if (hit.pushed_rock) {
            const u8 facing = field.controller.Leader().facing;
            const Vec2 dir = kFacingDirs[facing & 7u];
            for (auto& st : field.npc_states) {
                const Placement* p = ResolvePlacement(area, st);
                if (p == nullptr || !p->blocks_walk) continue;
                const f32 dx = st.position.x - hit.hit_cell.x;
                const f32 dz = st.position.y - hit.hit_cell.y;
                if ((dx * dx + dz * dz) <= kHitMatchDistSq &&
                    field.controller.TryPushRock(area, st.position, facing, field.controller.Leader().height_fixed)) {
                    st.position.x += dir.x;
                    st.position.y += dir.y;
                    host.PlaySfxCue(sfx::kLeaderAction);
                    break;
                }
            }
        }
    }
}

void SyncRosterOnLeaderSwitch(ShellHost& host) noexcept {
    auto& active = host.Roster().active_members;
    if (active.size() < 2u) return;
    std::ranges::rotate(active, active.begin() + 1);
    host.Roster().leader = active.front();
    auto& reg = host.Registry();
    for (usize i = 0u; i < active.size(); ++i) {
        if (auto* comb = reg.try_get<Combatant>(active[i])) {
            comb->slot = static_cast<u32>(i);
        }
    }
    host.PlaySfxCue(sfx::kLeaderAction);
}

} // namespace

void ShellHost::StepFieldTick(FieldScene& field, u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y,
                              f32 look_x, f32 look_y, f64 fixed_dt) {
    SyncPartyPosArray(field, true);
    SnapshotNpcPrevPositions(field);
    if (field.dialogue_box.Active()) {
        StepFieldDialogue(field, repeated, pressed, fixed_dt);
        return;
    }
    if ((pressed & sdk::kInputMenu) != 0u) {
        EnterMenu(menu::CampMenuTab::Item, true);
        return;
    }
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    if ((pressed & sdk::kInputConfirm) != 0u && TryFieldInteract(field, area)) {
        return;
    }
    const field::FieldInput fi = BuildFieldInput(held, pressed, move_x, move_y, look_x, look_y,
                                                 field.controller.Camera(), m_precision, m_autorun);
    if (fi.personal_action) PlaySfxCue(sfx::kLeaderAction);
    const field::FieldTickReport report = field.controller.Tick(m_world, area, fi);
    if (report.leader_switched) SyncRosterOnLeaderSwitch(*this);
    if (!report.personal_hits.empty()) ApplyPersonalActionHits(*this, field, area, report.personal_hits);
    SyncPartyPosArray(field, false, fi.dash);
    StepNpcPatrols(field, area, fixed_dt);

    m_render.emitter.BeginFrame();
    StepFieldActorScripts(field, area);
    if (!std::holds_alternative<FieldScene>(m_scene)) return;
    if (!IsDevRoomArea(field.area_id)) {
        StepFieldScenarioAndArea(field, pressed);
        if (!std::holds_alternative<FieldScene>(m_scene)) return;
    }

    CheckFieldPortalsAndMusic(field, area);
    if (!IsDevRoomArea(field.area_id) && report.swirl_completed && !area.units.empty()) {
        TriggerAreaEncounter(*this, area);
    }
}

void ShellHost::StepTitleSceneTick(TitleScene& title, u32 repeated, u32 pressed) {
    EmitMenuNavigationSfx(*this, repeated, pressed);
    const bool prev_mono = m_mono_sound;
    const auto out = title.overlay.Tick(repeated, pressed, m_hero_name, title.config);
    m_window_style = title.config.window_style;
    m_window_clut = title.config.window_clut;
    m_message_speed = title.config.message_speed;
    m_autorun = title.config.autorun;
    m_mono_sound = title.config.mono_sound;
    m_controller_preset = title.config.controller_preset;
    if (m_mono_sound != prev_mono) SyncAudioMix();
    m_game_clock.SetMode(IsTitleMovieOrFade(title.overlay) ? bof3::core::TickMode::MovieOrFade60Hz
                                                           : bof3::core::TickMode::Gameplay30Hz);
    if (out.result == ui::title::TitleFlowResult::EnterNewGame) {
        m_scene_number = kOpeningDaunaScene;
        m_scene_step = 0u;
        m_story.scene = m_scene_number;
        m_story.step = m_scene_step;
        m_active_scenario_id = story::kScenarioIdDaunaMine;
        m_scenario_state = {};
        m_scenario_state.scenario_id = static_cast<u8>(m_active_scenario_id);
        m_scenario_state.step = 0u;
        EnterField(kDaunaMineAreaId, "area024");
    } else if (out.result == ui::title::TitleFlowResult::LoadSaveSlot) {
        const usize port_idx = out.load_port == save::MemoryCardPort::Port2 ? 1u : 0u;
        const auto card_bytes = title.overlay.MemoryCards().CardBytes(out.load_port);
        if (card_bytes.size() == save::kPs1MemCardSize) {
            m_memcards[port_idx].assign(card_bytes.begin(), card_bytes.end());
        }
        if (!LoadFromSlot(out.load_slot, out.load_port)) {
            EnterField(m_return_location.valid ? m_return_location.area_id : kDaunaMineAreaId,
                       m_return_location.valid ? StrView{m_return_location.area_slug} : StrView{"area024"},
                       m_return_location.valid ? Opt<Vec3>{m_return_location.position} : Opt<Vec3>{});
        }
    }
}

void ShellHost::StepSingleTick(u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                               f64 fixed_dt) {
    ++m_tick_count;
    m_play_seconds += fixed_dt;
    if (m_game_clock.Mode() == bof3::core::TickMode::Gameplay30Hz) {
        m_play_clock.play_clock = bof3::core::PlayClock::Advance(m_play_clock.play_clock);
    }
    if (m_ending_credits_active) {
        ++m_ending_credits_ticks;
        if ((pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u) {
            m_ending_credits_active = false;
            EnterTitle(nullptr);
        }
        return;
    }
    if (m_fade.active) {
        StepFadeTick(fixed_dt);
        return;
    }

    const TickInputFrame in{held, pressed, repeated, move_x, move_y, look_x, look_y, fixed_dt};
    if (auto* title = std::get_if<TitleScene>(&m_scene)) {
        StepTitleSceneTick(*title, repeated, pressed);
        return;
    }
    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        StepFieldTick(*field, held, pressed, repeated, move_x, move_y, look_x, look_y, fixed_dt);
        return;
    }
    if (StepOverlaySceneTick(*this, m_scene, in)) return;
    if (auto* battle = std::get_if<BattleScene>(&m_scene)) {
        StepBattleTick(*battle, pressed, repeated, fixed_dt);
        return;
    }
    (void)StepWorldOrMinigameTick(*this, m_scene, in);
}

void ShellHost::Tick(const sdk::HostServiceTable* services, f64 engine_dt) {
    m_services = services;
    m_memory.BeginFrame(false);
    u32 held = 0u;
    u32 pressed = 0u;
    u32 repeated = 0u;
    f32 move_x = 0.0f;
    f32 move_y = 0.0f;
    f32 look_x = 0.0f;
    f32 look_y = 0.0f;
    if (services != nullptr && services->read_input != nullptr) {
        sdk::GameInput in{};
        if (services->read_input(services->host, &in)) {
            held = in.held_mask;
            pressed = in.pressed_mask;
            repeated = in.repeated_mask;
            move_x = in.move_x;
            move_y = in.move_y;
            look_x = in.look_x;
            look_y = in.look_y;
            if (in.width > 0u) m_viewport_w = in.width;
            if (in.height > 0u) m_viewport_h = in.height;
        }
    }
    const f64 clamped_dt = (engine_dt > 0.0 && std::isfinite(engine_dt)) ? engine_dt : kDefaultEngineDt;
    if (pressed == 0u) pressed = held & ~m_prev_buttons;
    if (repeated == 0u) repeated = m_repeater.Step(held, pressed, clamped_dt);
    m_prev_buttons = held;

    // Sub-frame edge latching across 0-step accumulator frames so odd-frame taps at 60/120/144/240 Hz never drop.
    m_latched_pressed |= pressed;
    m_latched_repeated |= repeated;

    const auto batch = m_game_clock.Accumulate(clamped_dt);
    if (batch.steps == 0u) return;

    for (u32 step = 0u; step < batch.steps; ++step) {
        const u32 step_pressed = (step == 0u) ? m_latched_pressed : 0u;
        const u32 step_repeated = (step == 0u) ? m_latched_repeated : 0u;
        StepSingleTick(held, step_pressed, step_repeated, move_x, move_y, look_x, look_y, batch.fixed_dt);
    }
    m_latched_pressed = 0u;
    m_latched_repeated = 0u;
}

} // namespace bof3::scene
