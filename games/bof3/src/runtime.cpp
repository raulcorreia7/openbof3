#include "runtime.hpp"

#include <bof3/map_geometry.hpp>

#include "ui/canvas.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

constexpr f32 kCameraQuarterTurnRad = math::kHalfPi;
constexpr f32 kFieldMoveTilesPerSec = 4.0f;
constexpr f32 kDigitalAxisStep = 1.0f;
constexpr f32 kMoveInputDeadzone = 1e-4f;
constexpr f32 kAreaEdgeMarginTiles = 0.5f;
constexpr f32 kDefaultAspectRatio = 4.0f / 3.0f;
constexpr f32 kMinVisibleFadeAlpha = 0.001f;
constexpr u32 kFadeOverlayLayer = 60u;
constexpr u32 kOpeningMineIntroSceneId = 5u;
constexpr f32 kOpeningCrystalTileX = 99.5f;
constexpr f32 kOpeningCrystalTileZ = 13.0f;
constexpr u32 kOpeningCrystalModelIndex = 0u;

[[nodiscard]] const char* ModeName(GameMode mode) noexcept {
    switch (mode) {
    case GameMode::Title:
        return "Title";
    case GameMode::StartMenu:
        return "StartMenu";
    case GameMode::NameEntry:
        return "NameEntry";
    case GameMode::Config:
        return "Config";
    case GameMode::Field:
        return "Field";
    }
    return "Title";
}

void TickFieldCamera(FieldCamera& camera, const sim::InputSnapshot& input, const FieldMap* area, f64 dt) {
    if ((input.pressed_mask & sim::HostInputPrevious) != 0u) camera.TurnYaw(-kCameraQuarterTurnRad);
    if ((input.pressed_mask & sim::HostInputNext) != 0u) camera.TurnYaw(kCameraQuarterTurnRad);

    const f32 move_speed = kFieldMoveTilesPerSec * static_cast<f32>(dt);
    f32 dx = input.move_x;
    f32 dz = input.move_y;
    if ((input.held_mask & sim::HostInputLeft) != 0u) dx -= kDigitalAxisStep;
    if ((input.held_mask & sim::HostInputRight) != 0u) dx += kDigitalAxisStep;
    if ((input.held_mask & sim::HostInputUp) != 0u) dz -= kDigitalAxisStep;
    if ((input.held_mask & sim::HostInputDown) != 0u) dz += kDigitalAxisStep;

    if (std::abs(dx) <= kMoveInputDeadzone && std::abs(dz) <= kMoveInputDeadzone) return;
    const f32 yaw_rad = camera.angles_rad.z;
    const f32 cy = std::cos(yaw_rad);
    const f32 sy = std::sin(yaw_rad);
    const f32 world_dx = (dx * cy + dz * sy) * move_speed;
    const f32 world_dz = (-dx * sy + dz * cy) * move_speed;
    if (area == nullptr) return;
    const f32 max_x = std::max(kAreaEdgeMarginTiles, static_cast<f32>(area->width) - kAreaEdgeMarginTiles);
    const f32 max_z = std::max(kAreaEdgeMarginTiles, static_cast<f32>(area->height) - kAreaEdgeMarginTiles);
    camera.target.x = std::clamp(camera.target.x + world_dx, kAreaEdgeMarginTiles, max_x);
    camera.target.z = std::clamp(camera.target.z + world_dz, kAreaEdgeMarginTiles, max_z);
    camera.target.y =
        SampleTerrainHeight(area->width, area->height, area->corner_heights, Vec2{camera.target.x, camera.target.z});
}

void ClearFrame(RenderFrameOutput& frame) noexcept {
    frame.quads.clear();
    frame.triangles.clear();
    frame.labels.clear();
    frame.images.clear();
    frame.audio_triggers.clear();
    frame.counters.clear();
    frame.status_banner.clear();
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
}

void RenderFieldArea(RenderFrameOutput& frame, const FieldMap& area, const FieldCamera& camera, f32 ratio,
                     const FieldStory& story, f64 sim_seconds, u32 scene_id) {
    frame.location = area.area_id;
    frame.position = camera.target;
    const ViewportCanvas canvas = MakeViewportCanvas(ratio);

    // Render Dauna Mine opening Chrysm crystal during SCENA00 intro until Pass 2B ports scena00 actors.
    std::vector<ModelInstance> extra_models;
    if (area.area_id == "area024" && scene_id == kOpeningMineIntroSceneId && !area.models.empty()) {
        const f32 cy = SampleTerrainHeight(area.width, area.height, area.corner_heights,
                                           Vec2{kOpeningCrystalTileX, kOpeningCrystalTileZ});
        extra_models.push_back({kOpeningCrystalModelIndex, Vec3{kOpeningCrystalTileX, cy, kOpeningCrystalTileZ}, 0u});
    }
    AreaRenderer::Render(frame, area, camera, canvas, story, sim_seconds,
                         Span<const ModelInstance>(extra_models.data(), extra_models.size()));
}

} // namespace

void Runtime::Tick(f64 dt) {
    ++m_tick_count;
    m_sim_seconds += dt;
    m_fade.Step();

    constexpr u32 kDirectional = sim::HostInputUp | sim::HostInputDown | sim::HostInputLeft | sim::HostInputRight;
    const u32 repeated =
        m_input_repeat.Step(m_host.input.held_mask & kDirectional, m_host.input.pressed_mask & kDirectional);
    const u32 pressed = m_host.input.pressed_mask;
    const GameContent& content = GetGameContent(m_host);

    switch (m_mode) {
    case GameMode::Title: {
        const TitleResult res = m_title.Tick(pressed);
        if (res == TitleResult::OpenStartMenu) {
            m_mode = GameMode::StartMenu;
            m_start_screen.Reset();
        } else if (res == TitleResult::StartAttract) {
            m_title.Reset();
        }
        break;
    }
    case GameMode::StartMenu: {
        const StartResult res = m_start_screen.Tick(repeated, pressed);
        if (res == StartResult::NewGame) {
            m_mode = GameMode::NameEntry;
            m_name_entry.Reset(m_hero_name);
        } else if (res == StartResult::BackToTitle) {
            m_mode = GameMode::Title;
            m_title.Reset();
        }
        break;
    }
    case GameMode::NameEntry: {
        const NameEntryResult res = m_name_entry.Tick(repeated, pressed, m_hero_name);
        if (res == NameEntryResult::Confirmed) {
            m_mode = GameMode::Config;
            m_config_window.Reset();
        } else if (res == NameEntryResult::Cancelled) {
            m_mode = GameMode::StartMenu;
            m_start_screen.Reset();
        }
        break;
    }
    case GameMode::Config: {
        const ConfigResult res = m_config_window.Tick(repeated, pressed, m_options);
        if (res == ConfigResult::Confirmed) {
            EnterNewGame(content);
        } else if (res == ConfigResult::Cancelled) {
            m_mode = GameMode::NameEntry;
            m_name_entry.Reset(m_hero_name);
        }
        break;
    }
    case GameMode::Field:
        TickFieldCamera(m_camera, m_host.input, CurrentArea(content), dt);
        break;
    }

    Render();
}

void Runtime::OnRenderExtract(const sim::RenderExtractEvent& /*event*/) const {
    Render();
}

void Runtime::Render() const {
    auto& frame = m_host.frame;
    ClearFrame(frame);
    frame.window_style = m_options.window_style;
    frame.audio_mix.mono = m_options.mono_sound;
    frame.active_mode = ModeName(m_mode);
    frame.reload_count = m_reload_count;
    frame.reload_safe = true;
    frame.menu_editing = (m_mode == GameMode::NameEntry);

    const GameContent& content = GetGameContent(m_host);
    frame.sprites = content.sprites;
    const f32 ratio =
        m_host.height > 0u ? static_cast<f32>(m_host.width) / static_cast<f32>(m_host.height) : kDefaultAspectRatio;
    const Span<const sim::RenderImage> art(content.art.data(), content.art.size());

    switch (m_mode) {
    case GameMode::Title:
        m_title.Render(frame, art, ratio);
        frame.location = "title";
        break;
    case GameMode::StartMenu:
        m_start_screen.Render(frame, art, ratio);
        frame.location = "start_menu";
        break;
    case GameMode::NameEntry:
        m_name_entry.Render(frame, art, ratio);
        frame.location = "name_entry";
        break;
    case GameMode::Config:
        m_config_window.Render(frame, art, ratio, m_options);
        frame.location = "config";
        break;
    case GameMode::Field:
        if (const FieldMap* area = CurrentArea(content); area != nullptr) {
            RenderFieldArea(frame, *area, m_camera, ratio, m_story, m_sim_seconds, m_scene_id);
        }
        break;
    }

    const Vec4 fade_color = m_fade.OverlayColor();
    if (fade_color.w > kMinVisibleFadeAlpha) {
        Rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, fade_color, kFadeOverlayLayer);
    }

    ApplyMenuFont(frame, art, m_host.width, m_host.height);

    frame.counters.emplace_back("ticks", static_cast<usize>(m_tick_count));
    frame.counters.emplace_back("mode_id", static_cast<usize>(m_mode));
    frame.counters.emplace_back("title_state", static_cast<usize>(std::to_underlying(m_title.State())));
    frame.counters.emplace_back("area_index", static_cast<usize>(m_area_index));
    frame.counters.emplace_back("scene", static_cast<usize>(m_scene_id));
    frame.counters.emplace_back("step", static_cast<usize>(m_scene_step));
    frame.counters.emplace_back("camera_yaw", static_cast<usize>(std::lround(math::RadToDeg(m_camera.angles_rad.z))));
    frame.counters.emplace_back("win_style", static_cast<usize>(m_options.window_style));
    frame.counters.emplace_back("win_clut", static_cast<usize>(m_options.window_clut));
    frame.counters.emplace_back("areas", content.areas.size());
    frame.counters.emplace_back("art", content.art.size());
}

} // namespace bof3
