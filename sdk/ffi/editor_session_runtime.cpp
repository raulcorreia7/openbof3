#include <engine/core/utf8.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include "editor_session_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <numeric>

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

constexpr u32 kMaxRenderDim = 8192u;
constexpr u32 kFallbackRenderWidth = 320u;
constexpr u32 kFallbackRenderHeight = 240u;
constexpr usize kRgbaChannels = 4u;
constexpr usize kChannelA = 3u;
constexpr u8 kOpaqueAlpha = 255u;
constexpr f32 kColorScale = 255.0f;
constexpr f32 kQuarterAdditiveScale = 0.25f;
constexpr u32 kGridStep = 32u;
constexpr u32 kGridMask = 31u;
constexpr u32 kGridBoostR = 18u;
constexpr u32 kGridBoostG = 24u;
constexpr u32 kGridBoostB = 32u;
constexpr f32 kBackdropBaseR = 18.0f;
constexpr f32 kBackdropSpanR = 14.0f;
constexpr f32 kBackdropBaseG = 24.0f;
constexpr f32 kBackdropSpanG = 18.0f;
constexpr f32 kBackdropBaseB = 36.0f;
constexpr f32 kBackdropSpanB = 28.0f;
constexpr f32 kCamShiftScale = 4.0f;
constexpr f32 kMinTriangleArea = 1e-5f;
constexpr f32 kSpriteMaxPos = 0.96f;
constexpr f32 kSpriteMinSize = 0.02f;
constexpr f32 kSpriteMaxSize = 0.25f;

[[nodiscard]] u8 FloatToU8(f32 v) noexcept {
    const f32 clamped = std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f);
    return static_cast<u8>(std::lround(clamped * kColorScale));
}

void BlendPixel(u8* dst, f32 sr, f32 sg, f32 sb, f32 sa, sim::BlendMode blend) noexcept {
    const f32 alpha = std::clamp(std::isfinite(sa) ? sa : 0.0f, 0.0f, 1.0f);
    if (alpha <= 0.0f) return;
    const f32 dr = static_cast<f32>(dst[0]) / kColorScale;
    const f32 dg = static_cast<f32>(dst[1]) / kColorScale;
    const f32 db = static_cast<f32>(dst[2]) / kColorScale;
    f32 out_r = 0.0f;
    f32 out_g = 0.0f;
    f32 out_b = 0.0f;
    if (blend == sim::BlendMode::Additive || blend == sim::BlendMode::QuarterAdditive) {
        const f32 scale = blend == sim::BlendMode::QuarterAdditive ? kQuarterAdditiveScale * alpha : alpha;
        out_r = std::min(1.0f, dr + sr * scale);
        out_g = std::min(1.0f, dg + sg * scale);
        out_b = std::min(1.0f, db + sb * scale);
    } else if (blend == sim::BlendMode::Subtractive) {
        out_r = std::max(0.0f, dr - sr * alpha);
        out_g = std::max(0.0f, dg - sg * alpha);
        out_b = std::max(0.0f, db - sb * alpha);
    } else {
        const f32 inv = 1.0f - alpha;
        out_r = sr * alpha + dr * inv;
        out_g = sg * alpha + dg * inv;
        out_b = sb * alpha + db * inv;
    }
    dst[0] = FloatToU8(out_r);
    dst[1] = FloatToU8(out_g);
    dst[2] = FloatToU8(out_b);
    dst[kChannelA] = kOpaqueAlpha;
}

void FillStudioBackdrop(u8* out_rgba, u32 width, u32 height, u64 tick, const sim::SceneCamera& cam) noexcept {
    const u32 scroll = static_cast<u32>((tick * 2u) & kGridMask);
    const i32 cam_shift = static_cast<i32>(std::lround(cam.target.x * kCamShiftScale)) & static_cast<i32>(kGridMask);
    for (u32 y = 0u; y < height; ++y) {
        const f32 t = height > 1u ? static_cast<f32>(y) / static_cast<f32>(height - 1u) : 0.0f;
        const u8 base_r = static_cast<u8>(kBackdropBaseR + t * kBackdropSpanR);
        const u8 base_g = static_cast<u8>(kBackdropBaseG + t * kBackdropSpanG);
        const u8 base_b = static_cast<u8>(kBackdropBaseB + t * kBackdropSpanB);
        const bool h_line = ((y + scroll) % kGridStep) == 0u;
        for (u32 x = 0u; x < width; ++x) {
            const bool v_line = ((x + static_cast<u32>(cam_shift)) % kGridStep) == 0u;
            u8* px = out_rgba + ((static_cast<usize>(y) * width + x) * kRgbaChannels);
            if (h_line || v_line) {
                px[0] = static_cast<u8>(std::min<u32>(kOpaqueAlpha, base_r + kGridBoostR));
                px[1] = static_cast<u8>(std::min<u32>(kOpaqueAlpha, base_g + kGridBoostG));
                px[2] = static_cast<u8>(std::min<u32>(kOpaqueAlpha, base_b + kGridBoostB));
            } else {
                px[0] = base_r;
                px[1] = base_g;
                px[2] = base_b;
            }
            px[kChannelA] = kOpaqueAlpha;
        }
    }
}

void RasterizeImage(u8* out_rgba, u32 width, u32 height, const sim::RenderImage& img) noexcept {
    const core::byte* src_bytes = !img.rgba.empty() ? img.rgba.data() : img.view.data();
    const usize src_size = !img.rgba.empty() ? img.rgba.size() : img.view.size();
    if (src_bytes == nullptr || img.width == 0u || img.height == 0u ||
        src_size < static_cast<usize>(img.width) * static_cast<usize>(img.height) * kRgbaChannels) {
        return;
    }
    const i32 x0 =
        std::clamp<i32>(static_cast<i32>(std::floor(img.x * static_cast<f32>(width))), 0, static_cast<i32>(width));
    const i32 y0 =
        std::clamp<i32>(static_cast<i32>(std::floor(img.y * static_cast<f32>(height))), 0, static_cast<i32>(height));
    const i32 x1 = std::clamp<i32>(static_cast<i32>(std::ceil((img.x + img.w) * static_cast<f32>(width))), 0,
                                   static_cast<i32>(width));
    const i32 y1 = std::clamp<i32>(static_cast<i32>(std::ceil((img.y + img.h) * static_cast<f32>(height))), 0,
                                   static_cast<i32>(height));
    if (x0 >= x1 || y0 >= y1) return;
    const f32 inv_w = 1.0f / static_cast<f32>(x1 - x0);
    const f32 inv_h = 1.0f / static_cast<f32>(y1 - y0);
    for (i32 y = y0; y < y1; ++y) {
        const f32 v = (static_cast<f32>(y - y0) + 0.5f) * inv_h;
        const u32 sy = std::min<u32>(img.height - 1u, static_cast<u32>(v * static_cast<f32>(img.height)));
        for (i32 x = x0; x < x1; ++x) {
            const f32 u = (static_cast<f32>(x - x0) + 0.5f) * inv_w;
            const u32 sx = std::min<u32>(img.width - 1u, static_cast<u32>(u * static_cast<f32>(img.width)));
            const usize src_off = (static_cast<usize>(sy) * img.width + sx) * kRgbaChannels;
            const f32 sr = static_cast<f32>(std::to_integer<u8>(src_bytes[src_off])) / kColorScale;
            const f32 sg = static_cast<f32>(std::to_integer<u8>(src_bytes[src_off + 1u])) / kColorScale;
            const f32 sb = static_cast<f32>(std::to_integer<u8>(src_bytes[src_off + 2u])) / kColorScale;
            const f32 sa = static_cast<f32>(std::to_integer<u8>(src_bytes[src_off + kChannelA])) / kColorScale;
            BlendPixel(out_rgba + ((static_cast<usize>(y) * width + static_cast<usize>(x)) * kRgbaChannels), sr, sg, sb,
                       sa, sim::BlendMode::Alpha);
        }
    }
}

void RasterizeQuad(u8* out_rgba, u32 width, u32 height, const sim::RenderQuad2D& q) noexcept {
    if (q.w <= 0.0f || q.h <= 0.0f) return;
    const i32 x0 =
        std::clamp<i32>(static_cast<i32>(std::floor(q.x * static_cast<f32>(width))), 0, static_cast<i32>(width));
    const i32 y0 =
        std::clamp<i32>(static_cast<i32>(std::floor(q.y * static_cast<f32>(height))), 0, static_cast<i32>(height));
    const i32 x1 =
        std::clamp<i32>(static_cast<i32>(std::ceil((q.x + q.w) * static_cast<f32>(width))), 0, static_cast<i32>(width));
    const i32 y1 = std::clamp<i32>(static_cast<i32>(std::ceil((q.y + q.h) * static_cast<f32>(height))), 0,
                                   static_cast<i32>(height));
    for (i32 y = y0; y < y1; ++y) {
        for (i32 x = x0; x < x1; ++x) {
            BlendPixel(out_rgba + ((static_cast<usize>(y) * width + static_cast<usize>(x)) * kRgbaChannels), q.rgba.x,
                       q.rgba.y, q.rgba.z, q.rgba.w, q.blend);
        }
    }
}

void RasterizeTriangle(u8* out_rgba, u32 width, u32 height, const sim::RenderTriangle& tri) noexcept {
    const f32 fw = static_cast<f32>(width);
    const f32 fh = static_cast<f32>(height);
    const f32 ax = tri.a.x * fw;
    const f32 ay = tri.a.y * fh;
    const f32 bx = tri.b.x * fw;
    const f32 by = tri.b.y * fh;
    const f32 cx = tri.c.x * fw;
    const f32 cy = tri.c.y * fh;
    const f32 area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    if (std::abs(area) < kMinTriangleArea) return;
    const f32 sign = area > 0.0f ? 1.0f : -1.0f;
    const i32 min_x = std::clamp<i32>(static_cast<i32>(std::floor(std::min({ax, bx, cx}))), 0, static_cast<i32>(width));
    const i32 max_x = std::clamp<i32>(static_cast<i32>(std::ceil(std::max({ax, bx, cx}))), 0, static_cast<i32>(width));
    const i32 min_y =
        std::clamp<i32>(static_cast<i32>(std::floor(std::min({ay, by, cy}))), 0, static_cast<i32>(height));
    const i32 max_y = std::clamp<i32>(static_cast<i32>(std::ceil(std::max({ay, by, cy}))), 0, static_cast<i32>(height));
    for (i32 y = min_y; y < max_y; ++y) {
        const f32 py = static_cast<f32>(y) + 0.5f;
        for (i32 x = min_x; x < max_x; ++x) {
            const f32 px = static_cast<f32>(x) + 0.5f;
            const f32 e0 = ((bx - ax) * (py - ay) - (by - ay) * (px - ax)) * sign;
            const f32 e1 = ((cx - bx) * (py - by) - (cy - by) * (px - bx)) * sign;
            const f32 e2 = ((ax - cx) * (py - cy) - (ay - cy) * (px - cx)) * sign;
            if (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f) {
                BlendPixel(out_rgba + ((static_cast<usize>(y) * width + static_cast<usize>(x)) * kRgbaChannels),
                           tri.rgba.x, tri.rgba.y, tri.rgba.z, tri.rgba.w, tri.blend);
            }
        }
    }
}

void RasterizeFrameSoftware(const sim::RenderFrameOutput& frame, u64 tick, u8* out_rgba, u32 width, u32 height) {
    const bool has_2d = !frame.images.empty() || !frame.quads.empty() || !frame.triangles.empty();
    const bool has_clear = (frame.clear_color.x > 0.0f || frame.clear_color.y > 0.0f || frame.clear_color.z > 0.0f);
    if (!has_2d && !has_clear) {
        FillStudioBackdrop(out_rgba, width, height, tick, frame.camera);
    } else {
        const u8 cr = FloatToU8(frame.clear_color.x);
        const u8 cg = FloatToU8(frame.clear_color.y);
        const u8 cb = FloatToU8(frame.clear_color.z);
        const usize pixels = static_cast<usize>(width) * static_cast<usize>(height);
        for (usize i = 0u; i < pixels; ++i) {
            out_rgba[i * kRgbaChannels] = cr;
            out_rgba[i * kRgbaChannels + 1u] = cg;
            out_rgba[i * kRgbaChannels + 2u] = cb;
            out_rgba[i * kRgbaChannels + kChannelA] = kOpaqueAlpha;
        }
    }

    for (const sim::RenderImage& img : frame.images) {
        RasterizeImage(out_rgba, width, height, img);
    }

    if (!frame.quads.empty()) {
        std::vector<usize> order(frame.quads.size());
        std::ranges::iota(order, usize{0u});
        std::ranges::stable_sort(order, [&](usize a, usize b) { return frame.quads[a].layer < frame.quads[b].layer; });
        for (const usize idx : order) {
            RasterizeQuad(out_rgba, width, height, frame.quads[idx]);
        }
    }

    if (!frame.triangles.empty()) {
        std::vector<usize> order(frame.triangles.size());
        std::ranges::iota(order, usize{0u});
        std::ranges::stable_sort(order,
                                 [&](usize a, usize b) { return frame.triangles[a].layer < frame.triangles[b].layer; });
        for (const usize idx : order) {
            RasterizeTriangle(out_rgba, width, height, frame.triangles[idx]);
        }
    }

    if (!has_2d && !frame.world_sprites.empty()) {
        for (const sim::SceneSprite& spr : frame.world_sprites) {
            sim::RenderQuad2D marker{};
            marker.x = spr.world_space ? std::clamp(spr.position.x, 0.0f, kSpriteMaxPos) : spr.position.x;
            marker.y = spr.world_space ? std::clamp(spr.position.y, 0.0f, kSpriteMaxPos) : spr.position.y;
            marker.w = std::clamp(spr.size.x, kSpriteMinSize, kSpriteMaxSize);
            marker.h = std::clamp(spr.size.y, kSpriteMinSize, kSpriteMaxSize);
            marker.rgba = spr.color;
            marker.blend = spr.blend;
            RasterizeQuad(out_rgba, width, height, marker);
        }
    }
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
        if (session.pie.IsActive()) {
            (void)session.pie.ApplyPreSimPatches();
            (void)session.pie.StepFrame(session.fixed_dt, session.fixed_dt);
        }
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
    sim::studio::ScopedResimulation guard{session.pie};
    if (!session.rewind.RewindTo(target_tick, *session.host)) {
        return SetError(&session, ENGINE_EDITOR_NOT_FOUND, "no rewind snapshot at or before target tick");
    }
    return FinishRewindRestore(session, out_restored_tick);
}

engine_editor_status_t StepSessionBack(engine_editor_session_t& session, u64* out_restored_tick) {
    sim::studio::ScopedResimulation guard{session.pie};
    if (!session.rewind.StepBack(*session.host)) {
        return SetError(&session, ENGINE_EDITOR_NOT_FOUND, "insufficient rewind history to step back");
    }
    return FinishRewindRestore(session, out_restored_tick);
}

engine_editor_status_t RenderSessionRgba(engine_editor_session_t& session, u8* out_rgba, usize rgba_cap,
                                         u32* inout_width, u32* inout_height) {
    if (inout_width == nullptr || inout_height == nullptr) {
        return SetError(&session, ENGINE_EDITOR_INVALID_ARGUMENT, "null width/height output pointer");
    }
    auto& bridge = session.host->Runtime().Bridge();
    const u32 default_w = bridge.width > 0u ? bridge.width : kFallbackRenderWidth;
    const u32 default_h = bridge.height > 0u ? bridge.height : kFallbackRenderHeight;
    const u32 width = (*inout_width > 0u && *inout_height > 0u) ? *inout_width : default_w;
    const u32 height = (*inout_width > 0u && *inout_height > 0u) ? *inout_height : default_h;
    if (width == 0u || height == 0u || width > kMaxRenderDim || height > kMaxRenderDim) {
        return SetError(&session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid RGBA viewport dimensions");
    }
    *inout_width = width;
    *inout_height = height;

    const usize required = static_cast<usize>(width) * static_cast<usize>(height) * 4u;
    if (out_rgba == nullptr || rgba_cap < required) {
        return SetError(&session, ENGINE_EDITOR_BUFFER_TOO_SMALL, "RGBA framebuffer too small");
    }

    if (session.host->IsLoaded()) {
        const u32 prev_w = bridge.width;
        const u32 prev_h = bridge.height;
        bridge.width = width;
        bridge.height = height;
        session.host->RenderExtract(1.0);
        ApplyCameraOverride(session);
        RasterizeFrameSoftware(bridge.frame, session.current_tick, out_rgba, width, height);
        bridge.width = prev_w;
        bridge.height = prev_h;
    } else {
        RasterizeFrameSoftware(bridge.frame, session.current_tick, out_rgba, width, height);
    }

    ClearError(&session);
    return ENGINE_EDITOR_OK;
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
