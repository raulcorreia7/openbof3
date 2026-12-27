#include <bof3/systems/battle/scaling_runtime.hpp>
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
constexpr u32 kByteMask = 0xFFu;
constexpr u8 kFacingLeftDirMin = 5u;
constexpr f32 kPatrolArrivalEpsilon = 1e-4f;
constexpr usize kInitialScenarioActions = 16u;
constexpr usize kInitialScenarioFlags = 64u;
constexpr usize kInitialActorScriptEvents = 16u;
constexpr u16 kDefaultWorldAreaId = 16u;

constexpr std::array<const char*, 10> kSceneKindNames{
    "Title", "Field", "Battle", "Camp", "Menu", "Inn", "Shop", "WorldMap", "Fishing", "FairyVillage",
};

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
    if (!foes.empty()) {
        const i32 avg_lvl = battle::ComputePartyAverageLevel(host.Registry(), host.Roster().active_members);
        const u64 seed = static_cast<u64>(host.Rng().RawSeed()) ^ (host.TickCount() << 16u);
        foes = battle::RollDynamicEncounterPack(host.ScalingState(), area, foes, avg_lvl, seed);
        host.EnterBattle(0u, foes, false);
    }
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

} // namespace

void EmitMenuNavigationSfx(ShellHost& host, u32 repeated, u32 pressed) noexcept {
    if ((pressed & sdk::kInputConfirm) != 0u) {
        host.PlaySfxCue(sfx::kConfirm);
    } else if ((pressed & sdk::kInputCancel) != 0u) {
        host.PlaySfxCue(sfx::kCancel);
    } else if ((repeated & (sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        host.PlaySfxCue(sfx::kCursor);
    }
}

namespace {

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

} // namespace

[[nodiscard]] const Placement* ResolvePlacement(const FieldMap& area, const NpcRuntimeState& st) noexcept {
    if (st.placement_index < area.placements.size()) {
        const auto& cand = area.placements[st.placement_index];
        if (cand.id == st.placement_id) return &cand;
    }
    return FindPlacement(area, st.placement_id);
}

namespace {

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

void SyncPartyPosArray(FieldScene& field, bool update_prev, bool dashing = false) noexcept {
    constexpr f32 kMoveEpsSq = 1e-6f;
    const auto party = field.controller.Party();
    const usize count = party.size();
    if (field.prev_party_pos.size() != count) field.prev_party_pos.resize(count, Vec3{0.0f});
    if (field.curr_party_pos.size() != count) field.curr_party_pos.resize(count, Vec3{0.0f});
    if (field.party_move_mode.size() != count) field.party_move_mode.resize(count, 0u);
    for (usize i = 0u; i < count; ++i) {
        if (update_prev) {
            field.prev_party_pos[i] = field.curr_party_pos[i];
            field.party_move_mode[i] = 0u;
        }
        field.curr_party_pos[i] = party[i].position;
        if (!update_prev) {
            const f32 dx = field.curr_party_pos[i].x - field.prev_party_pos[i].x;
            const f32 dz = field.curr_party_pos[i].z - field.prev_party_pos[i].z;
            const u8 move_mode = dashing ? 2u : 1u;
            field.party_move_mode[i] = ((dx * dx + dz * dz) > kMoveEpsSq) ? move_mode : 0u;
        }
    }
}

void SnapshotNpcPrevPositions(FieldScene& field) noexcept {
    for (auto& st : field.npc_states) {
        st.prev_position = st.position;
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
    if (m_achievements.TotalCount() == 0u) {
        bof3::core::RegisterBof3Achievements(m_achievements);
    }
    constexpr usize kInitialUnlockedScratch = 16u;
    m_unlocked_scratch.reserve(kInitialUnlockedScratch);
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

namespace {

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
    if (!IsDevRoomArea(field.area_id) && report.swirl_completed && !area.units.empty() &&
        m_enhanced.encounter_rate_pct > 0) {
        constexpr u32 kFullEncounterRate = 100u;
        const auto rate_u32 = static_cast<u32>(m_enhanced.encounter_rate_pct);
        const bool trigger =
            rate_u32 >= kFullEncounterRate || m_game_rand.Range(0u, kFullEncounterRate - 1u) < rate_u32;
        if (trigger) TriggerAreaEncounter(*this, area);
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
    m_toast.Tick();
    if (m_achievements.HasPendingUnlocks()) {
        m_unlocked_scratch.clear();
        m_achievements.DrainNewlyUnlocked(m_unlocked_scratch);
        if (!m_unlocked_scratch.empty()) {
            if (const auto* def = m_achievements.FindDef(m_unlocked_scratch.front())) {
                std::array<char, bof3::core::HudToastState::kCapacity> buf{};
                const auto res =
                    std::format_to_n(buf.data(), static_cast<isize>(buf.size() - 1u), "Unlocked: {}", def->title);
                ShowToast(StrView{buf.data(), static_cast<usize>(res.out - buf.data())});
            }
        }
    }
    if ((pressed & sdk::kInputSave) != 0u) {
        (void)QuickSave();
    } else if ((pressed & sdk::kInputLoad) != 0u) {
        (void)QuickLoad();
    }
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

u32 ShellHost::ActivePlCharId() const noexcept {
    constexpr u32 kAdultScenarioThreshold = 8u;
    const bool adult_era = m_active_scenario_id >= kAdultScenarioThreshold;
    std::array<CharacterForm, story::kPlCharMemberCount> forms{
        CharacterForm::None,
        CharacterForm::None,
        CharacterForm::None,
    };
    const auto& reg = m_world.Registry();
    constexpr usize kSlotTeepo = 3u;
    constexpr usize kSlotMomo = 4u;
    constexpr usize kSlotPeco = 5u;
    constexpr usize kSlotGarr = 6u;
    for (usize i = 0u; i < m_roster.active_members.size() && i < story::kPlCharMemberCount; ++i) {
        const sim::Entity m = m_roster.active_members[i];
        if (!reg.valid(m)) continue;
        switch (ResolvePartySpriteSlot(reg, m)) {
        case 0u:
            forms[i] = adult_era ? CharacterForm::RyuAdult : CharacterForm::RyuChild;
            break;
        case 1u:
            forms[i] = adult_era ? CharacterForm::NinaAdult : CharacterForm::NinaChild;
            break;
        case 2u:
            forms[i] = CharacterForm::Rei;
            break;
        case kSlotTeepo:
            forms[i] = CharacterForm::Teepo;
            break;
        case kSlotMomo:
            forms[i] = CharacterForm::Momo;
            break;
        case kSlotPeco:
            forms[i] = CharacterForm::Peco;
            break;
        case kSlotGarr:
            forms[i] = CharacterForm::Garr;
            break;
        default:
            forms[i] = CharacterForm::RyuChild;
            break;
        }
    }
    const auto found = story::FindPlCharProgramId(m_plchars, forms);
    return found.value_or(0u);
}

u8 ShellHost::DispatchAreaScript(u8 script_index) {
    const auto* field = std::get_if<FieldScene>(&m_scene);
    if (field == nullptr) return 0u;
    const auto* area_prog = m_areas.Find(field->area_id);
    if (area_prog == nullptr || area_prog->on_area_script == nullptr) return 0u;
    story::AreaScriptContext actx{};
    actx.area_id = field->area_id;
    const Vec3 pos = field->controller.Leader().position;
    actx.player_cell_x = static_cast<i32>(std::floor(pos.x));
    actx.player_cell_y = static_cast<i32>(std::floor(pos.z));
    actx.frame_count = static_cast<u32>(m_tick_count);
    actx.prim_emitter = &m_render.emitter;
    return area_prog->on_area_script(actx, script_index);
}

} // namespace bof3::scene
