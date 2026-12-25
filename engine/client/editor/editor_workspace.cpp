#include "editor_internal.hpp"

#include <algorithm>
#include <cmath>

namespace client {

namespace {

constexpr f32 kDefaultFreeCamDist = 12.0f;
constexpr f32 kMinFreeCamDist = 1.5f;
constexpr f32 kMaxFreeCamDist = 120.0f;
constexpr f32 kMaxFreeCamPitch = 1.48f;
constexpr f32 kDefaultFocalLength = 1.6f;
constexpr f32 kOrbitSensitivity = 3.2f;
constexpr f32 kZoomStep = 1.25f;
constexpr f32 kMaxTimeScale = 16.0f;
constexpr f32 kTimeOfDayStep = 2.0f;
constexpr f32 kHoursPerDay = 24.0f;
constexpr f32 kWeatherIntensityStep = 0.25f;
constexpr u8 kWeatherKindCount = 4u;
constexpr u8 kTonemapModeCount = 3u;
constexpr f64 kMsPerSec = 1000.0;
constexpr f32 kEpsilon = 1e-4f;
constexpr usize kMaxFrameSamples = EditorWorkspace::kFrameHistoryCapacity;
constexpr usize kP95Numerator = 95u;
constexpr usize kP95Denominator = 100u;

[[nodiscard]] bool Iequals(StrView a, StrView b) noexcept {
    if (a.size() != b.size()) return false;
    for (usize i = 0u; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

} // namespace

} // namespace client

namespace client::detail {

bool PointInRect(Vec2 pt, f32 x, f32 y, f32 w, f32 h) noexcept {
    return pt.x >= x && pt.x <= (x + w) && pt.y >= y && pt.y <= (y + h);
}

} // namespace client::detail

namespace client {

StrView EditorPlayModeName(EditorPlayMode mode) noexcept {
    switch (mode) {
    case EditorPlayMode::Edit:
        return "EDIT";
    case EditorPlayMode::Playing:
        return "PLAY";
    case EditorPlayMode::Paused:
        return "PAUSE";
    case EditorPlayMode::Stepping:
        return "STEP";
    }
    return "EDIT";
}

StrView EditorBottomTabName(EditorBottomTab tab) noexcept {
    switch (tab) {
    case EditorBottomTab::Console:
        return "console";
    case EditorBottomTab::Project:
        return "project";
    case EditorBottomTab::Profiler:
        return "profiler";
    case EditorBottomTab::VmFlags:
        return "vm";
    }
    return "console";
}

Opt<EditorBottomTab> ParseEditorBottomTab(StrView name) noexcept {
    if (Iequals(name, "console") || Iequals(name, "luau")) return EditorBottomTab::Console;
    if (Iequals(name, "project") || Iequals(name, "prototypes")) return EditorBottomTab::Project;
    if (Iequals(name, "profiler") || Iequals(name, "memory")) return EditorBottomTab::Profiler;
    if (Iequals(name, "vm") || Iequals(name, "flags") || Iequals(name, "vmflags")) return EditorBottomTab::VmFlags;
    return std::nullopt;
}

void EditorWorkspace::SetTimeScale(f32 scale) noexcept {
    if (!std::isfinite(scale)) return;
    m_time_scale = std::clamp(scale, 0.0f, kMaxTimeScale);
}

void EditorWorkspace::CycleTimeScale() noexcept {
    usize next_idx = 0u;
    for (usize i = 0u; i < kEditorTimeScalePresets.size(); ++i) {
        if (std::abs(m_time_scale - kEditorTimeScalePresets[i]) < kEpsilon) {
            next_idx = (i + 1u) % kEditorTimeScalePresets.size();
            break;
        }
        if (kEditorTimeScalePresets[i] > m_time_scale) {
            next_idx = i;
            break;
        }
    }
    m_time_scale = kEditorTimeScalePresets[next_idx];
}

void EditorWorkspace::SetAllGizmos(bool enabled) noexcept {
    m_gizmos.show_grid = enabled;
    m_gizmos.show_bounds = enabled;
    m_gizmos.show_camera_reticle = enabled;
    m_gizmos.show_walkmesh = enabled;
    m_gizmos.show_triggers = enabled;
}

GoldenDiffStats EditorWorkspace::ComputeGoldenPixelDiff(ByteSpan actual_rgba, ByteSpan golden_rgba, u32 width,
                                                        u32 height, std::vector<byte>* out_diff_rgba) {
    constexpr usize kRgbaStride = 4u;
    constexpr usize kRgbChannels = 3u;
    constexpr usize kAlphaOffset = 3u;
    constexpr u32 kHeatGain = 4u;
    constexpr u32 kByteMax = 255u;
    constexpr u8 kMatchGreen = 48u;
    constexpr u8 kMatchBlue = 64u;
    constexpr u8 kDiffAlpha = 220u;
    constexpr f64 kMinMse = 1e-9;
    constexpr f64 kPsnrScale = 10.0;
    constexpr f64 kMaxChannelF = 255.0;
    constexpr f64 kPerfectPsnrDb = 99.9;
    constexpr f64 kPercentScale = 100.0;

    GoldenDiffStats stats{};
    const usize pixel_count = static_cast<usize>(width) * static_cast<usize>(height);
    const usize byte_count = pixel_count * kRgbaStride;
    if (pixel_count == 0u || actual_rgba.size() < byte_count || golden_rgba.size() < byte_count) {
        return stats;
    }
    stats.active = true;
    if (out_diff_rgba != nullptr) {
        out_diff_rgba->resize(byte_count);
    }
    f64 sum_abs = 0.0;
    f64 sum_sq = 0.0;
    usize diff_pixels = 0u;
    u32 max_diff = 0u;
    for (usize i = 0u; i < pixel_count; ++i) {
        const usize base = i * kRgbaStride;
        u32 px_max = 0u;
        for (usize c = 0u; c < kRgbChannels; ++c) {
            const i32 a = static_cast<i32>(static_cast<u8>(actual_rgba[base + c]));
            const i32 g = static_cast<i32>(static_cast<u8>(golden_rgba[base + c]));
            const u32 d = static_cast<u32>(std::abs(a - g));
            sum_abs += static_cast<f64>(d);
            sum_sq += static_cast<f64>(d) * static_cast<f64>(d);
            px_max = std::max(px_max, d);
        }
        if (px_max > 0u) ++diff_pixels;
        max_diff = std::max(max_diff, px_max);
        if (out_diff_rgba != nullptr) {
            const u8 heat = static_cast<u8>(std::min<u32>(kByteMax, px_max * kHeatGain));
            (*out_diff_rgba)[base] = static_cast<byte>(heat);
            (*out_diff_rgba)[base + 1u] = static_cast<byte>(px_max == 0u ? kMatchGreen : 0u);
            (*out_diff_rgba)[base + 2u] =
                static_cast<byte>(px_max == 0u ? kMatchBlue : static_cast<u8>(kByteMax - heat));
            (*out_diff_rgba)[base + kAlphaOffset] = static_cast<byte>(kDiffAlpha);
        }
    }
    const f64 channels = static_cast<f64>(pixel_count) * static_cast<f64>(kRgbChannels);
    stats.mae = sum_abs / channels;
    const f64 mse = sum_sq / channels;
    stats.psnr_db = mse > kMinMse ? (kPsnrScale * std::log10((kMaxChannelF * kMaxChannelF) / mse)) : kPerfectPsnrDb;
    stats.diff_pct = (static_cast<f64>(diff_pixels) * kPercentScale) / static_cast<f64>(pixel_count);
    stats.max_channel_diff = max_diff;
    return stats;
}

void EditorWorkspace::SetFreeCamEnabled(bool enabled, const sim::RenderFrameOutput* seed_frame) noexcept {
    if (enabled && !m_free_cam.enabled && seed_frame != nullptr) {
        if (seed_frame->camera.active) {
            m_free_cam.target = seed_frame->camera.target;
            m_free_cam.pitch = std::clamp(seed_frame->camera.angles.x, -kMaxFreeCamPitch, kMaxFreeCamPitch);
            m_free_cam.yaw = seed_frame->camera.angles.z;
            m_free_cam.distance = seed_frame->camera.distance > 0.0f
                                      ? std::clamp(seed_frame->camera.distance, kMinFreeCamDist, kMaxFreeCamDist)
                                      : kDefaultFreeCamDist;
        } else {
            m_free_cam.target = seed_frame->position;
        }
    }
    m_free_cam.enabled = enabled;
    if (!enabled) m_orbiting = false;
}

void EditorWorkspace::CaptureEditSnapshot(sim::SimWorld& world, sim::GameHost* host) {
    m_edit_world_snapshot = sim::SaveWorldBinary(world.Registry(), &world.DynamicStorage(), &world.ModSaves());
    m_has_world_snapshot = true;
    m_edit_module_bytes.clear();
    m_edit_module_schema = 0u;
    m_has_module_snapshot = (host != nullptr) && host->SaveModuleState(m_edit_module_schema, m_edit_module_bytes);
}

void EditorWorkspace::RestoreEditSnapshot(sim::SimWorld& world, sim::GameHost* host) {
    if (m_has_world_snapshot) {
        (void)sim::LoadWorldBinary(world.Registry(), m_edit_world_snapshot.bytes, &world.DynamicStorage(),
                                   &world.ModSaves());
        m_edit_world_snapshot.bytes.clear();
        m_has_world_snapshot = false;
    }
    if (m_has_module_snapshot && host != nullptr) {
        (void)host->RestoreModuleState(m_edit_module_schema, m_edit_module_bytes);
    }
    m_edit_module_bytes.clear();
    m_edit_module_schema = 0u;
    m_has_module_snapshot = false;
}

bool EditorWorkspace::Play(sim::SimWorld& world, sim::GameHost* host) {
    if (m_play_mode == EditorPlayMode::Edit) {
        CaptureEditSnapshot(world, host);
    }
    m_step_pending = false;
    m_play_mode = EditorPlayMode::Playing;
    return true;
}

bool EditorWorkspace::Pause() noexcept {
    if (m_play_mode != EditorPlayMode::Playing && m_play_mode != EditorPlayMode::Stepping) return false;
    m_step_pending = false;
    m_play_mode = EditorPlayMode::Paused;
    return true;
}

bool EditorWorkspace::Stop(sim::SimWorld& world, sim::GameHost* host) {
    if (m_play_mode == EditorPlayMode::Edit && !HasEditSnapshot()) return false;
    m_step_pending = false;
    RestoreEditSnapshot(world, host);
    m_play_mode = EditorPlayMode::Edit;
    return true;
}

bool EditorWorkspace::Step(sim::SimWorld& world, sim::GameHost* host) {
    if (m_play_mode == EditorPlayMode::Edit) {
        CaptureEditSnapshot(world, host);
    }
    m_play_mode = EditorPlayMode::Stepping;
    m_step_pending = true;
    return true;
}

bool EditorWorkspace::ConsumeStepTick() noexcept {
    if (!m_step_pending) return false;
    m_step_pending = false;
    m_play_mode = EditorPlayMode::Paused;
    return true;
}

void EditorWorkspace::RecordFrame(f64 frame_ms, u32 sim_ticks, const sim::RenderFrameOutput& frame) noexcept {
    const f64 clamped = (std::isfinite(frame_ms) && frame_ms >= 0.0) ? frame_ms : 0.0;
    m_frames[m_frame_head] = FrameSample{
        clamped,
        sim_ticks,
        frame.quads.size(),
        frame.triangles.size(),
        frame.labels.size(),
        frame.images.size(),
        frame.world_meshes.size(),
        frame.world_sprites.size(),
    };
    m_frame_head = (m_frame_head + 1u) % kMaxFrameSamples;
    if (m_frame_count < kMaxFrameSamples) ++m_frame_count;
}

EditorFrameStats EditorWorkspace::FrameStats() const noexcept {
    EditorFrameStats stats{};
    stats.sample_count = m_frame_count;
    if (m_frame_count == 0u) return stats;

    const usize latest_idx = (m_frame_head + kMaxFrameSamples - 1u) % kMaxFrameSamples;
    const FrameSample& latest = m_frames[latest_idx];
    stats.last_ms = latest.frame_ms;
    stats.fps = latest.frame_ms > 0.0 ? (kMsPerSec / latest.frame_ms) : 0.0;
    stats.sim_ticks = latest.sim_ticks;
    stats.quads = latest.quads;
    stats.tris = latest.tris;
    stats.labels = latest.labels;
    stats.images = latest.images;
    stats.world_meshes = latest.world_meshes;
    stats.world_sprites = latest.world_sprites;

    std::array<f64, kMaxFrameSamples> sorted{};
    f64 sum = 0.0;
    for (usize i = 0u; i < m_frame_count; ++i) {
        const f64 ms = m_frames[i].frame_ms;
        sorted[i] = ms;
        sum += ms;
    }
    std::sort(sorted.begin(), sorted.begin() + static_cast<isize>(m_frame_count));
    stats.avg_ms = sum / static_cast<f64>(m_frame_count);
    stats.min_ms = sorted[0];
    stats.max_ms = sorted[m_frame_count - 1u];
    const usize p95_idx = std::min(m_frame_count - 1u, (m_frame_count * kP95Numerator) / kP95Denominator);
    stats.p95_ms = sorted[p95_idx];
    return stats;
}

f64 EditorWorkspace::FrameHistorySampleMs(usize age_from_oldest) const noexcept {
    if (age_from_oldest >= m_frame_count) return 0.0;
    const usize start = (m_frame_head + kMaxFrameSamples - m_frame_count) % kMaxFrameSamples;
    return m_frames[(start + age_from_oldest) % kMaxFrameSamples].frame_ms;
}

void EditorWorkspace::SeedEnvironmentFromFrame(const sim::RenderFrameOutput& frame) noexcept {
    if (m_env.active) return;
    m_env.time_of_day = frame.environment.time_of_day;
    m_env.weather_kind = frame.environment.weather_kind;
    m_env.weather_intensity = frame.environment.weather_intensity;
    m_env.tonemap = frame.environment.tonemap;
    m_env.allow_widescreen = frame.camera.allow_widescreen;
    m_env.hd_lighting = frame.environment.hd_lighting;
    m_env.active = true;
}

bool EditorWorkspace::DispatchToggleAction(EditorActionId action, const sim::RenderFrameOutput& frame) noexcept {
    switch (action) {
    case EditorActionId::ToggleGrid:
        m_gizmos.show_grid = !m_gizmos.show_grid;
        return true;
    case EditorActionId::ToggleBounds:
        m_gizmos.show_bounds = !m_gizmos.show_bounds;
        return true;
    case EditorActionId::ToggleCameraReticle:
        m_gizmos.show_camera_reticle = !m_gizmos.show_camera_reticle;
        return true;
    case EditorActionId::ToggleWalkmesh:
        m_gizmos.show_walkmesh = !m_gizmos.show_walkmesh;
        return true;
    case EditorActionId::ToggleTriggers:
        m_gizmos.show_triggers = !m_gizmos.show_triggers;
        return true;
    case EditorActionId::ToggleGoldenDiff:
        m_golden_diff_overlay = !m_golden_diff_overlay;
        return true;
    case EditorActionId::ToggleFreeCam:
        SetFreeCamEnabled(!m_free_cam.enabled, &frame);
        return true;
    case EditorActionId::SelectTabConsole:
        m_bottom_tab = EditorBottomTab::Console;
        return true;
    case EditorActionId::SelectTabProject:
        m_bottom_tab = EditorBottomTab::Project;
        return true;
    case EditorActionId::SelectTabProfiler:
        m_bottom_tab = EditorBottomTab::Profiler;
        return true;
    case EditorActionId::SelectTabVmFlags:
        m_bottom_tab = EditorBottomTab::VmFlags;
        return true;
    default:
        return false;
    }
}

bool EditorWorkspace::DispatchEnvAction(EditorActionId action, const sim::RenderFrameOutput& frame) noexcept {
    switch (action) {
    case EditorActionId::CycleTimeOfDay:
        SeedEnvironmentFromFrame(frame);
        m_env.time_of_day = std::fmod(m_env.time_of_day + kTimeOfDayStep, kHoursPerDay);
        return true;
    case EditorActionId::CycleWeatherKind:
        SeedEnvironmentFromFrame(frame);
        m_env.weather_kind = static_cast<u8>((m_env.weather_kind + 1u) % kWeatherKindCount);
        return true;
    case EditorActionId::CycleWeatherIntensity:
        SeedEnvironmentFromFrame(frame);
        m_env.weather_intensity += kWeatherIntensityStep;
        if (m_env.weather_intensity > 1.0f + kEpsilon) m_env.weather_intensity = 0.0f;
        m_env.weather_intensity = std::clamp(m_env.weather_intensity, 0.0f, 1.0f);
        return true;
    case EditorActionId::CycleTonemap:
        SeedEnvironmentFromFrame(frame);
        m_env.tonemap = static_cast<u8>((m_env.tonemap + 1u) % kTonemapModeCount);
        return true;
    case EditorActionId::ToggleWidescreen:
        SeedEnvironmentFromFrame(frame);
        m_env.allow_widescreen = !m_env.allow_widescreen;
        return true;
    case EditorActionId::ToggleHdLighting:
        SeedEnvironmentFromFrame(frame);
        m_env.hd_lighting = !m_env.hd_lighting;
        return true;
    default:
        return false;
    }
}

namespace {

bool DispatchReloadAction(EditorActionId action, const EditorActions& actions) {
    switch (action) {
    case EditorActionId::ReloadGame:
        if (actions.reload_game) actions.reload_game();
        return true;
    case EditorActionId::ReloadMods:
        if (actions.reload_mods) actions.reload_mods();
        return true;
    case EditorActionId::ReloadAssets:
        if (actions.reload_assets) actions.reload_assets();
        return true;
    case EditorActionId::ReloadShaders:
        if (actions.reload_shaders) actions.reload_shaders();
        return true;
    default:
        return false;
    }
}

} // namespace

bool EditorWorkspace::DispatchHitAction(const EditorHitRect& hit, const sim::RenderFrameOutput& frame,
                                        sim::SimWorld* world, sim::GameHost* host, const EditorActions& actions) {
    if (DispatchToggleAction(hit.action, frame) || DispatchEnvAction(hit.action, frame)) return true;
    if (DispatchReloadAction(hit.action, actions)) return true;
    switch (hit.action) {
    case EditorActionId::Play:
        return world ? Play(*world, host) : false;
    case EditorActionId::Pause:
        (void)Pause();
        return true;
    case EditorActionId::Stop:
        return world ? Stop(*world, host) : false;
    case EditorActionId::Step:
        return world ? Step(*world, host) : false;
    case EditorActionId::CycleTimeScale:
        CycleTimeScale();
        return true;
    case EditorActionId::SelectEntity:
        m_selected_entity = hit.payload;
        return true;
    default:
        return false;
    }
}

bool EditorWorkspace::HandleViewportMouse(const MouseState& mouse, const sim::RenderFrameOutput& frame) noexcept {
    const bool in_viewport = detail::PointInRect(mouse.normalized_pos, detail::kViewportX, detail::kViewportBodyY,
                                                 detail::kViewportW, detail::kViewportBodyH);
    const bool right_down = (mouse.held_buttons & kMouseButtonRight) != 0u;
    if (right_down && ((mouse.pressed_buttons & kMouseButtonRight) != 0u) && in_viewport) {
        if (!m_free_cam.enabled) SetFreeCamEnabled(true, &frame);
        m_orbiting = true;
        m_prev_mouse_pos = mouse.normalized_pos;
        return true;
    }
    if (!right_down) m_orbiting = false;
    if (m_orbiting) {
        const Vec2 delta = mouse.normalized_pos - m_prev_mouse_pos;
        m_prev_mouse_pos = mouse.normalized_pos;
        m_free_cam.yaw -= delta.x * kOrbitSensitivity;
        m_free_cam.pitch =
            std::clamp(m_free_cam.pitch + delta.y * kOrbitSensitivity, -kMaxFreeCamPitch, kMaxFreeCamPitch);
        return true;
    }
    if (in_viewport && m_free_cam.enabled && mouse.wheel_y != 0) {
        m_free_cam.distance = std::clamp(m_free_cam.distance - static_cast<f32>(mouse.wheel_y) * kZoomStep,
                                         kMinFreeCamDist, kMaxFreeCamDist);
        return true;
    }
    return false;
}

bool EditorWorkspace::HandleMouse(const MouseState& mouse, const sim::RenderFrameOutput& frame, sim::SimWorld* world,
                                  sim::GameHost* host, const EditorActions& actions) {
    if (!m_open) return false;
    if (HandleViewportMouse(mouse, frame)) return true;

    const bool in_hierarchy =
        detail::PointInRect(mouse.normalized_pos, 0.0f, detail::kToolbarH, detail::kLeftDockW, detail::kCenterDockH);
    if (in_hierarchy && mouse.wheel_y != 0) {
        if (mouse.wheel_y < 0) {
            m_entity_scroll += static_cast<usize>(-mouse.wheel_y);
        } else {
            const auto up = static_cast<usize>(mouse.wheel_y);
            m_entity_scroll = m_entity_scroll > up ? (m_entity_scroll - up) : 0u;
        }
        return true;
    }

    if ((mouse.pressed_buttons & kMouseButtonLeft) != 0u) {
        for (const auto& hit : m_hit_rects) {
            if (detail::PointInRect(mouse.normalized_pos, hit.x, hit.y, hit.w, hit.h)) {
                return DispatchHitAction(hit, frame, world, host, actions);
            }
        }
        const bool in_viewport = detail::PointInRect(mouse.normalized_pos, detail::kViewportX, detail::kViewportBodyY,
                                                     detail::kViewportW, detail::kViewportBodyH);
        return !in_viewport;
    }
    return false;
}

void EditorWorkspace::ApplyCameraOverride(sim::RenderFrameOutput& frame) noexcept {
    if (!m_open || !m_free_cam.enabled || m_camera_overridden) return;
    m_saved_camera = frame.camera;
    m_camera_overridden = true;
    frame.camera.active = true;
    frame.camera.target = m_free_cam.target;
    frame.camera.angles = {m_free_cam.pitch, 0.0f, m_free_cam.yaw};
    frame.camera.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
    frame.camera.distance = std::clamp(m_free_cam.distance, kMinFreeCamDist, kMaxFreeCamDist);
    if (frame.camera.focal_length <= 0.0f) frame.camera.focal_length = kDefaultFocalLength;
    if (frame.camera.near_plane <= 0.0f) frame.camera.near_plane = sim::kDefaultSceneNearPlane;
    if (frame.camera.far_plane <= frame.camera.near_plane) frame.camera.far_plane = sim::kDefaultSceneFarPlane;
}

void EditorWorkspace::RestoreCameraOverride(sim::RenderFrameOutput& frame) noexcept {
    if (!m_camera_overridden) return;
    frame.camera = m_saved_camera;
    m_camera_overridden = false;
}

void EditorWorkspace::ApplyEnvironmentOverride(sim::RenderFrameOutput& frame) noexcept {
    if (!m_open || !m_env.active || m_env_overridden) return;
    m_saved_environment = frame.environment;
    m_saved_allow_widescreen = frame.camera.allow_widescreen;
    m_env_overridden = true;
    frame.environment.time_of_day = m_env.time_of_day;
    frame.environment.weather_kind = m_env.weather_kind;
    frame.environment.weather_intensity = m_env.weather_intensity;
    frame.environment.tonemap = m_env.tonemap;
    frame.environment.hd_lighting = m_env.hd_lighting;
    frame.camera.allow_widescreen = m_env.allow_widescreen;
}

void EditorWorkspace::RestoreEnvironmentOverride(sim::RenderFrameOutput& frame) noexcept {
    if (!m_env_overridden) return;
    frame.environment = m_saved_environment;
    frame.camera.allow_widescreen = m_saved_allow_widescreen;
    m_env_overridden = false;
}

void EditorWorkspace::Draw(sim::RenderFrameOutput& frame, const EditorSnapshot& snapshot, u32 width, u32 height) {
    if (!m_open || width == 0u || height == 0u) return;
    if (m_lent || m_camera_overridden || m_env_overridden) Reclaim(frame);

    ApplyCameraOverride(frame);
    ApplyEnvironmentOverride(frame);

    const usize q0 = frame.quads.size();
    const usize l0 = frame.labels.size();
    const usize t0 = frame.triangles.size();
    m_hit_rects.clear();

    detail::DrawEditorGizmos(frame, m_gizmos, m_selected_entity, snapshot.world, width, height);
    const EditorFrameStats stats = FrameStats();
    const detail::EditorPanelContext ctx{*this, snapshot, stats, width, height};
    detail::DrawEditorPanels(frame, ctx, m_hit_rects);

    m_lent_quad_count = frame.quads.size() - q0;
    m_lent_label_count = frame.labels.size() - l0;
    m_lent_tri_count = frame.triangles.size() - t0;
    m_lent = m_lent_quad_count > 0u || m_lent_label_count > 0u || m_lent_tri_count > 0u;
}

void EditorWorkspace::Reclaim(sim::RenderFrameOutput& frame) noexcept {
    if (m_lent) {
        detail::ReclaimTailInLayerRange(frame.triangles, m_lent_tri_count, kEditorLayerBase, kEditorLayerSpan);
        m_lent_tri_count = 0u;
        detail::ReclaimOverlay(frame, m_lent, m_lent_quad_count, m_lent_label_count, kEditorLayerBase,
                               kEditorLayerSpan);
    }
    RestoreEnvironmentOverride(frame);
    RestoreCameraOverride(frame);
}

} // namespace client
