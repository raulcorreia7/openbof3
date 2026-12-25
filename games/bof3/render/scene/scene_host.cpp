#include <bof3/systems/core/precision.hpp>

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
constexpr u8 kSfxChest = 7u;
constexpr u8 kSfxLeaderAction = 8u;
constexpr u8 kSfxPortal = 9u;
constexpr u16 kDefaultWorldAreaId = 16u;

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
    const f32 ax = ResolveAxis(held, openbof::kInputLeft, openbof::kInputRight, move_x);
    const f32 ay = ResolveAxis(held, openbof::kInputUp, openbof::kInputDown, move_y);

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

    const bool cancel_held = (held & openbof::kInputCancel) != 0u;
    fi.dash = autorun ? !cancel_held : cancel_held;
    fi.interact = (pressed & openbof::kInputConfirm) != 0u;
    fi.personal_action = (pressed & openbof::kInputAction) != 0u;
    fi.switch_leader = (pressed & openbof::kInputLeader) != 0u;
    fi.camera.snap_right_90 = (pressed & openbof::kInputNext) != 0u;
    fi.camera.snap_left_90 = (pressed & openbof::kInputPrevious) != 0u;
    fi.camera.view_held = (held & openbof::kInputAuxNorth) != 0u;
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

void HandleWorldMapOutcome(ShellHost& host, u16 world_area_id, const world::WorldMapStepResult& res) {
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

bool StepOverlaySceneTick(ShellHost& host, SceneVariant& scene, const TickInputFrame& in) {
    if (auto* camp = std::get_if<CampSceneState>(&scene)) {
        const f32 ax = ResolveAxis(in.held, openbof::kInputLeft, openbof::kInputRight, in.move_x);
        const f32 ay = ResolveAxis(in.held, openbof::kInputUp, openbof::kInputDown, in.move_y);
        const auto out = camp->scene.Tick(in.fixed_dt, ax, ay, in.pressed, host.Registry(), host.Roster());
        if (out.action == menu::CampAction::ExitCamp) host.ReturnToField();
        return true;
    }
    if (auto* menu_scene = std::get_if<MenuScene>(&scene)) {
        menu::CampMenuBindings bindings{&host.Registry(), &host.Roster(),      &host.Inventory(),
                                        host.Content(),   &menu_scene->config, menu_scene->in_dungeon};
        if (menu_scene->camp_menu.Tick(in.repeated, in.pressed, bindings) != menu::CampMenuResult::Active) {
            host.ReturnToField();
        }
        return true;
    }
    if (auto* inn = std::get_if<InnScene>(&scene)) {
        (void)inn->controller.Tick(in.pressed, host.Registry(), host.Roster(), host.Inventory());
        if (!inn->controller.IsOpen()) host.ReturnToField();
        return true;
    }
    if (auto* shop = std::get_if<ShopScene>(&scene)) {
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
    req.speaker = hero_name;
    req.portrait_id = 0;
    req.raw_text = text;
    field.dialogue_box.Open(req, {.hero_name = hero_name});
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

bool StepWorldOrMinigameTick(ShellHost& host, SceneVariant& scene, const TickInputFrame& in) {
    if (auto* wm = std::get_if<WorldMapScene>(&scene)) {
        const u16 warea = wm->world_area_id;
        const f32 ax = ResolveAxis(in.held, openbof::kInputLeft, openbof::kInputRight, in.move_x);
        const f32 az = ResolveAxis(in.held, openbof::kInputUp, openbof::kInputDown, in.move_y);
        const auto res = wm->controller.Step({.move_x = ax, .move_z = az, .pressed_mask = in.pressed}, in.fixed_dt,
                                             &host.Rng(), &host.Bus());
        HandleWorldMapOutcome(host, warea, res);
        return true;
    }
    if (auto* fishing = std::get_if<FishingScene>(&scene)) {
        if ((in.pressed & openbof::kInputMenu) != 0u) {
            host.ReturnToField();
            return true;
        }
        const f32 ax = ResolveAxis(in.held, openbof::kInputLeft, openbof::kInputRight, in.move_x);
        const f32 ay = ResolveAxis(in.held, openbof::kInputUp, openbof::kInputDown, in.move_y);
        fishing->controller.Step({.axis_x = ax, .axis_y = ay, .pressed_mask = in.pressed, .held_mask = in.held},
                                 static_cast<f32>(in.fixed_dt), &host.Bus());
        return true;
    }
    if (auto* village = std::get_if<FairyVillageScene>(&scene)) {
        if ((in.pressed & (openbof::kInputCancel | openbof::kInputMenu)) != 0u) {
            host.ReturnToField();
            return true;
        }
        if ((in.repeated & openbof::kInputRight) != 0u) {
            const u8 next = static_cast<u8>((static_cast<u8>(village->zone) + 1u) % field::kCommuOverlayCount);
            village->zone = static_cast<field::CommuZone>(next);
            village->controller.SetActiveZone(village->zone);
        }
        village->controller.StepTicks(1u, &host.Inventory());
        return true;
    }
    return false;
}

} // namespace

ShellHost::ShellHost() {
    m_render.PreReserve();
    RegisterAllOverlays();
    EnsureDefaultParty();
    EnterTitle(nullptr);
}

ShellHost::~ShellHost() {
    Unload(m_services, false);
}

bool ShellHost::Load(const openbof::HostServiceTable* services, bool is_reload) {
    m_services = services;
    AttachContentFromServices(services);
    EnsureDefaultParty();
    InitializeModdingAndAudio(services);
    m_render.uploaded_stamps.clear();
    m_ui_presenter.Unload(services);
    if (m_content != nullptr && openbof::SupportsRender(services)) {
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

void ShellHost::Quiesce(const openbof::HostServiceTable* services, bool /*is_reload*/) noexcept {
    CloseVideoStream(services);
}

void ShellHost::Unload(const openbof::HostServiceTable* services, bool /*is_reload*/) noexcept {
    CloseVideoStream(services);
    m_ui_presenter.Unload(services);
    m_spu_attached = false;
    m_services = nullptr;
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

void ShellHost::StepNpcPatrols(FieldScene& field, const FieldMap& area, f64 fixed_dt) {
    if (field.npc_states.empty()) return;
    const f32 dt_f = static_cast<f32>(fixed_dt);
    for (auto& st : field.npc_states) {
        const Placement* p = FindPlacement(area, st.placement_id);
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
        if (dist <= step || dist < 1e-4f) {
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

bool ShellHost::TryFieldInteract(FieldScene& field, const FieldMap& area) {
    const Vec3 lp = field.controller.Leader().position;
    const Placement* best = FindBestInteractTarget(area, m_story, lp, field.controller.Leader().facing);
    if (best == nullptr) return false;

    if (best->kind == PlacementKind::Chest) {
        const u32 flag_bit = kChestFlagBase + (u32{field.area_id} * 32u + (best->id & 31u));
        if (m_flags.Test(flag_bit)) return false;
        m_flags.Set(flag_bit);
        m_inventory.currency += 50;
        PlaySfxCue(kSfxChest);
        OpenSimpleDialogue(field, m_hero_name, "Found a treasure chest!");
        return true;
    }
    if (best->kind == PlacementKind::Shop && m_content != nullptr) {
        EnterShop(best->value, *m_content);
        return true;
    }
    if (best->kind == PlacementKind::Inn) {
        EnterInn(menu::InnOffer{.base_cost = std::max<u32>(10u, best->value)});
        return true;
    }
    if (best->kind == PlacementKind::Gene) {
        m_flags.Set(kGeneFlagBase + (best->value & 31u));
        PlaySfxCue(kSfxChest);
        OpenSimpleDialogue(field, m_hero_name, "Discovered a Dragon Gene!");
        return true;
    }
    if (!best->message_index.has_value() || *best->message_index >= area.messages.size()) return false;
    const StrView raw = area.messages[*best->message_index];
    if (raw.empty()) return false;

    StepNpcFacingForInteract(field, best->id, lp.x);
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.message_index = *best->message_index;
    req.speaker = m_hero_name;
    req.portrait_id = 0;
    req.raw_text = raw;
    if (*best->message_index < area.message_choices.size()) {
        req.choices = area.message_choices[*best->message_index];
    }
    field.dialogue_box.Open(req, {.hero_name = m_hero_name});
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
    if (m_fade.active) return;
    for (const auto& p : area.placements) {
        if (p.kind != PlacementKind::Warp || !p.Active(m_story, area)) continue;
        const f32 dx = p.position.x - lp.x;
        const f32 dz = p.position.y - lp.z;
        if (dx * dx + dz * dz <= kWarpTriggerDistSq) {
            PlaySfxCue(kSfxPortal);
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
            m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
        }
    }
}

void ShellHost::StepFieldTick(FieldScene& field, u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y,
                              f32 look_x, f32 look_y, f64 fixed_dt) {
    field.prev_leader_pos = field.curr_leader_pos;
    if (field.dialogue_box.Active()) {
        dialogue::BoxConfig cfg = field.dialogue_box.Config();
        cfg.message_speed = m_message_speed;
        field.dialogue_box.SetConfig(cfg);
        (void)field.dialogue_box.Tick(fixed_dt, repeated, pressed);
        return;
    }
    if ((pressed & openbof::kInputMenu) != 0u) {
        EnterMenu(menu::CampMenuTab::Item, true);
        return;
    }
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    if ((pressed & openbof::kInputConfirm) != 0u && TryFieldInteract(field, area)) {
        return;
    }
    const field::FieldInput fi = BuildFieldInput(held, pressed, move_x, move_y, look_x, look_y,
                                                 field.controller.Camera(), m_precision, m_autorun);
    if (fi.personal_action) PlaySfxCue(kSfxLeaderAction);
    const field::FieldTickReport report = field.controller.Tick(m_world, area, fi);
    field.curr_leader_pos = field.controller.Leader().position;
    StepNpcPatrols(field, area, fixed_dt);

    if (const auto* scen = m_scenarios.Find(m_scene_number); scen != nullptr && scen->on_frame != nullptr) {
        story::ScenarioHost shost{};
        shost.prim_emitter = &m_render.emitter;
        scen->on_frame(shost);
    }
    if (const auto* area_prog = m_areas.Find(field.area_id); area_prog != nullptr && area_prog->on_tick != nullptr) {
        story::AreaScriptContext actx{};
        actx.area_id = field.area_id;
        actx.prim_emitter = &m_render.emitter;
        area_prog->on_tick(actx);
    }
    CheckFieldPortalsAndMusic(field, area);
    if (report.swirl_completed && !area.units.empty()) {
        TriggerAreaEncounter(*this, area);
    }
}

void ShellHost::StepSingleTick(u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                               f64 fixed_dt) {
    ++m_tick_count;
    m_play_seconds += fixed_dt;
    if (m_game_clock.Mode() == bof3::core::TickMode::Gameplay30Hz) {
        m_play_clock.play_clock = bof3::core::PlayClock::Advance(m_play_clock.play_clock);
    }
    if (m_fade.active) {
        StepFadeTick(fixed_dt);
        return;
    }

    const TickInputFrame in{held, pressed, repeated, move_x, move_y, look_x, look_y, fixed_dt};
    if (auto* title = std::get_if<TitleScene>(&m_scene)) {
        const auto out = title->overlay.Tick(repeated, pressed, m_hero_name, title->config);
        m_window_style = title->config.window_style;
        m_window_clut = title->config.window_clut;
        m_message_speed = title->config.message_speed;
        m_autorun = title->config.autorun;
        m_mono_sound = title->config.mono_sound;
        m_controller_preset = title->config.controller_preset;
        m_game_clock.SetMode(IsTitleMovieOrFade(title->overlay) ? bof3::core::TickMode::MovieOrFade60Hz
                                                                : bof3::core::TickMode::Gameplay30Hz);
        if (out.result == ui::title::TitleFlowResult::EnterNewGame) {
            m_scene_number = kOpeningDaunaScene;
            m_scene_step = 0u;
            m_story.scene = m_scene_number;
            m_story.step = m_scene_step;
            EnterField(kDaunaMineAreaId, "area024");
        } else if (out.result == ui::title::TitleFlowResult::LoadSaveSlot) {
            EnterField(m_return_location.valid ? m_return_location.area_id : kDaunaMineAreaId,
                       m_return_location.valid ? StrView{m_return_location.area_slug} : StrView{"area024"},
                       m_return_location.valid ? Opt<Vec3>{m_return_location.position} : Opt<Vec3>{});
        }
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

void ShellHost::Tick(const openbof::HostServiceTable* services, f64 engine_dt) {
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
        openbof::GameInput in{};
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
