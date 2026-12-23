#include <bof3/map_geometry.hpp>

#include "runtime.hpp"

#include <algorithm>
#include <cstring>

namespace bof3 {
namespace {

constexpr u32 kReloadMagic = 0x424f4652u; // "BOFR"
constexpr u32 kReloadVersion = 3u;
constexpr u32 kNewGameSceneId = 5u;
constexpr Vec2 kNewGameStartPos{99.5f, 13.0f};
constexpr u32 kNewGameFadeInFrames = 16u;
constexpr u8 kMessageSpeedCount = 3u;
constexpr u8 kWindowStyleCount = 4u;
constexpr u8 kWindowClutCount = 4u;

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

u32 Runtime::FindAreaIndex(const GameContent& content, core::StrView area_id) noexcept {
    for (u32 i = 0u; i < content.areas.size(); ++i) {
        if (content.areas[i].area_id == area_id) return i;
    }
    return 0u;
}

const FieldMap* Runtime::CurrentArea(const GameContent& content) const noexcept {
    if (m_area_index < content.areas.size()) return &content.areas[m_area_index];
    return content.areas.empty() ? nullptr : &content.areas.front();
}

void Runtime::EnterNewGame(const GameContent& content) {
    m_mode = GameMode::Field;
    m_area_index = FindAreaIndex(content, "area024");
    m_scene_id = kNewGameSceneId;
    m_scene_step = 0u;
    m_story = {};
    m_story.chapter = 0u;
    m_story.scenario = 0u;
    m_story.scene = m_scene_id;
    m_story.step = m_scene_step;

    m_camera = FieldCamera{};
    const FieldMap* area = CurrentArea(content);
    const f32 ground_y =
        area != nullptr ? SampleTerrainHeight(area->width, area->height, area->corner_heights, kNewGameStartPos) : 0.0f;
    m_camera.target = {kNewGameStartPos.x, ground_y, kNewGameStartPos.y};
    m_camera.RebuildBasis();
    m_fade.Start(FadeKind::BlackIn, kNewGameFadeInFrames);
}

void Runtime::Start(bool is_reload) {
    m_camera.RebuildBasis();
    if (!is_reload || m_host.reload_state.size() < sizeof(ReloadHeader)) {
        m_mode = GameMode::Title;
        m_title.Reset();
        m_start_screen.Reset();
        m_name_entry.Reset(m_hero_name);
        m_config_window.Reset();
        Render();
        return;
    }

    ReloadHeader hdr{};
    std::memcpy(&hdr, m_host.reload_state.data(), sizeof(ReloadHeader));
    if (hdr.magic != kReloadMagic || hdr.version != kReloadVersion) {
        m_mode = GameMode::Title;
        m_title.Reset();
        Render();
        return;
    }

    m_mode = static_cast<GameMode>(std::min<u8>(hdr.mode, static_cast<u8>(GameMode::Field)));
    m_options.message_speed = hdr.message_speed % kMessageSpeedCount;
    m_options.window_style = hdr.window_style % kWindowStyleCount;
    m_options.window_clut = hdr.window_clut % kWindowClutCount;
    m_options.mono_sound = hdr.mono_sound != 0u;
    m_options.autorun = hdr.autorun != 0u;
    m_options.controller_preset = hdr.controller_preset & 1u;
    m_area_index = hdr.area_index;
    m_scene_id = hdr.scene_id;
    m_scene_step = hdr.scene_step;
    m_story.scene = m_scene_id;
    m_story.step = m_scene_step;
    m_tick_count = hdr.tick_count;
    m_reload_count = hdr.reload_count + 1u;
    m_sim_seconds = hdr.sim_seconds;
    m_camera.target = {hdr.cam_tx, hdr.cam_ty, hdr.cam_tz};
    m_camera.angles_rad.z = hdr.cam_yaw;
    m_camera.RebuildBasis();

    if (hdr.name_len > 0u && sizeof(ReloadHeader) + hdr.name_len <= m_host.reload_state.size()) {
        m_hero_name.assign(reinterpret_cast<const char*>(m_host.reload_state.data() + sizeof(ReloadHeader)),
                           hdr.name_len);
    }
    Render();
}

void Runtime::Suspend() {
    ReloadHeader hdr{};
    hdr.mode = static_cast<u8>(m_mode);
    hdr.message_speed = m_options.message_speed;
    hdr.window_style = m_options.window_style;
    hdr.window_clut = m_options.window_clut;
    hdr.mono_sound = m_options.mono_sound ? 1u : 0u;
    hdr.autorun = m_options.autorun ? 1u : 0u;
    hdr.controller_preset = m_options.controller_preset;
    hdr.area_index = m_area_index;
    hdr.scene_id = m_scene_id;
    hdr.scene_step = m_scene_step;
    hdr.tick_count = m_tick_count;
    hdr.reload_count = m_reload_count;
    hdr.sim_seconds = m_sim_seconds;
    hdr.cam_tx = m_camera.target.x;
    hdr.cam_ty = m_camera.target.y;
    hdr.cam_tz = m_camera.target.z;
    hdr.cam_yaw = m_camera.angles_rad.z;
    hdr.name_len = static_cast<u32>(m_hero_name.size());

    m_host.reload_state.resize(sizeof(ReloadHeader) + m_hero_name.size());
    std::memcpy(m_host.reload_state.data(), &hdr, sizeof(ReloadHeader));
    if (!m_hero_name.empty()) {
        std::memcpy(m_host.reload_state.data() + sizeof(ReloadHeader), m_hero_name.data(), m_hero_name.size());
    }
}

} // namespace bof3
