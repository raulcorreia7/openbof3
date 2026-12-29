#include <engine/core/utf8.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include "editor_session_internal.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace editor_ffi {

namespace {

[[nodiscard]] bool ValidCameraOverride(const engine_editor_camera_t& cam) noexcept {
    constexpr usize kVec3Count = 3u;
    constexpr usize kVec4Count = 4u;
    const auto finite3 = [](const f32 v[kVec3Count]) {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    };
    const auto finite4 = [](const f32 v[kVec4Count]) {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]) && std::isfinite(v[kVec3Count]);
    };
    return finite3(cam.target) && finite3(cam.angles) && finite4(cam.rotation) && std::isfinite(cam.distance) &&
           std::isfinite(cam.focal_length) && std::isfinite(cam.near_plane) && std::isfinite(cam.far_plane) &&
           cam.near_plane > 0.0f && cam.far_plane > cam.near_plane;
}

[[nodiscard]] bool ReadOptionalScript(const io::Mount& mount, StrView path, Str& out) {
    const auto st = mount.Stat(path);
    if (!st || st->directory) return true;
    auto text = io::ReadText(mount, path, kMaxLuauFileBytes);
    if (!text) return false;
    out = std::move(*text);
    return true;
}

[[nodiscard]] engine_editor_status_t InitStandalonePack(engine_editor_session_t& session, StrView pack_path,
                                                        sim::ModScriptSet& out_scripts) {
    const auto fs_path = core::PathFromUtf8(pack_path);
    std::error_code ec;
    const bool is_dir = std::filesystem::is_directory(fs_path, ec);
    auto mount = is_dir ? platform::MakeDirectoryMount(fs_path) : platform::MakeZipMount(fs_path);
    if (!mount) {
        return SetError(&session, ENGINE_EDITOR_IO_ERROR,
                        Str{"failed to mount pack: "} + Str{io::VfsErrorName(mount.error())});
    }
    out_scripts.mod_id = "standalone.pack";
    if (!ReadOptionalScript(**mount, "data.luau", out_scripts.data_luau) ||
        !ReadOptionalScript(**mount, "data-updates.luau", out_scripts.data_updates_luau) ||
        !ReadOptionalScript(**mount, "data-final-fixes.luau", out_scripts.data_final_fixes_luau) ||
        !ReadOptionalScript(**mount, "control.luau", out_scripts.control_luau)) {
        return SetError(&session, ENGINE_EDITOR_IO_ERROR, "failed to read pack scripts");
    }
    session.base_mounts.push_back(std::move(*mount));
    return ENGINE_EDITOR_OK;
}

[[nodiscard]] engine_editor_status_t FinishRewindRestore(engine_editor_session_t& session, u64* out_restored_tick) {
    const u64 restored = session.rewind.LatestTick().value_or(0u);
    session.current_tick = restored;
    if (session.luau) session.luau->RestoreModSaves();
    session.host->RenderExtract(1.0);
    ApplyCameraOverride(session);
    if (out_restored_tick != nullptr) *out_restored_tick = restored;
    ClearError(&session);
    return ENGINE_EDITOR_OK;
}

} // namespace

void ApplyCameraOverride(engine_editor_session_t& session) noexcept {
    if (!session.camera_override_enabled || session.host == nullptr) return;
    session.host->Runtime().Bridge().frame.camera = session.camera_override;
}

engine_editor_status_t SetupStandaloneRuntime(engine_editor_session_t& session, const engine_editor_config_t& cfg) {
    session.fixed_dt = cfg.fixed_dt > 0.0 ? cfg.fixed_dt : kDefaultFixedDt;
    const u32 cap = cfg.rewind_capacity > 0u ? cfg.rewind_capacity : kDefaultRewindCapacity;
    session.rewind = sim::RewindBuffer(sim::RewindConfig{.capacity = cap});

    session.owned.jobs = std::make_unique<core::JobSystem>(1u);
    session.owned.rng = std::make_unique<core::RNGHub>(cfg.rng_seed > 0u ? cfg.rng_seed : 1u);
    session.owned.runtime = std::make_unique<sim::SimRuntime>();
    auto& bridge = session.owned.runtime->Bridge();
    bridge.width = cfg.viewport_width > 0u ? cfg.viewport_width : sim::kDefaultViewportWidth;
    bridge.height = cfg.viewport_height > 0u ? cfg.viewport_height : sim::kDefaultViewportHeight;

    session.owned.host = std::make_unique<sim::GameHost>(*session.owned.runtime, session.owned.jobs.get(), nullptr,
                                                         &core::GlobalInterner(), session.owned.rng.get());
    session.host = session.owned.host.get();
    session.luau = std::make_unique<sim::LuauHost>(*session.owned.runtime);

    sim::ModScriptSet scripts{};
    if (cfg.pack_path != nullptr && cfg.pack_path[0] != '\0') {
        const auto st = InitStandalonePack(session, cfg.pack_path, scripts);
        if (st != ENGINE_EDITOR_OK) return st;
    }

    auto stack = BuildVfsStack(session.base_mounts, {});
    if (!stack) return SetError(&session, ENGINE_EDITOR_IO_ERROR, stack.error());
    StoreVfsState(session, std::move(*stack));
    InstallVfsBridge(session);

    if (!scripts.mod_id.empty()) {
        const std::array<sim::ModScriptSet, 1> list{scripts};
        if (auto s1 = session.luau->RunStage1Data(list); !s1) {
            return SetError(&session, ENGINE_EDITOR_SCRIPT_ERROR, s1.error().message);
        }
    }
    session.luau->Prototypes().Freeze();

    if (cfg.game_module_path != nullptr && cfg.game_module_path[0] != '\0') {
        if (!session.host->LoadDynamic(cfg.game_module_path, nullptr, false)) {
            return SetError(&session, ENGINE_EDITOR_IO_ERROR, "failed to load game module");
        }
        session.host->RenderExtract(1.0);
        (void)session.rewind.Push(0u, *session.host);
    }
    if (!scripts.control_luau.empty()) {
        const std::array<sim::ModScriptSet, 1> list{scripts};
        if (auto s2 = session.luau->RunStage2Control(list); !s2) {
            return SetError(&session, ENGINE_EDITOR_SCRIPT_ERROR, s2.error().message);
        }
    }
    return ENGINE_EDITOR_OK;
}

engine_editor_status_t StepSessionTicks(engine_editor_session_t& session, u32 tick_count) {
    if (session.rewind.Empty() && session.host->IsLoaded()) {
        (void)session.rewind.Push(session.current_tick, *session.host);
    }
    auto& world = session.host->Runtime();
    for (u32 i = 0u; i < tick_count; ++i) {
        world.BeginFrame(session.fixed_dt);
        session.host->Tick(session.fixed_dt);
        session.host->RenderExtract(1.0);
        ApplyCameraOverride(session);
        world.EndFrame();
        ++session.current_tick;
        if (session.host->IsLoaded()) {
            (void)session.rewind.Push(session.current_tick, *session.host);
        }
    }
    ClearError(&session);
    return ENGINE_EDITOR_OK;
}

engine_editor_status_t RewindSessionToTick(engine_editor_session_t& session, u64 target_tick, u64* out_restored_tick) {
    if (!session.rewind.RewindTo(target_tick, *session.host)) {
        return SetError(&session, ENGINE_EDITOR_NOT_FOUND, "no rewind snapshot at or before target tick");
    }
    return FinishRewindRestore(session, out_restored_tick);
}

engine_editor_status_t StepSessionBack(engine_editor_session_t& session, u64* out_restored_tick) {
    if (!session.rewind.StepBack(*session.host)) {
        return SetError(&session, ENGINE_EDITOR_NOT_FOUND, "insufficient rewind history to step back");
    }
    return FinishRewindRestore(session, out_restored_tick);
}

engine_editor_status_t FillTimeline(const engine_editor_session_t& session, engine_editor_timeline_t& out_timeline) {
    const u32 saved_size = out_timeline.struct_size;
    std::memset(&out_timeline, 0, sizeof(engine_editor_timeline_t));
    out_timeline.struct_size = saved_size;
    out_timeline.play_state = static_cast<u32>(session.play_state);
    out_timeline.current_tick = session.current_tick;
    const auto oldest = session.rewind.OldestTick();
    const auto latest = session.rewind.LatestTick();
    out_timeline.has_snapshots = oldest.has_value() ? 1u : 0u;
    out_timeline.oldest_tick = oldest.value_or(0u);
    out_timeline.latest_tick = latest.value_or(0u);
    out_timeline.snapshot_count = session.rewind.Size();
    out_timeline.snapshot_capacity = session.rewind.Capacity();
    out_timeline.compressed_bytes = session.rewind.TotalCompressedBytes();
    ClearError(&session);
    return ENGINE_EDITOR_OK;
}

engine_editor_status_t FillCamera(const engine_editor_session_t& session, engine_editor_camera_t& out_camera) {
    constexpr usize kWIndex = 3u;
    const u32 saved_size = out_camera.struct_size;
    std::memset(&out_camera, 0, sizeof(engine_editor_camera_t));
    out_camera.struct_size = saved_size;
    const sim::SceneCamera& src = session.host->Runtime().Bridge().frame.camera;
    out_camera.target[0] = src.target.x;
    out_camera.target[1] = src.target.y;
    out_camera.target[2] = src.target.z;
    out_camera.angles[0] = src.angles.x;
    out_camera.angles[1] = src.angles.y;
    out_camera.angles[2] = src.angles.z;
    out_camera.rotation[0] = src.rotation.x;
    out_camera.rotation[1] = src.rotation.y;
    out_camera.rotation[2] = src.rotation.z;
    out_camera.rotation[kWIndex] = src.rotation.w;
    out_camera.distance = src.distance;
    out_camera.focal_length = src.focal_length;
    out_camera.near_plane = src.near_plane;
    out_camera.far_plane = src.far_plane;
    out_camera.cut_epoch = src.cut_epoch;
    out_camera.allow_widescreen = src.allow_widescreen ? 1u : 0u;
    out_camera.active = src.active ? 1u : 0u;
    out_camera.override_enabled = session.camera_override_enabled ? 1u : 0u;
    ClearError(&session);
    return ENGINE_EDITOR_OK;
}

engine_editor_status_t ApplyCameraOverrideRequest(engine_editor_session_t& session,
                                                  const engine_editor_camera_t& camera) {
    if (camera.override_enabled == 0u) {
        session.camera_override_enabled = false;
        ClearError(&session);
        return ENGINE_EDITOR_OK;
    }
    if (!ValidCameraOverride(camera)) {
        return SetError(&session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid camera parameters");
    }
    constexpr usize kWIndex = 3u;
    session.camera_override = sim::SceneCamera{
        .target = core::Vec3{camera.target[0], camera.target[1], camera.target[2]},
        .angles = core::Vec3{camera.angles[0], camera.angles[1], camera.angles[2]},
        .rotation = core::Vec4{camera.rotation[0], camera.rotation[1], camera.rotation[2], camera.rotation[kWIndex]},
        .distance = camera.distance,
        .focal_length = camera.focal_length,
        .near_plane = camera.near_plane,
        .far_plane = camera.far_plane,
        .cut_epoch = camera.cut_epoch,
        .allow_widescreen = camera.allow_widescreen != 0u,
        .active = true,
    };
    session.camera_override_enabled = true;
    ApplyCameraOverride(session);
    ClearError(&session);
    return ENGINE_EDITOR_OK;
}

} // namespace editor_ffi
