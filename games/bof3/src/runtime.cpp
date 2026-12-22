#include "runtime.hpp"

#include <bof3/map_geometry.hpp>

#include "ui/canvas.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
constexpr f32 kPsxFullCircleUnits = 4096.0f;
constexpr f32 kPsxAngleToRad = kTwoPi / kPsxFullCircleUnits;
constexpr f32 kCameraQuarterTurnPsxUnits = 1024.0f;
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

[[nodiscard]] const char* mode_name(GameMode mode) noexcept {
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

void tick_field_camera(FieldCamera& camera, const sim::InputSnapshot& input, const FieldMap* area, f64 dt) {
    if ((input.pressed_mask & sim::HostInputPrevious) != 0u) camera.turn_yaw(-kCameraQuarterTurnPsxUnits);
    if ((input.pressed_mask & sim::HostInputNext) != 0u) camera.turn_yaw(kCameraQuarterTurnPsxUnits);

    const f32 move_speed = kFieldMoveTilesPerSec * static_cast<f32>(dt);
    f32 dx = input.move_x;
    f32 dz = input.move_y;
    if ((input.held_mask & sim::HostInputLeft) != 0u) dx -= kDigitalAxisStep;
    if ((input.held_mask & sim::HostInputRight) != 0u) dx += kDigitalAxisStep;
    if ((input.held_mask & sim::HostInputUp) != 0u) dz -= kDigitalAxisStep;
    if ((input.held_mask & sim::HostInputDown) != 0u) dz += kDigitalAxisStep;

    if (std::abs(dx) <= kMoveInputDeadzone && std::abs(dz) <= kMoveInputDeadzone) return;
    const f32 yaw_rad = camera.angle_psx.z * kPsxAngleToRad;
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
        sample_terrain_height(area->width, area->height, area->corner_heights, Vec2{camera.target.x, camera.target.z});
}

} // namespace

void Runtime::tick(f64 dt) {
    ++tick_count_;
    sim_seconds_ += dt;
    fade_.step();

    constexpr u32 kDirectional = sim::HostInputUp | sim::HostInputDown | sim::HostInputLeft | sim::HostInputRight;
    const u32 repeated =
        input_repeat_.step(host_.input.held_mask & kDirectional, host_.input.pressed_mask & kDirectional);
    const u32 pressed = host_.input.pressed_mask;
    const GameContent& content = game_content(host_);

    switch (mode_) {
    case GameMode::Title: {
        const TitleResult res = title_.tick(pressed);
        if (res == TitleResult::OpenStartMenu) {
            mode_ = GameMode::StartMenu;
            start_screen_.reset();
        } else if (res == TitleResult::StartAttract) {
            title_.reset();
        }
        break;
    }
    case GameMode::StartMenu: {
        const StartResult res = start_screen_.tick(repeated, pressed);
        if (res == StartResult::NewGame) {
            mode_ = GameMode::NameEntry;
            name_entry_.reset(hero_name_);
        } else if (res == StartResult::BackToTitle) {
            mode_ = GameMode::Title;
            title_.reset();
        }
        break;
    }
    case GameMode::NameEntry: {
        const NameEntryResult res = name_entry_.tick(repeated, pressed, hero_name_);
        if (res == NameEntryResult::Confirmed) {
            mode_ = GameMode::Config;
            config_window_.reset();
        } else if (res == NameEntryResult::Cancelled) {
            mode_ = GameMode::StartMenu;
            start_screen_.reset();
        }
        break;
    }
    case GameMode::Config: {
        const ConfigResult res = config_window_.tick(repeated, pressed, options_);
        if (res == ConfigResult::Confirmed) {
            enter_new_game(content);
        } else if (res == ConfigResult::Cancelled) {
            mode_ = GameMode::NameEntry;
            name_entry_.reset(hero_name_);
        }
        break;
    }
    case GameMode::Field:
        tick_field_camera(camera_, host_.input, current_area(content), dt);
        break;
    }

    render();
}

void Runtime::on_render_extract(const sim::RenderExtractEvent& /*event*/) const {
    render();
}

void Runtime::render() const {
    auto& frame = host_.frame;
    frame.quads.clear();
    frame.triangles.clear();
    frame.labels.clear();
    frame.images.clear();
    frame.audio_triggers.clear();
    frame.counters.clear();
    frame.status_banner.clear();
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    frame.window_style = options_.window_style;
    frame.audio_mix.mono = options_.mono_sound;
    frame.active_mode = mode_name(mode_);
    frame.reload_count = reload_count_;
    frame.reload_safe = true;
    frame.menu_editing = (mode_ == GameMode::NameEntry);

    const GameContent& content = game_content(host_);
    frame.sprites = content.sprites;
    const f32 ratio =
        host_.height > 0u ? static_cast<f32>(host_.width) / static_cast<f32>(host_.height) : kDefaultAspectRatio;
    const Span<const sim::RenderImage> art(content.art.data(), content.art.size());

    switch (mode_) {
    case GameMode::Title:
        title_.render(frame, art, ratio);
        frame.location = "title";
        break;
    case GameMode::StartMenu:
        start_screen_.render(frame, art, ratio);
        frame.location = "start_menu";
        break;
    case GameMode::NameEntry:
        name_entry_.render(frame, art, ratio);
        frame.location = "name_entry";
        break;
    case GameMode::Config:
        config_window_.render(frame, art, ratio, options_);
        frame.location = "config";
        break;
    case GameMode::Field: {
        const FieldMap* area = current_area(content);
        if (area != nullptr) {
            frame.location = area->area_id;
            frame.position = camera_.target;
            const PsxCanvas canvas = make_psx_canvas(ratio);

            // Render Dauna Mine opening Chrysm crystal during SCENA00 intro until Pass 2B ports scena00 actors.
            std::vector<ModelInstance> extra_models;
            if (area->area_id == "area024" && scene_id_ == kOpeningMineIntroSceneId && !area->models.empty()) {
                const f32 cy = sample_terrain_height(area->width, area->height, area->corner_heights,
                                                     Vec2{kOpeningCrystalTileX, kOpeningCrystalTileZ});
                extra_models.push_back(
                    {kOpeningCrystalModelIndex, Vec3{kOpeningCrystalTileX, cy, kOpeningCrystalTileZ}, 0u});
            }
            AreaRenderer::render(frame, *area, camera_, canvas, story_, sim_seconds_,
                                 Span<const ModelInstance>(extra_models.data(), extra_models.size()));
        }
        break;
    }
    }

    const Vec4 fade_color = fade_.overlay_color();
    if (fade_color.w > kMinVisibleFadeAlpha) {
        rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, fade_color, kFadeOverlayLayer);
    }

    apply_menu_font(frame, art, host_.width, host_.height);

    frame.counters.emplace_back("ticks", static_cast<usize>(tick_count_));
    frame.counters.emplace_back("mode_id", static_cast<usize>(mode_));
    frame.counters.emplace_back("title_state", static_cast<usize>(std::to_underlying(title_.state())));
    frame.counters.emplace_back("area_index", static_cast<usize>(area_index_));
    frame.counters.emplace_back("scene", static_cast<usize>(scene_id_));
    frame.counters.emplace_back("step", static_cast<usize>(scene_step_));
    frame.counters.emplace_back("camera_yaw", static_cast<usize>(std::lround(camera_.angle_psx.z)));
    frame.counters.emplace_back("win_style", static_cast<usize>(options_.window_style));
    frame.counters.emplace_back("win_clut", static_cast<usize>(options_.window_clut));
    frame.counters.emplace_back("areas", content.areas.size());
    frame.counters.emplace_back("art", content.art.size());
}

} // namespace bof3
