#include "scene_host.hpp"

#include <bof3/systems/core/precision.hpp>

#include <array>
#include <cmath>

namespace bof3::shell {
namespace {

constexpr u32 kOpeningDaunaScene = 5u;
constexpr f64 kDefaultFixedDt = 1.0 / 60.0;
constexpr f32 kAxisThreshold = 0.25f;
constexpr f32 kMaxInteractDistSq = 1e9f;

constexpr std::array<const char*, 10> kSceneKindNames{
    "Title", "Field", "Battle", "Camp", "Menu", "Inn", "Shop", "WorldMap", "Fishing", "FairyVillage",
};

[[nodiscard]] const char* TitleStageName(overlays::title::TitleStage stage) noexcept {
    switch (stage) {
    case overlays::title::TitleStage::LogoFmv:
        return "Logo";
    case overlays::title::TitleStage::OpeningFmv:
        return "OpeningMovie";
    case overlays::title::TitleStage::TitleScreen:
        return "Title";
    case overlays::title::TitleStage::StartMenu:
    case overlays::title::TitleStage::LoadBrowser:
        return "StartMenu";
    case overlays::title::TitleStage::NameEntry:
        return "NameEntry";
    case overlays::title::TitleStage::Config:
        return "Config";
    }
    return "Title";
}

[[nodiscard]] i32 QuantizeAxis(f32 value) noexcept {
    if (value > kAxisThreshold) return 1;
    if (value < -kAxisThreshold) return -1;
    return 0;
}

[[nodiscard]] i32 AxisDelta(u32 held, u32 neg_mask, u32 pos_mask, f32 analog) noexcept {
    i32 delta = 0;
    if ((held & neg_mask) != 0u || analog < -kAxisThreshold) delta -= 1;
    if ((held & pos_mask) != 0u || analog > kAxisThreshold) delta += 1;
    return delta;
}

[[nodiscard]] field::FieldInput BuildFieldInput(u32 held, u32 pressed, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                                                const field::FieldCamera& camera,
                                                bof3::core::PrecisionPolicy precision) noexcept {
    field::FieldInput fi{};
    const i32 dx = AxisDelta(held, openbof::kInputLeft, openbof::kInputRight, move_x);
    const i32 dy = AxisDelta(held, openbof::kInputUp, openbof::kInputDown, move_y);

    if (dx != 0 || dy != 0) {
        const f32 yaw = camera.YawRadians();
        const f32 c = std::cos(yaw);
        const f32 s = std::sin(yaw);
        const f32 rx = static_cast<f32>(dx) * c + static_cast<f32>(dy) * s;
        const f32 rz = -static_cast<f32>(dx) * s + static_cast<f32>(dy) * c;
        fi.move_x = QuantizeAxis(rx);
        fi.move_y = QuantizeAxis(rz);
        if (precision.IsModernContinuous()) {
            fi.analog_x = rx;
            fi.analog_y = rz;
        }
    }

    fi.dash = (held & openbof::kInputCancel) != 0u;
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

[[nodiscard]] bool TryOpenNearestAreaMessage(FieldScene& field, const FieldMap& area, StrView hero_name) {
    if (area.messages.empty()) return false;
    const Vec3 lp = field.controller.Leader().position;
    usize best_msg = 0u;
    f32 best_dist_sq = kMaxInteractDistSq;
    for (const auto& p : area.placements) {
        if (!p.message_index.has_value() || *p.message_index >= area.messages.size()) continue;
        const f32 dx = p.position.x - lp.x;
        const f32 dz = p.position.y - lp.z;
        const f32 d2 = dx * dx + dz * dz;
        if (d2 < best_dist_sq) {
            best_dist_sq = d2;
            best_msg = *p.message_index;
        }
    }
    if (best_msg >= area.messages.size() || area.messages[best_msg].empty()) return false;
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.message_index = best_msg;
    req.speaker = Str{hero_name};
    req.portrait_id = 0;
    req.raw_text = area.messages[best_msg];
    if (best_msg < area.message_choices.size()) req.choices = area.message_choices[best_msg];
    field.dialogue_box.Open(req, {.hero_name = Str{hero_name}});
    return true;
}

void TriggerAreaEncounter(ShellHost& host, const FieldMap& area) {
    std::vector<Enemy> foes{};
    if (!area.formations.empty()) {
        for (const u32 idx : area.formations.front()) {
            if (idx < area.units.size()) foes.push_back(area.units[idx]);
        }
    }
    if (foes.empty()) foes.push_back(area.units.front());
    host.EnterBattle(0u, foes, false);
}

void HandleWorldMapOutcome(ShellHost& host, u16 world_area_id, const worldmap::WorldMapStepResult& res) {
    switch (res.action) {
    case worldmap::WorldMapAction::EnterLocation:
        host.EnterField(res.target_area, "area_world_entry");
        return;
    case worldmap::WorldMapAction::EnterCamp:
    case worldmap::WorldMapAction::EnterDesertCamp:
        host.EnterCamp(world_area_id);
        return;
    case worldmap::WorldMapAction::EnterFishingSpot:
        (void)host.EnterFishing(res.fishing_spot > 0u ? res.fishing_spot - 1u : 0u);
        return;
    case worldmap::WorldMapAction::EnterFairyVillage:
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
    f64 fixed_dt = kDefaultFixedDt;
};

bool StepOverlaySceneTick(ShellHost& host, SceneVariant& scene, const TickInputFrame& in) {
    if (auto* camp = std::get_if<CampSceneState>(&scene)) {
        const auto out =
            camp->scene.Tick(in.fixed_dt, in.move_x, in.move_y, in.pressed, host.Registry(), host.Roster());
        if (out.action == menu::CampAction::ExitCamp) host.EnterField(camp->return_area_id, "area024");
        return true;
    }
    if (auto* menu_scene = std::get_if<MenuScene>(&scene)) {
        menu::CampMenuBindings bindings{&host.Registry(), &host.Roster(),      &host.Inventory(),
                                        host.Content(),   &menu_scene->config, menu_scene->in_dungeon};
        if (menu_scene->camp_menu.Tick(in.repeated, in.pressed, bindings) != menu::CampMenuResult::Active) {
            host.EnterField(kDaunaMineAreaId, "area024");
        }
        return true;
    }
    if (auto* inn = std::get_if<InnScene>(&scene)) {
        (void)inn->controller.Tick(in.pressed, host.Registry(), host.Roster(), host.Inventory());
        if (!inn->controller.IsOpen()) host.EnterField(kDaunaMineAreaId, "area024");
        return true;
    }
    if (auto* shop = std::get_if<ShopScene>(&scene)) {
        if (host.Content() != nullptr)
            shop->controller.Tick(in.repeated, in.pressed, *host.Content(), host.Inventory());
        if (!shop->controller.IsOpen()) host.EnterField(kDaunaMineAreaId, "area024");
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

ShellHost::~ShellHost() = default;

bool ShellHost::Load(const openbof::HostServiceTable* services, bool is_reload) {
    m_services = services;
    EnsureDefaultParty();
    AttachContentFromServices(services);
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

void ShellHost::StepFieldTick(FieldScene& field, u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y,
                              f32 look_x, f32 look_y, f64 fixed_dt) {
    if (field.dialogue_box.Active()) {
        (void)field.dialogue_box.Tick(fixed_dt, repeated, pressed);
        return;
    }
    if ((pressed & openbof::kInputMenu) != 0u) {
        EnterMenu(menu::CampMenuTab::Item, true);
        return;
    }
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    if ((pressed & openbof::kInputConfirm) != 0u && TryOpenNearestAreaMessage(field, area, m_hero_name)) {
        return;
    }
    const field::FieldInput fi =
        BuildFieldInput(held, pressed, move_x, move_y, look_x, look_y, field.controller.Camera(), m_precision);
    const field::FieldTickReport report = field.controller.Tick(m_world, area, fi);
    if (const auto* area_prog = m_areas.Find(field.area_id); area_prog != nullptr && area_prog->on_tick != nullptr) {
        overlays::AreaScriptContext actx{};
        actx.area_id = field.area_id;
        actx.prim_emitter = &m_render.emitter;
        area_prog->on_tick(actx);
    }
    if (report.swirl_completed && !area.units.empty()) {
        TriggerAreaEncounter(*this, area);
    }
}

void ShellHost::StepSingleTick(u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                               f64 fixed_dt) {
    ++m_tick_count;
    m_play_seconds += fixed_dt;
    if ((m_tick_count & 1u) == 0u) {
        m_play_clock.play_clock = bof3::core::PlayClock::Advance(m_play_clock.play_clock);
    }

    const TickInputFrame in{held, pressed, repeated, move_x, move_y, look_x, look_y, fixed_dt};
    if (auto* title = std::get_if<TitleScene>(&m_scene)) {
        const auto out = title->overlay.Tick(repeated, pressed, m_hero_name, title->config);
        m_window_style = title->config.window_style;
        m_window_clut = title->config.window_clut;
        if (out.result == overlays::title::TitleFlowResult::EnterNewGame) {
            m_scene_number = kOpeningDaunaScene;
            m_scene_step = 0u;
            m_story.scene = m_scene_number;
            m_story.step = m_scene_step;
            EnterField(kDaunaMineAreaId, "area024");
        }
        return;
    }
    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        StepFieldTick(*field, held, pressed, repeated, move_x, move_y, look_x, look_y, fixed_dt);
        return;
    }
    if (StepOverlaySceneTick(*this, m_scene, in)) return;
    if (auto* battle = std::get_if<BattleScene>(&m_scene)) {
        battle->ring.Step(static_cast<f32>(fixed_dt));
        return;
    }
    if (auto* wm = std::get_if<WorldMapScene>(&m_scene)) {
        const u16 warea = wm->world_area_id;
        const auto res = wm->controller.Step({.move_x = move_x, .move_z = move_y, .pressed_mask = pressed}, fixed_dt,
                                             &m_game_rand, &m_bus);
        HandleWorldMapOutcome(*this, warea, res);
        return;
    }
    if (auto* fishing = std::get_if<FishingScene>(&m_scene)) {
        fishing->controller.Step({.axis_x = move_x, .axis_y = move_y, .pressed_mask = pressed, .held_mask = held},
                                 static_cast<f32>(fixed_dt), &m_bus);
        return;
    }
    if (auto* village = std::get_if<FairyVillageScene>(&m_scene)) {
        village->controller.StepTicks(1u, &m_inventory);
    }
}

void ShellHost::Tick(const openbof::HostServiceTable* services, f64 dt) {
    m_services = services;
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
    if (pressed == 0u) pressed = held & ~m_prev_buttons;
    if (repeated == 0u) repeated = pressed;
    m_prev_buttons = held;

    const f64 step_dt = (dt > 0.0 && std::isfinite(dt)) ? dt : kDefaultFixedDt;
    StepSingleTick(held, pressed, repeated, move_x, move_y, look_x, look_y, step_dt);
}

} // namespace bof3::shell
