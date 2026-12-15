#include "runtime.hpp"

#include <bof3/map_geometry.hpp>

#include "ui/canvas.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace bof3 {

namespace {

constexpr u32 kReloadMagic = 0x424f4652u; // "BOFR"
constexpr u32 kReloadVersion = 2u;

struct ReloadHeader {
    u32 magic = kReloadMagic;
    u32 version = kReloadVersion;
    u8 mode = 0u;
    u8 message_speed = 1u;
    u8 window_style = 0u;
    u8 window_clut = 0u;
    u8 mono_sound = 0u;
    u8 autorun = 0u;
    u8 controller_preset = 0u;
    u8 reserved = 0u;
    u32 area_index = 0u;
    u32 scene_id = 0u;
    u32 scene_step = 0u;
    u64 tick_count = 0u;
    u64 reload_count = 0u;
    f64 sim_seconds = 0.0;
    f32 cam_tx = 0.0f;
    f32 cam_ty = 0.0f;
    f32 cam_tz = 0.0f;
    f32 cam_yaw = 512.0f;
    u32 name_len = 0u;
};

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

} // namespace

u32 Runtime::find_area_index(const GameContent& content, engine::core::StrView area_id) noexcept {
    for (u32 i = 0u; i < content.areas.size(); ++i) {
        if (content.areas[i].area_id == area_id) return i;
    }
    return 0u;
}

const FieldMap* Runtime::current_area(const GameContent& content) const noexcept {
    if (area_index_ < content.areas.size()) return &content.areas[area_index_];
    return content.areas.empty() ? nullptr : &content.areas.front();
}

void Runtime::enter_new_game(const GameContent& content) {
    mode_ = GameMode::Field;
    area_index_ = find_area_index(content, "area024");
    scene_id_ = 5u;
    scene_step_ = 0u;
    story_ = {};
    story_.chapter = 0u;
    story_.scenario = 0u;
    story_.scene = scene_id_;
    story_.step = scene_step_;

    camera_ = FieldCamera{};
    const FieldMap* area = current_area(content);
    const f32 ground_y =
        area != nullptr ? sample_terrain_height(area->width, area->height, area->corner_heights, Vec2{99.5f, 13.0f})
                        : 0.0f;
    camera_.target = {99.5f, ground_y, 13.0f};
    camera_.rebuild_basis();
    fade_.start(FadeKind::BlackIn, 16u);
}

void Runtime::start(bool is_reload) {
    camera_.rebuild_basis();
    if (!is_reload || host_.reload_state.size() < sizeof(ReloadHeader)) {
        mode_ = GameMode::Title;
        title_.reset();
        start_screen_.reset();
        name_entry_.reset(hero_name_);
        config_window_.reset();
        render();
        return;
    }

    ReloadHeader hdr{};
    std::memcpy(&hdr, host_.reload_state.data(), sizeof(ReloadHeader));
    if (hdr.magic != kReloadMagic || hdr.version != kReloadVersion) {
        mode_ = GameMode::Title;
        title_.reset();
        render();
        return;
    }

    mode_ = static_cast<GameMode>(std::min<u8>(hdr.mode, static_cast<u8>(GameMode::Field)));
    options_.message_speed = hdr.message_speed % 3u;
    options_.window_style = hdr.window_style % 4u;
    options_.window_clut = hdr.window_clut % 4u;
    options_.mono_sound = hdr.mono_sound != 0u;
    options_.autorun = hdr.autorun != 0u;
    options_.controller_preset = hdr.controller_preset & 1u;
    area_index_ = hdr.area_index;
    scene_id_ = hdr.scene_id;
    scene_step_ = hdr.scene_step;
    story_.scene = scene_id_;
    story_.step = scene_step_;
    tick_count_ = hdr.tick_count;
    reload_count_ = hdr.reload_count + 1u;
    sim_seconds_ = hdr.sim_seconds;
    camera_.target = {hdr.cam_tx, hdr.cam_ty, hdr.cam_tz};
    camera_.angle_psx.z = hdr.cam_yaw;
    camera_.rebuild_basis();

    if (hdr.name_len > 0u && sizeof(ReloadHeader) + hdr.name_len <= host_.reload_state.size()) {
        hero_name_.assign(reinterpret_cast<const char*>(host_.reload_state.data() + sizeof(ReloadHeader)),
                          hdr.name_len);
    }
    render();
}

void Runtime::suspend() {
    ReloadHeader hdr{};
    hdr.mode = static_cast<u8>(mode_);
    hdr.message_speed = options_.message_speed;
    hdr.window_style = options_.window_style;
    hdr.window_clut = options_.window_clut;
    hdr.mono_sound = options_.mono_sound ? 1u : 0u;
    hdr.autorun = options_.autorun ? 1u : 0u;
    hdr.controller_preset = options_.controller_preset;
    hdr.area_index = area_index_;
    hdr.scene_id = scene_id_;
    hdr.scene_step = scene_step_;
    hdr.tick_count = tick_count_;
    hdr.reload_count = reload_count_;
    hdr.sim_seconds = sim_seconds_;
    hdr.cam_tx = camera_.target.x;
    hdr.cam_ty = camera_.target.y;
    hdr.cam_tz = camera_.target.z;
    hdr.cam_yaw = camera_.angle_psx.z;
    hdr.name_len = static_cast<u32>(hero_name_.size());

    host_.reload_state.resize(sizeof(ReloadHeader) + hero_name_.size());
    std::memcpy(host_.reload_state.data(), &hdr, sizeof(ReloadHeader));
    if (!hero_name_.empty()) {
        std::memcpy(host_.reload_state.data() + sizeof(ReloadHeader), hero_name_.data(), hero_name_.size());
    }
}

void Runtime::tick(f64 dt) {
    ++tick_count_;
    sim_seconds_ += dt;
    fade_.step();

    constexpr u32 kDirectional = engine::sim::HostInputUp | engine::sim::HostInputDown | engine::sim::HostInputLeft |
                                 engine::sim::HostInputRight;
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
    case GameMode::Field: {
        if ((pressed & engine::sim::HostInputPrevious) != 0u) {
            camera_.turn_yaw(-1024.0f);
        }
        if ((pressed & engine::sim::HostInputNext) != 0u) {
            camera_.turn_yaw(1024.0f);
        }

        const f32 move_speed = 4.0f * static_cast<f32>(dt);
        f32 dx = host_.input.move_x;
        f32 dz = host_.input.move_y;
        if ((host_.input.held_mask & engine::sim::HostInputLeft) != 0u) dx -= 1.0f;
        if ((host_.input.held_mask & engine::sim::HostInputRight) != 0u) dx += 1.0f;
        if ((host_.input.held_mask & engine::sim::HostInputUp) != 0u) dz -= 1.0f;
        if ((host_.input.held_mask & engine::sim::HostInputDown) != 0u) dz += 1.0f;

        if (std::abs(dx) > 1e-4f || std::abs(dz) > 1e-4f) {
            const f32 yaw_rad = camera_.angle_psx.z * (6.28318530717958647692f / 4096.0f);
            const f32 cy = std::cos(yaw_rad);
            const f32 sy = std::sin(yaw_rad);
            const f32 world_dx = (dx * cy + dz * sy) * move_speed;
            const f32 world_dz = (-dx * sy + dz * cy) * move_speed;
            if (const FieldMap* area = current_area(content)) {
                camera_.target.x =
                    std::clamp(camera_.target.x + world_dx, 0.5f, std::max(0.5f, static_cast<f32>(area->width) - 0.5f));
                camera_.target.z = std::clamp(camera_.target.z + world_dz, 0.5f,
                                              std::max(0.5f, static_cast<f32>(area->height) - 0.5f));
                camera_.target.y = sample_terrain_height(area->width, area->height, area->corner_heights,
                                                         Vec2{camera_.target.x, camera_.target.z});
            }
        }
        break;
    }
    }

    render();
}

void Runtime::on_render_extract(const engine::sim::RenderExtractEvent& /*event*/) const {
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
        host_.height > 0u ? static_cast<f32>(host_.width) / static_cast<f32>(host_.height) : (4.0f / 3.0f);
    const Span<const engine::sim::RenderImage> art(content.art.data(), content.art.size());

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
            if (area->area_id == "area024" && scene_id_ == 5u && !area->models.empty()) {
                const f32 cy =
                    sample_terrain_height(area->width, area->height, area->corner_heights, Vec2{99.5f, 13.0f});
                extra_models.push_back({0u, Vec3{99.5f, cy, 13.0f}, 0u});
            }
            AreaRenderer::render(frame, *area, camera_, canvas, story_, sim_seconds_,
                                 Span<const ModelInstance>(extra_models.data(), extra_models.size()));
        }
        break;
    }
    }

    const Vec4 fade_color = fade_.overlay_color();
    if (fade_color.w > 0.001f) {
        rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, fade_color, 60u);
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
