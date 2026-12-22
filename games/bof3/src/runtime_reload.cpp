#include <bof3/map_geometry.hpp>

#include "runtime.hpp"

#include <algorithm>
#include <cstring>

namespace bof3 {
namespace {

constexpr u32 kReloadMagic = 0x424f4652u; // "BOFR"
constexpr u32 kReloadVersion = 3u;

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
    f32 cam_yaw = kDefaultFieldCameraYawRad;
    u32 name_len = 0u;
};

} // namespace

u32 Runtime::find_area_index(const GameContent& content, core::StrView area_id) noexcept {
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
    camera_.angles_rad.z = hdr.cam_yaw;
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
    hdr.cam_yaw = camera_.angles_rad.z;
    hdr.name_len = static_cast<u32>(hero_name_.size());

    host_.reload_state.resize(sizeof(ReloadHeader) + hero_name_.size());
    std::memcpy(host_.reload_state.data(), &hdr, sizeof(ReloadHeader));
    if (!hero_name_.empty()) {
        std::memcpy(host_.reload_state.data() + sizeof(ReloadHeader), hero_name_.data(), hero_name_.size());
    }
}

} // namespace bof3
