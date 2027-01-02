#include <engine/core/audio_ramp.hpp>
#include <engine/core/audio_resampler.hpp>
#include <engine/core/constants.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/chunked_source.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/iso/mount.hpp>
#include <engine/platform/zip/file_mount.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/dev_command_registry.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>

#include "builtin_scene.hpp"
#include "platform.hpp"
#include "save_share.hpp"
#include "scene_materials.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <vector>

#if defined(__EMSCRIPTEN__)
  #include <emscripten/emscripten.h>
  #define WEB_HOST_KEEPALIVE EMSCRIPTEN_KEEPALIVE
#else
  #define WEB_HOST_KEEPALIVE
#endif

#if defined(ENGINE_WEB_HAS_STATIC_GAME_MODULE)
extern "C" const contract::GameModuleContract* engine_game_module_get_api(void);
#endif

namespace {

using core::byte;
using core::f32;
using core::f64;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec2;
using core::Vec3;
using core::Vec4;

constexpr u32 kWebSessionSchemaVersion = 1u;
constexpr usize kWebRewindCapacity = 600u;
constexpr Vec4 kDefaultClearColor{0.06f, 0.09f, 0.13f, 1.0f};

using web::WebCameraBasis;
using web::WebDrawBatch;
using web::WebGpuFrame;
using web::WebLitVertex;
using web::WebTextures;
using web::WebVertex;

using web::PhaseName;
using web::SessionPhase;
using web::WebSceneSession;
using web::WebSessionSnapshot;

void AppendQuadNdc(std::vector<WebVertex>& out, f32 x, f32 y, f32 w, f32 h, f32 z, Vec4 color) {
    const f32 x0 = x * 2.0f - 1.0f;
    const f32 x1 = (x + w) * 2.0f - 1.0f;
    const f32 y0 = 1.0f - y * 2.0f;
    const f32 y1 = 1.0f - (y + h) * 2.0f;
    out.push_back(WebVertex{{x0, y0, z}, color});
    out.push_back(WebVertex{{x1, y0, z}, color, {1.0f, 0.0f, 0.0f}});
    out.push_back(WebVertex{{x1, y1, z}, color, {1.0f, 1.0f, 0.0f}});
    out.push_back(WebVertex{{x0, y0, z}, color});
    out.push_back(WebVertex{{x1, y1, z}, color, {1.0f, 1.0f, 0.0f}});
    out.push_back(WebVertex{{x0, y1, z}, color, {0.0f, 1.0f, 0.0f}});
}

constexpr usize kWebBlendModeCount = 4u;

struct WebFrameProjectionStats {
    u32 draw_calls = 0u;
    u32 mesh_count = 0u;
    u32 sprite_count = 0u;
    u32 quad_count = 0u;
    u32 ui_count = 0u;
    u32 vertex_count = 0u;
};

struct WebAudioStream {
    static constexpr u32 kDefaultSampleRateHz = 48000u;
    static constexpr u32 kMinSampleRateHz = 8000u;
    static constexpr u32 kMaxSampleRateHz = 192000u;
    static constexpr u32 kChannels = 2u;
    static constexpr usize kRingCapacityFrames = 32768u;
    static constexpr usize kRingMask = kRingCapacityFrames - 1u;
    static constexpr usize kDrainScratchFrames = 4096u;

    std::vector<f32> ring;
    std::vector<f32> drain_scratch;
    core::audio::CosineRampEnvelope ramp{};
    core::audio::AdaptiveRingResampler resampler{};
    u32 output_sample_rate = kDefaultSampleRateHz;
    usize read_pos = 0u;
    usize write_pos = 0u;
    usize buffered_frames = 0u;
    f64 phase_l = 0.0;
    f64 phase_r = 0.0;
    f64 chime_phase = 0.0;
    f32 chime_env = 0.0f;
    f32 last_master_gain = 1.0f;
    bool last_mono = false;
    bool real_pcm_active = false;
    bool paused = false;
    bool muted = false;

    void Reset();
    void SetOutputSampleRate(u32 hz) noexcept;
    [[nodiscard]] u32 OutputSampleRate() const noexcept { return output_sample_rate; }
    void SetPaused(bool next_paused) noexcept { paused = next_paused; }
    void SetMuted(bool next_muted) noexcept { muted = next_muted; }
    void StepTick(sim::RenderFrameOutput& frame, SessionPhase phase, u32 pressed_mask, bool demo);
    [[nodiscard]] u32 AvailableFrames() const noexcept {
        return real_pcm_active ? resampler.AvailableOutputFrames() : static_cast<u32>(buffered_frames);
    }
    [[nodiscard]] u32 Drain(float* out_interleaved, u32 max_frames) noexcept;
};

void WebAudioStream::Reset() {
    ring.assign(kRingCapacityFrames * kChannels, 0.0f);
    drain_scratch.assign(kDrainScratchFrames * kChannels, 0.0f);
    ramp.Configure(output_sample_rate);
    ramp.TriggerFadeIn(1.0f);
    resampler.Configure(output_sample_rate, output_sample_rate, 0.0f);
    read_pos = 0u;
    write_pos = 0u;
    buffered_frames = 0u;
    phase_l = 0.0;
    phase_r = 0.0;
    chime_phase = 0.0;
    chime_env = 0.0f;
    last_master_gain = 1.0f;
    last_mono = false;
    real_pcm_active = false;
}

void WebAudioStream::SetOutputSampleRate(u32 hz) noexcept {
    const u32 clamped = std::clamp(hz, kMinSampleRateHz, kMaxSampleRateHz);
    if (clamped == output_sample_rate) return;
    output_sample_rate = clamped;
    ramp.Configure(output_sample_rate);
    resampler.SetOutputSampleRate(output_sample_rate);
}

void RenderWebDemoAudioTick(WebAudioStream& s, const sim::RenderFrameOutput& frame, SessionPhase phase,
                            u32 pressed_mask) {
    s.ramp.SetTarget((s.paused || s.muted) ? 0.0f : s.last_master_gain);
    const bool chime_on = !frame.audio_commands.empty() ||
                          ((pressed_mask & (sim::HostInputConfirm | sim::HostInputCancel | sim::HostInputMenu)) != 0u);
    if (chime_on) s.chime_env = 0.14f;

    const u32 frames = std::max<u32>(1u, static_cast<u32>(std::llround(static_cast<f64>(s.output_sample_rate) / 60.0)));
    const f64 base_hz = (phase == SessionPhase::Battle) ? 164.81 : ((phase == SessionPhase::Menu) ? 196.0 : 130.81);
    const f64 inv_sr = (2.0 * std::numbers::pi) / static_cast<f64>(s.output_sample_rate);
    const f64 step_l = base_hz * inv_sr;
    const f64 step_r = (base_hz * 1.498307) * inv_sr;
    const f64 step_chime = 523.25 * inv_sr;
    constexpr f32 kAmbientGain = 0.035f;
    constexpr f32 kChimeDecay = 0.9992f;

    for (u32 i = 0u; i < frames; ++i) {
        const f32 chime = static_cast<f32>(std::sin(s.chime_phase)) * s.chime_env;
        f32 l = static_cast<f32>(std::sin(s.phase_l)) * kAmbientGain + chime;
        f32 r = static_cast<f32>(std::sin(s.phase_r)) * kAmbientGain + chime * 0.9f;
        if (frame.audio_mix.mono) l = r = 0.5f * (l + r);
        s.ramp.ProcessStereoFrame(l, r);

        s.phase_l = std::fmod(s.phase_l + step_l, 2.0 * std::numbers::pi);
        s.phase_r = std::fmod(s.phase_r + step_r, 2.0 * std::numbers::pi);
        s.chime_phase = std::fmod(s.chime_phase + step_chime, 2.0 * std::numbers::pi);
        s.chime_env = (s.chime_env * kChimeDecay < 1e-5f) ? 0.0f : (s.chime_env * kChimeDecay);

        if (s.buffered_frames >= WebAudioStream::kRingCapacityFrames) {
            s.read_pos = (s.read_pos + 1u) & WebAudioStream::kRingMask;
            --s.buffered_frames;
        }
        s.ring[s.write_pos * WebAudioStream::kChannels] = l;
        s.ring[s.write_pos * WebAudioStream::kChannels + 1u] = r;
        s.write_pos = (s.write_pos + 1u) & WebAudioStream::kRingMask;
        ++s.buffered_frames;
    }
}

void WebAudioStream::StepTick(sim::RenderFrameOutput& frame, SessionPhase phase, u32 pressed_mask, bool demo) {
    if (ring.empty()) Reset();
    const f32 mix_master = std::clamp(frame.audio_mix.master, 0.0f, 1.0f);
    last_master_gain = mix_master > 0.0f ? mix_master : 1.0f;
    last_mono = frame.audio_mix.mono;

    if (frame.pcm_sample_rate > 0u) {
        real_pcm_active = true;
        resampler.SetSourceSampleRate(frame.pcm_sample_rate);
        resampler.SetOutputSampleRate(output_sample_rate);
        const u32 pcm_frames = static_cast<u32>(frame.pcm_buffer.size() / kChannels);
        if (pcm_frames > 0u) (void)resampler.PushS16(frame.pcm_buffer.data(), pcm_frames);
        frame.pcm_buffer.clear();
        return;
    }
    if (demo && !real_pcm_active) RenderWebDemoAudioTick(*this, frame, phase, pressed_mask);
}

u32 WebAudioStream::Drain(float* out_interleaved, u32 max_frames) noexcept {
    if (ring.empty() || max_frames == 0u) return 0u;
    float* dst = out_interleaved;
    u32 limit = max_frames;
    if (dst == nullptr) {
        if (drain_scratch.empty()) return 0u;
        dst = drain_scratch.data();
        limit = std::min<u32>(limit, static_cast<u32>(drain_scratch.size() / kChannels));
    }
    if (real_pcm_active) {
        const u32 to_pull = std::min(limit, resampler.AvailableOutputFrames());
        if (to_pull == 0u) return 0u;
        resampler.Pull(dst, to_pull, paused, muted, last_master_gain);
        if (last_mono) {
            for (u32 i = 0u; i < to_pull; ++i) {
                const f32 mid =
                    0.5f * (dst[static_cast<usize>(i) * kChannels] + dst[static_cast<usize>(i) * kChannels + 1u]);
                dst[static_cast<usize>(i) * kChannels] = mid;
                dst[static_cast<usize>(i) * kChannels + 1u] = mid;
            }
        }
        return to_pull;
    }
    if (buffered_frames == 0u) return 0u;
    const u32 to_copy = static_cast<u32>(std::min<usize>(limit, buffered_frames));
    for (u32 i = 0u; i < to_copy; ++i) {
        dst[static_cast<usize>(i) * kChannels] = ring[read_pos * kChannels];
        dst[static_cast<usize>(i) * kChannels + 1u] = ring[read_pos * kChannels + 1u];
        read_pos = (read_pos + 1u) & kRingMask;
    }
    buffered_frames -= to_copy;
    return to_copy;
}

struct StreamLimits {
    usize chunk_size = io::ChunkedRangeSource::kDefaultChunkSize;
    usize max_cached_chunks = io::ChunkedRangeSource::kDefaultMaxCachedChunks;
    usize max_readahead_chunks = io::ChunkedRangeSource::kDefaultMaxReadaheadChunks;
};

struct WebRuntime {
    std::unique_ptr<rhi::Device> device;
    std::array<rhi::PipelineHandle, kWebBlendModeCount * 2u> blend_psos{};
    rhi::BufferHandle vertex_buffer{};
    WebTextures textures;
    usize vertex_buffer_capacity = 0u;
    io::Vfs vfs;
    core::RNGHub rng{};
    sim::SimRuntime runtime;
    std::unique_ptr<sim::GameHost> host;
    sim::DevCommandRegistry dev_registry{};
    sim::RewindBuffer rewind{sim::RewindConfig{.capacity = kWebRewindCapacity}};
    WebSceneSession builtin_session{};
    WebAudioStream audio_stream{};
    std::vector<WebVertex> frame_vertices;
    std::vector<WebDrawBatch> frame_batches;
    std::vector<std::array<f32, 7u>> color_vertices;
    std::vector<std::array<u32, 3u>> color_batches;
    WebGpuFrame gpu_frame{};
    web::WebLightFrame lighting{};
    rhi::ScissorRect scene_clip{};
    std::array<f32, 4u> frame_clear_color{0.06f, 0.09f, 0.13f, 1.0f};
    WebFrameProjectionStats frame_stats{};
    u32 ui_meshes = 0u;

    u32 width = core::kDefaultViewportWidth;
    u32 height = core::kDefaultViewportHeight;
    u32 input_mask = 0u;
    u64 ticks = 0u;
    u32 packs_mounted = 0u;
    u64 bytes_streamed = 0u;
    StreamLimits stream_limits{};

    std::string backend_name{"webgl2"};
    bool webgpu_supported = false;
    bool webgpu_active = false;
    bool wgsl_ready = false;
    bool game_module_loaded = false;
    bool fallback = true;
    bool disc_mounted = false;

    std::string staged_scene;
    std::string active_slice;
    std::string active_state_id;
    web::WebDisplay display{};
    core::StrView active_preset{"hd2d"};
    core::StrView active_aspect{"auto"};
    std::string state_digest;
    u64 digest_tick = 0u;
    bool playing_slice = false;
    bool state_loaded = false;
    bool snapshot_ok = false;
    bool idbfs_mounted = false;
    std::string last_error;
    std::string status_json;
    std::string embed_reply_json;
    std::string dev_reply_json;
    std::string qr_reply_json;
    core::SaveShareQrAssembler qr_assembler{};
};

core::memory::HeapBox<WebRuntime> g_runtime;

[[nodiscard]] bool ModuleActive(const WebRuntime& rt) noexcept {
    return rt.game_module_loaded && rt.host && rt.host->IsLoaded();
}

// A loaded module can be idle while the built-in scene owns the displayed session.
[[nodiscard]] bool ModuleOwnsSession(const WebRuntime& rt) noexcept {
    return ModuleActive(rt) && (rt.disc_mounted || !rt.fallback);
}

void SyncDisplayPolicy(WebRuntime& rt, bool apply) {
    auto& display = rt.display;
    if (ModuleActive(rt)) {
        core::Str reply;
        if (apply) {
            const auto command = display.vanilla ? "vanilla on --json" : "vanilla off --json";
            const bool sent = rt.host->ExecDevCommand(command, reply);
            const auto result = sim::ParseDevEnvelope(reply);
            display.policy_applied = sent && result && result->ok;
        }
        if (rt.host->QueryDomainJson("world", reply)) {
            const auto state = core::json::ParseText(reply);
            const auto* vanilla = state ? state->find("vanilla") : nullptr;
            if (vanilla) display.vanilla = vanilla->AsBool().value_or(display.vanilla);
        }
    }
    display.SetLogicalViewport(rt.runtime.Bridge(), {rt.width, rt.height});
}

void ReloadStaticGameModule(WebRuntime& rt) {
#ifdef ENGINE_WEB_HAS_STATIC_GAME_MODULE
    if (!rt.host) return;
    rt.game_module_loaded = rt.host->LoadStatic(&engine_game_module_get_api);
    if (!rt.game_module_loaded) {
        rt.last_error = "static game module failed to initialize; running built-in web scene";
    }
#endif
    SyncDisplayPolicy(rt, true);
}

bool is_archive_extension(const std::filesystem::path& path) {
    const std::string ext = path.extension().string();
    return ext == ".zip" || ext == ".ZIP" || ext == ".pk4" || ext == ".PK4";
}

bool WebVfsStat(void* ctx, core::cstr path, u64* out_size, bool* out_dir, bool* out_exists) {
    if (ctx == nullptr) return false;
    return sim::VfsStatSnapshot(*static_cast<const io::Vfs*>(ctx), path, out_size, out_dir, out_exists);
}

bool WebVfsRead(void* ctx, core::cstr path, u8* out, usize capacity, usize* out_size) {
    if (ctx == nullptr) return false;
    return sim::VfsReadSnapshot(*static_cast<const io::Vfs*>(ctx), path, out, capacity, out_size);
}

bool WebVfsReadRange(void* ctx, core::cstr path, u64 offset, u8* out, usize capacity, usize* out_size) {
    if (ctx == nullptr) return false;
    return sim::VfsReadRangeSnapshot(*static_cast<const io::Vfs*>(ctx), path, offset, out, capacity, out_size);
}

constexpr std::array<usize, 6u> kQuadCornerOrder{0u, 1u, 2u, 0u, 2u, 3u};

struct WebLighting {
    Vec3 sun_dir{0.42f, 0.82f, 0.39f};
    Vec3 ambient{0.36f, 0.38f, 0.42f};
    Vec4 sun_color{1.0f};
};

[[nodiscard]] WebLighting ResolveLighting(const sim::SceneEnvironment& env) noexcept {
    return WebLighting{
        .sun_dir = core::math::SafeNormalize(env.sun_direction, Vec3{0.42f, 0.82f, 0.39f}),
        .ambient = Vec3{env.ambient_color.x, env.ambient_color.y, env.ambient_color.z},
        .sun_color = env.sun_color,
    };
}

[[nodiscard]] u32 ResolveWebBlendMode(sim::BlendMode blend, bool semi_transparent, u8 abr_mode) noexcept {
    if (blend == sim::BlendMode::Additive || (semi_transparent && abr_mode == 1u)) return 1u;
    if (blend == sim::BlendMode::Subtractive || (semi_transparent && abr_mode == 2u)) return 2u;
    if (blend == sim::BlendMode::QuarterAdditive || (semi_transparent && abr_mode == 3u)) return 3u;
    return 0u;
}

[[nodiscard]] Vec4 ApplyAbrColor(Vec4 color, u32 blend_mode) noexcept {
    if (blend_mode == 3u) return Vec4{color.x, color.y, color.z, std::min(color.w, 1.0f) * 0.25f};
    return color;
}

[[nodiscard]] Vec4 ShadeVertex(const WebLighting& light, const sim::SceneVertex& v, u32 blend_mode) noexcept {
    // Bypass opaque ambient/sun lighting on ABR emissive/subtractive batches so additive effects
    // preserve full sRGB luminance and overbright brilliance.
    if (blend_mode != 0u) return ApplyAbrColor(v.color, blend_mode);
    const f32 ndl =
        std::max(0.0f, core::math::Dot(core::math::SafeNormalize(v.normal, Vec3{0.0f, 1.0f, 0.0f}), light.sun_dir)) *
        0.72f;
    const auto channel = [ndl](f32 albedo, f32 ambient, f32 sun) noexcept {
        return std::min(1.0f, albedo * std::min(1.35f, ambient + sun * ndl));
    };
    return Vec4{channel(v.color.x, light.ambient.x, light.sun_color.x),
                channel(v.color.y, light.ambient.y, light.sun_color.y),
                channel(v.color.z, light.ambient.z, light.sun_color.z), v.color.w};
}

struct WebMeshProjector {
    WebCameraBasis cam{};
    std::optional<WebLighting> light{};
    std::optional<f32> water_time{};
    web::WebLightFrame* lighting = nullptr;
    std::vector<WebVertex>* out = nullptr;
    std::vector<WebDrawBatch>* batches = nullptr;
    u32 ui_meshes = 0u;

    void Sprites(core::Span<const sim::SceneSprite> sprites, bool camera_active) const;
    void Meshes(const sim::HostBridge& bridge);

    void Triangle(const std::array<const sim::SceneVertex*, 3u>& triangle, const sim::SceneMesh& mesh, u32 blend_mode,
                  bool water) const {
        std::array<Vec3, 3u> ndc{};
        for (usize i = 0u; i < triangle.size(); ++i) {
            if (!cam.Project(triangle[i]->position, ndc[i])) return;
        }
        const u32 first = static_cast<u32>(out->size());
        const f32 row = static_cast<f32>(mesh.palette_row);
        // The module marks opaque world receivers with depth_write. Preserve all painted and ABR passes.
        if (lighting && mesh.depth_write && !mesh.semi_transparent && blend_mode == 0u && !mesh.flash) {
            lighting->Record(cam, first, triangle);
        }
        for (usize i = 0u; i < triangle.size(); ++i) {
            const auto& v = *triangle[i];
            auto color = light ? ShadeVertex(*light, v, blend_mode) : ApplyAbrColor(v.color, blend_mode);
            if (water) {
                // Only the two long swells fit the vertex sampling rate. Keep the native ABR alpha.
                const f32 t = *water_time;
                const f32 a0 = v.position.x * 1.34f + v.position.z * 0.57f + t * 1.12f;
                const f32 a1 = v.position.z * 2.12f - v.position.x * 0.74f - t * 1.48f;
                const f32 gain = 1.0f + 0.050f * std::sin(a0) + 0.035f * std::sin(a1);
                color = Vec4{color.x * gain, color.y * gain, color.z * gain, color.w};
            }
            out->push_back(WebVertex{ndc[i], color, Vec3{v.uv, row}});
        }
        WebDrawBatch{first, 3u, blend_mode, 0u, mesh.texture_id, mesh.palette_id}.Append(*batches);
    }

    void Mesh(const sim::SceneMesh& mesh, bool water) const {
        const u32 blend_mode = ResolveWebBlendMode(mesh.blend, mesh.semi_transparent, mesh.abr_mode);
        sim::ForEachMeshTriangle(mesh, [&](const auto& a, const auto& b, const auto& c) {
            Triangle({&a, &b, &c}, mesh, blend_mode, water);
        });
    }
};

void WebMeshProjector::Meshes(const sim::HostBridge& bridge) {
    const auto& frame = bridge.frame;
    const bool paired = frame.draw_meta.size() == frame.world_meshes.size();
    for (usize i = 0u; i < frame.world_meshes.size(); ++i) {
        const auto& mesh = frame.world_meshes[i];
        const usize first = out->size();
        // The dynamic mesh metadata precedes billboard entries in mixed frames.
        constexpr u64 kDynamicMeshTag = 1ull << 61u;
        const bool matched = paired || (i < frame.draw_meta.size() && (frame.draw_meta[i].draw_id & kDynamicMeshTag));
        Mesh(mesh, water_time && matched && frame.draw_meta[i].render_class == ENGINE_RENDER_CLASS_WATER);
        if (!matched || out->size() == first) continue;
        const auto& meta = frame.draw_meta[i];
        if (meta.render_class == ENGINE_RENDER_CLASS_UI) ++ui_meshes;
        if (!lighting || !lighting->occlusion.Casts(mesh, meta.flags)) continue;
        lighting->occlusion.Record(web::WebCutout::Resolve(bridge, mesh), std::span{*out}.subspan(first),
                                   std::span{lighting->vertices}.subspan(first));
    }
}

struct ProjectedBillboard {
    f32 depth = 0.0f;
    std::array<Vec3, 4u> corners{}; // top-left, top-right, bottom-right, bottom-left
    usize source = 0u;
};

[[nodiscard]] Vec3 ScreenToNdc(Vec2 p, f32 z) noexcept {
    return {p.x * 2.0f - 1.0f, 1.0f - p.y * 2.0f, std::clamp(z, 0.0f, 1.0f)};
}

[[nodiscard]] std::optional<ProjectedBillboard> ProjectBillboard(const WebCameraBasis* cam,
                                                                 const sim::SceneSprite& sp) noexcept {
    const Vec2 pivot = sp.pivot * sp.size;
    ProjectedBillboard bb{};
    if (!sp.world_space || cam == nullptr) {
        const Vec2 tl = Vec2{sp.position} - pivot;
        const Vec2 br = tl + sp.size;
        bb.corners = {ScreenToNdc(tl, 0.0f), ScreenToNdc({br.x, tl.y}, 0.0f), ScreenToNdc(br, 0.0f),
                      ScreenToNdc({tl.x, br.y}, 0.0f)};
        return bb;
    }
    const auto left = sp.position - cam->right * pivot.x;
    const auto right = left + cam->right * sp.size.x;
    const auto up_top = cam->up * pivot.y;
    const auto up_bottom = up_top - cam->up * sp.size.y;
    const std::array<Vec3, 4u> world{
        left + up_top,
        right + up_top,
        right + up_bottom,
        left + up_bottom,
    };
    for (usize i = 0u; i < world.size(); ++i) {
        if (!cam->Project(world[i], bb.corners[i])) return std::nullopt;
        bb.depth += 0.25f * bb.corners[i].z;
    }
    return bb;
}

// Back-to-front sorted 3D actor billboards.
void WebMeshProjector::Sprites(core::Span<const sim::SceneSprite> sprites, bool camera_active) const {
    std::vector<ProjectedBillboard> billboards;
    billboards.reserve(sprites.size());
    for (usize i = 0; i < sprites.size(); ++i) {
        if (auto bb = ProjectBillboard(camera_active ? &cam : nullptr, sprites[i])) {
            bb->source = i;
            billboards.push_back(*bb);
        }
    }
    std::ranges::stable_sort(billboards, std::ranges::greater{}, &ProjectedBillboard::depth);
    for (const ProjectedBillboard& bb : billboards) {
        const auto& sp = sprites[bb.source];
        const u32 blend = ResolveWebBlendMode(sp.blend, sp.semi_transparent, sp.abr_mode);
        const Vec4 color = ApplyAbrColor(sp.color, blend);
        const f32 row = static_cast<f32>(sp.palette_row);
        const f32 left = sp.mirror ? sp.uv_max.x : sp.uv_min.x;
        const f32 right = sp.mirror ? sp.uv_min.x : sp.uv_max.x;
        const std::array<Vec3, 4u> uv{
            {{left, sp.uv_min.y, row}, {right, sp.uv_min.y, row}, {right, sp.uv_max.y, row}, {left, sp.uv_max.y, row}}};
        const u32 first = static_cast<u32>(out->size());
        for (const usize corner : kQuadCornerOrder) {
            out->push_back(WebVertex{bb.corners[corner], color, uv[corner]});
        }
        WebDrawBatch{first, static_cast<u32>(kQuadCornerOrder.size()), blend, 0u, sp.texture_id, sp.palette_id}.Append(
            *batches);
    }
}

void AppendScreenTriangles(const sim::RenderFrameOutput& frame, std::vector<WebVertex>& out,
                           std::vector<WebDrawBatch>& batches) {
    for (const sim::RenderTriangle& tri : frame.triangles) {
        if (tri.texture > frame.images.size()) continue;
        Vec2 scale{1.0f};
        if (tri.texture != 0u) {
            const auto& image = frame.images[tri.texture - 1u];
            scale = Vec2{1.0f} / Vec2{std::max(1u, image.width), std::max(1u, image.height)};
        }
        const u32 blend_mode = ResolveWebBlendMode(tri.blend, false, 0u);
        const u32 first = static_cast<u32>(out.size());
        out.push_back(
            WebVertex{ScreenToNdc(tri.a, tri.z_a), ApplyAbrColor(tri.rgba, blend_mode), Vec3{tri.uv_a * scale, 0.0f}});
        out.push_back(WebVertex{ScreenToNdc(tri.b, tri.z_b),
                                ApplyAbrColor(tri.has_vertex_colors ? tri.rgba_b : tri.rgba, blend_mode),
                                Vec3{tri.uv_b * scale, 0.0f}});
        out.push_back(WebVertex{ScreenToNdc(tri.c, tri.z_c),
                                ApplyAbrColor(tri.has_vertex_colors ? tri.rgba_c : tri.rgba, blend_mode),
                                Vec3{tri.uv_c * scale, 0.0f}});
        WebDrawBatch{first, 3u, blend_mode, tri.texture}.Append(batches);
    }
}

void AppendScreenOverlays(const sim::RenderFrameOutput& frame, std::vector<WebVertex>& out,
                          std::vector<WebDrawBatch>& batches) {
    AppendScreenTriangles(frame, out, batches);
    for (const sim::RenderQuad2D& q : frame.quads) {
        if (q.w <= 0.0f || q.h <= 0.0f) continue;
        const u32 blend_mode = ResolveWebBlendMode(q.blend, false, 0u);
        const u32 first = static_cast<u32>(out.size());
        AppendQuadNdc(out, q.x, q.y, q.w, q.h, std::clamp(q.depth, 0.0f, 1.0f), ApplyAbrColor(q.rgba, blend_mode));
        WebDrawBatch{first, 6u, blend_mode}.Append(batches);
    }
    for (usize i = 0; i < frame.images.size(); ++i) {
        const auto& image = frame.images[i];
        if (image.w == 0.0f || image.h == 0.0f) continue;
        const u32 first = static_cast<u32>(out.size());
        AppendQuadNdc(out, image.x, image.y, image.w, image.h, 0.0f, Vec4{1.0f});
        WebDrawBatch{first, 6u, 0u, static_cast<u32>(i + 1u)}.Append(batches);
    }
    for (const sim::RenderLabel& lbl : frame.labels) {
        if (lbl.text.empty()) continue;
        const f32 w = std::min(0.45f, 0.014f * static_cast<f32>(lbl.text.size()));
        const f32 h = std::max(0.018f, lbl.height);
        const u32 first = static_cast<u32>(out.size());
        AppendQuadNdc(out, lbl.x, lbl.y, w, h, 0.0f, Vec4{lbl.rgba.x, lbl.rgba.y, lbl.rgba.z, lbl.rgba.w * 0.25f});
        WebDrawBatch{first, 6u, 0u}.Append(batches);
    }
}

[[nodiscard]] WebFrameProjectionStats CountFrameContents(const sim::RenderFrameOutput& frame) noexcept {
    return WebFrameProjectionStats{
        .mesh_count = static_cast<u32>(frame.world_meshes.size()),
        .sprite_count = static_cast<u32>(frame.world_sprites.size()),
        .quad_count = static_cast<u32>(frame.quads.size()),
        .ui_count = static_cast<u32>(frame.labels.size() + frame.ui_commands.text_draws.size() +
                                     frame.ui_commands.show_screens.size()),
    };
}

[[nodiscard]] Vec4 ResolveClearColor(const sim::RenderFrameOutput& frame) noexcept {
    if (frame.environment.clear_color.w > 0.0f) return frame.environment.clear_color;
    if (frame.clear_color.w > 0.0f) return frame.clear_color;
    return kDefaultClearColor;
}

[[nodiscard]] rhi::ScissorRect PrepareViewport(WebRuntime& rt, const sim::RenderFrameOutput& frame, core::UVec2 size) {
    Vec4 clear = ResolveClearColor(frame);
    rt.scene_clip = {};
    const auto aspect = frame.camera.active && !frame.camera.allow_widescreen ? web::WebDisplay::kClassic
                                                                              : rt.display.EffectiveAspect(size);
    const auto area = aspect.Fit(size);
    rt.active_preset = rt.display.Preset();
    rt.active_aspect = aspect.name;
    if (area.width != rt.width || area.height != rt.height) {
        rt.scene_clip = area;
        // Only the bars are black. Preserve the scene background inside the scissor.
        if (clear.x != 0.0f || clear.y != 0.0f || clear.z != 0.0f) {
            AppendQuadNdc(rt.frame_vertices, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, clear);
            WebDrawBatch{0u, 6u}.Append(rt.frame_batches);
        }
        clear = {0.0f, 0.0f, 0.0f, 1.0f};
    }
    rt.frame_clear_color = {clear.x, clear.y, clear.z, clear.w};
    return area;
}

void ConfigureSceneEffects(WebMeshProjector& projector, const WebRuntime& rt,
                           const sim::SceneEnvironment& environment) {
    if (rt.display.vanilla) return;
    if (rt.display.water_effects) {
        const f64 hz = ModuleActive(rt) ? rt.host->NativeTickHz() : 0.0;
        projector.water_time = static_cast<f32>(static_cast<f64>(rt.ticks) * (hz > 0.0 ? 1.0 / hz : core::kFixedSimDt));
    }
    if (rt.display.scene_lighting) projector.light = ResolveLighting(environment);
}

void ProjectRenderFrame(WebRuntime& rt) {
    const sim::RenderFrameOutput& frame = rt.runtime.Bridge().frame;
    rt.frame_vertices.clear();
    rt.frame_batches.clear();
    rt.frame_stats = CountFrameContents(frame);
    const core::UVec2 size{rt.width, rt.height};
    const auto area = PrepareViewport(rt, frame, size);
    WebMeshProjector projector{.out = &rt.frame_vertices, .batches = &rt.frame_batches};
    if (frame.camera.active) projector.cam = WebCameraBasis::FromScene(frame.camera, area.width, area.height);
    rt.lighting.Begin(projector.cam, frame, size, area, rt.display);
    if (frame.camera.active) {
        ConfigureSceneEffects(projector, rt, frame.environment);
        if (rt.lighting.count != 0u) projector.lighting = &rt.lighting;
        projector.Meshes(rt.runtime.Bridge());
    }
    rt.ui_meshes = projector.ui_meshes;
    projector.Sprites(frame.world_sprites, frame.camera.active);
    AppendScreenOverlays(frame, rt.frame_vertices, rt.frame_batches);
    web::FitWebVertices(rt.frame_vertices, rt.scene_clip, size);
    rt.lighting.Finish(rt.frame_vertices);
    rt.frame_stats.vertex_count = static_cast<u32>(rt.frame_vertices.size());
}

[[nodiscard]] bool EnsureVertexCapacity(WebRuntime& rt, usize required_bytes) {
    rhi::Device& device = *rt.device;
    const bool valid = device.Valid(rt.vertex_buffer);
    if (valid && required_bytes <= rt.vertex_buffer_capacity) return true;
    if (valid) device.DestroyBuffer(rt.vertex_buffer);
    const usize next_cap = std::max<usize>(required_bytes, std::max<usize>(rt.vertex_buffer_capacity * 2u, 4096u));
    rt.vertex_buffer = device.CreateBuffer(rhi::BufferDesc{
        .size = next_cap,
        .stride = sizeof(f32),
        .debug_name = "web_frame_vb",
        .usage = rhi::BufferUsage::Vertex,
    });
    rt.vertex_buffer_capacity = device.Valid(rt.vertex_buffer) ? next_cap : 0u;
    return rt.vertex_buffer_capacity != 0u;
}

[[nodiscard]] core::ByteSpan FrameVertexBytes(const WebRuntime& rt) noexcept {
    if (!rt.lighting.vertices.empty()) return std::as_bytes(std::span{rt.lighting.vertices});
    return std::as_bytes(std::span{rt.frame_vertices});
}

[[nodiscard]] bool UploadFrameVertices(WebRuntime& rt) {
    const auto bytes = FrameVertexBytes(rt);
    if (bytes.empty() || !EnsureVertexCapacity(rt, bytes.size())) return false;
    return rt.device->UploadBuffer(rt.vertex_buffer, bytes);
}

void DrawWebMeshes(WebRuntime& rt, rhi::CommandListHandle cmd) {
    rhi::Device& device = *rt.device;
    const bool lit = !rt.lighting.vertices.empty();
    const usize first_pso = lit ? kWebBlendModeCount : 0u;
    const u32 stride = lit ? sizeof(WebLitVertex) : sizeof(WebVertex);
    if (lit) {
        const auto block = rt.lighting.block.ForWebGl(rt.height);
        (void)device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&block, 1u}));
        rt.textures.BindOcclusion(device, cmd);
    }
    for (const WebDrawBatch& batch : rt.frame_batches) {
        const usize pso_idx = batch.blend_mode < kWebBlendModeCount ? batch.blend_mode : 0u;
        const rhi::PipelineHandle pso = rt.blend_psos[first_pso + pso_idx];
        if (!device.Valid(pso)) continue;
        device.CmdBindPipeline(cmd, pso);
        if (!rt.textures.Bind(device, cmd, batch)) continue;
        device.CmdBindVertexBuffer(cmd, rt.vertex_buffer, 0u, batch.first_vertex * stride);
        device.CmdDraw(cmd, batch.vertex_count, 1u);
    }
}

void SubmitWebGlFrame(WebRuntime& rt) {
    rhi::Device& device = *rt.device;
    const bool has_vertices = UploadFrameVertices(rt);
    const auto cmd = device.BeginCommandList();
    rhi::RenderPassDesc pass{};
    pass.debug_name = "web_frame";
    pass.clear_color = true;
    pass.clear_depth = true;
    pass.clear_value =
        Vec4{rt.frame_clear_color[0], rt.frame_clear_color[1], rt.frame_clear_color[2], rt.frame_clear_color[3]};
    device.CmdBeginPass(cmd, pass);
    device.CmdSetViewport(
        cmd, rhi::Viewport{0.0f, 0.0f, static_cast<float>(rt.width), static_cast<float>(rt.height), 0.0f, 1.0f});
    if (rt.scene_clip.width != 0u) {
        auto clip = rt.scene_clip;
        clip.y = static_cast<core::i32>(rt.height - clip.height) - clip.y;
        (void)device.CmdSetScissor(cmd, clip);
    }
    if (has_vertices) DrawWebMeshes(rt, cmd);
    device.CmdEndPass(cmd);
    rt.frame_stats.draw_calls = device.Submit(cmd).draw_calls;
}

void render_one_frame(WebRuntime& rt) {
    ProjectRenderFrame(rt);
    if (!rt.device || !rt.device->IsReady()) return;

    rt.textures.webgpu = rt.webgpu_active;
    rt.textures.nearest_only = rt.display.vanilla || !rt.display.texture_filter;
    rt.textures.Sync(*rt.device, rt.runtime.Bridge().frame, rt.frame_batches);
    rt.textures.UploadOcclusion(*rt.device, rt.lighting.occlusion);
    rt.color_vertices.clear();
    rt.color_batches.clear();
    if (!rt.webgpu_active) {
        SubmitWebGlFrame(rt);
        return;
    }

    // Legacy viewers retain heap views across getter calls, so reserve before they can read.
    rt.color_vertices.reserve(rt.frame_vertices.size());
    rt.color_batches.reserve(rt.frame_batches.size());
    rt.gpu_frame = {rt.frame_vertices.data(), rt.textures.gpu_draws.data(), rt.textures.gpu_textures.data(),
                    static_cast<u32>(rt.textures.gpu_textures.size())};
    rt.frame_stats.draw_calls = static_cast<u32>(
        std::ranges::count_if(rt.textures.gpu_draws, [](const auto& draw) { return draw.count != 0u; }));
}

void UpdateDigestAndRewind(WebRuntime& rt, bool preview = false) {
    core::SHA256Hasher hasher{};
    const auto mix_pod = [&](const auto& v) noexcept {
        hasher.Update(core::ByteSpan{reinterpret_cast<const byte*>(&v), sizeof(v)});
    };

    mix_pod(rt.ticks);
    mix_pod(rt.input_mask);
    mix_pod(rt.packs_mounted);

    if (preview) {
        // Native snapshots include relocatable addresses. Compare the actual projected frame across workers.
        mix_pod(rt.width);
        mix_pod(rt.height);
        mix_pod(rt.frame_clear_color);
        if (rt.scene_clip.width) mix_pod(rt.scene_clip);
        if (!rt.lighting.vertices.empty()) mix_pod(rt.lighting.block);
        if (rt.lighting.occlusion.populated) hasher.Update(std::as_bytes(std::span{rt.lighting.occlusion.depth}));
        hasher.Update(FrameVertexBytes(rt));
        hasher.Update(std::as_bytes(std::span{rt.frame_batches}));
        rt.snapshot_ok = false;
    } else if (ModuleOwnsSession(rt)) {
        rt.snapshot_ok = rt.rewind.Push(rt.ticks, *rt.host);
        u32 schema = 0u;
        std::vector<byte> mod_bytes;
        if (rt.host->SaveModuleState(schema, mod_bytes)) {
            mix_pod(schema);
            if (!mod_bytes.empty()) hasher.Update(core::ByteSpan{mod_bytes});
        }
    } else {
        const WebSessionSnapshot snap = rt.builtin_session.CaptureSnapshot(rt.ticks, rt.input_mask);
        const core::ByteSpan snap_bytes{reinterpret_cast<const byte*>(&snap), sizeof(snap)};
        rt.snapshot_ok = rt.rewind.PushBytes(rt.ticks, kWebSessionSchemaVersion, snap_bytes);
        hasher.Update(snap_bytes);
    }

    mix_pod(rt.frame_stats);
    const sim::RenderFrameOutput& frame = rt.runtime.Bridge().frame;
    mix_pod(frame.camera.target);
    mix_pod(frame.camera.angles);
    mix_pod(frame.camera.distance);
    hasher.Update(core::StrView{frame.active_mode});
    rt.state_digest = hasher.FinalizeHex();
    rt.digest_tick = rt.ticks;
}

[[nodiscard]] bool FrameIsIdleFallback(const sim::RenderFrameOutput& frame) noexcept {
    const bool idle_mode = frame.active_mode.empty() || frame.active_mode == "Idle";
    return idle_mode && frame.world_meshes.empty() && frame.world_sprites.empty() && frame.quads.empty();
}

void RefreshFrame(WebRuntime& rt, bool preview = false) {
    sim::RenderFrameOutput& frame = rt.runtime.Bridge().frame;
    if (ModuleActive(rt)) {
        rt.host->RenderExtract(1.0, !rt.display.vanilla && rt.display.geometry_precision);
    }
    rt.fallback = !ModuleActive(rt) || FrameIsIdleFallback(frame);
    if (rt.fallback) {
        rt.builtin_session.EmitFrame(rt.display.Preset(), frame);
    }
    render_one_frame(rt);
    UpdateDigestAndRewind(rt, preview);
}

void StepSimulation(WebRuntime& rt, bool extract = true) {
    sim::HostBridge& bridge = rt.runtime.Bridge();
    bridge.frame.ui_commands.ClearUpdates();
    bridge.input.SetDigitalMask(rt.input_mask);

    ++rt.ticks;
    if (ModuleActive(rt)) {
        const f64 native_hz = rt.host->NativeTickHz();
        const f64 tick_dt = native_hz > 0.0 ? (1.0 / native_hz) : core::kFixedSimDt;
        rt.host->Tick(tick_dt);
        if (extract) {
            rt.host->RenderExtract(1.0, !rt.display.vanilla && rt.display.geometry_precision);
            rt.fallback = FrameIsIdleFallback(bridge.frame);
        }
        if (rt.fallback) {
            rt.builtin_session.Step(rt.ticks, rt.input_mask, rt.display.Preset(), bridge.frame);
        }
    } else {
        rt.runtime.Tick(core::kFixedSimDt);
        rt.fallback = true;
        rt.builtin_session.Step(rt.ticks, rt.input_mask, rt.display.Preset(), bridge.frame);
    }

    rt.audio_stream.StepTick(bridge.frame, rt.builtin_session.phase, bridge.input.pressed_mask,
                             rt.fallback && !rt.disc_mounted);
    bridge.frame.DiscardUnmixedAudio();
}

void step_once(WebRuntime& rt) {
    StepSimulation(rt);
    render_one_frame(rt);
    UpdateDigestAndRewind(rt);
}

// Content mounts and device settings belong to the host. A replay starts with fresh gameplay and input history.
void ResetSession(WebRuntime& rt, bool preview = false) {
    if (ModuleActive(rt)) rt.host->Unload();
    rt.ticks = 0u;
    rt.input_mask = 0u;
    rt.runtime.Bridge().input = {};
    // Pending UI and audio commands survive module reloads and would contaminate the next preview.
    rt.runtime.Bridge().frame = {};
    rt.runtime.Bridge().request_quit = false;
    rt.playing_slice = false;
    rt.state_loaded = false;
    rt.staged_scene.clear();
    rt.active_slice.clear();
    rt.active_state_id.clear();
    rt.last_error.clear();
    rt.rewind.Clear();
    rt.rng.Reseed(0u);
    rt.builtin_session.Reset();
    rt.display.SetLogicalViewport(rt.runtime.Bridge(), {rt.width, rt.height});
    ReloadStaticGameModule(rt);
    rt.audio_stream.Reset();
    RefreshFrame(rt, preview || rt.disc_mounted);
}

void CreateWebPipelines(WebRuntime& rt) {
    static constexpr std::array<rhi::VertexAttributeDesc, 4u> kWebVertexAttrs{{
        rhi::VertexAttributeDesc{.location = 0u,
                                 .buffer_slot = 0u,
                                 .format = rhi::VertexFormat::Float3,
                                 .offset = static_cast<u32>(offsetof(WebVertex, pos))},
        rhi::VertexAttributeDesc{.location = 1u,
                                 .buffer_slot = 0u,
                                 .format = rhi::VertexFormat::Float4,
                                 .offset = static_cast<u32>(offsetof(WebVertex, color))},
        rhi::VertexAttributeDesc{.location = 2u,
                                 .buffer_slot = 0u,
                                 .format = rhi::VertexFormat::Float3,
                                 .offset = static_cast<u32>(offsetof(WebVertex, uv_row))},
        rhi::VertexAttributeDesc{.location = 3u,
                                 .format = rhi::VertexFormat::Float4,
                                 .offset = static_cast<u32>(offsetof(WebLitVertex, normal_depth))},
    }};
    static constexpr std::array<rhi::BlendState, kWebBlendModeCount> kWebBlendStates{{
        rhi::BlendState::Alpha,
        rhi::BlendState::Additive,
        rhi::BlendState::Subtractive,
        rhi::BlendState::QuarterAdditive,
    }};
    for (usize i = 0u; i < kWebBlendModeCount; ++i) {
        rhi::GraphicsPipelineDesc pso_desc{};
        pso_desc.vertex_stride = static_cast<u32>(sizeof(WebVertex));
        pso_desc.vertex_attributes = std::span{kWebVertexAttrs}.first(3u);
        pso_desc.num_fragment_samplers = 2u;
        pso_desc.enable_blend = true;
        pso_desc.blend_state = kWebBlendStates[i];
        pso_desc.debug_name = "web_scene_pso";
        rt.blend_psos[i] = rt.device->CreateGraphicsPipeline(pso_desc);
        pso_desc.vertex_stride = sizeof(WebLitVertex);
        pso_desc.vertex_attributes = kWebVertexAttrs;
        pso_desc.num_fragment_samplers = 3u;
        pso_desc.num_fragment_uniform_buffers = 1u;
        rt.blend_psos[kWebBlendModeCount + i] = rt.device->CreateGraphicsPipeline(pso_desc);
    }
}

void RegisterWebDevCommands(WebRuntime& rt);

} // namespace

extern "C" {

int host_web_init(u32 width, u32 height) {
    web::InstallConsoleLogSink();
    g_runtime.reset();
    auto rt = core::MakeHeapBox<WebRuntime>();
    rt->width = width > 0u ? width : core::kDefaultViewportWidth;
    rt->height = height > 0u ? height : core::kDefaultViewportHeight;
    // A replay worker owns its offscreen render target and never hydrates or writes player saves.
#if defined(__EMSCRIPTEN__)
    // clang-format off
    const bool worker = EM_ASM_INT({
        if (typeof OffscreenCanvas === 'undefined' || !(Module['canvas'] instanceof OffscreenCanvas)) return 0;
        specialHTMLTargets['#canvas'] = Module['canvas'];
        return 1;
    }) != 0;
// clang-format on
#else
    constexpr bool worker = false;
#endif
    if (!worker) rt->idbfs_mounted = web::SyncSaveStorage(web::SaveSync::Load);
    rt->webgpu_supported = web::DetectWebGpuSupport();
    rt->device = std::make_unique<rhi::Device>();

    CreateWebPipelines(*rt);

    sim::HostBridge& bridge = rt->runtime.Bridge();
    if (u64{rt->width} * 9u != u64{rt->height} * 16u) rt->display.aspect = web::WebDisplay::kAuto;
    rt->display.SetLogicalViewport(bridge, {rt->width, rt->height});
    bridge.supports_shadow_casters = false;
    // The browser draws campaign UI meshes. Without a document or glyph renderer,
    // accepting UI service draws would suppress the original game glyphs.
    bridge.collect_ui_commands = false;
    bridge.vfs_provider = sim::HostVFSProvider{
        .context = &rt->vfs,
        .stat_file = &WebVfsStat,
        .read_file = &WebVfsRead,
        .prefetch_file = nullptr,
        .read_range = &WebVfsReadRange,
    };

    rt->host = std::make_unique<sim::GameHost>(rt->runtime, nullptr, nullptr, nullptr, &rt->rng);
    ReloadStaticGameModule(*rt);
    rt->builtin_session.Reset();
    rt->audio_stream.Reset();
    RegisterWebDevCommands(*rt);
    RefreshFrame(*rt);

    g_runtime = std::move(rt);
    return 1;
}

WEB_HOST_KEEPALIVE void host_web_set_backend(const char* backend_name, int wgsl_ready) {
    if (g_runtime == nullptr) return;
    const bool was_webgpu = g_runtime->webgpu_active;
    const core::StrView req = backend_name != nullptr ? core::StrView{backend_name} : core::StrView{"webgl2"};
    if (req == "webgpu") {
        g_runtime->backend_name = "webgpu";
        g_runtime->webgpu_active = true;
        g_runtime->wgsl_ready = (wgsl_ready != 0);
    } else if (req == "null") {
        g_runtime->backend_name = "null";
        g_runtime->webgpu_active = false;
        g_runtime->wgsl_ready = false;
    } else {
        g_runtime->backend_name = "webgl2";
        g_runtime->webgpu_active = false;
        g_runtime->wgsl_ready = false;
    }
    if (was_webgpu != g_runtime->webgpu_active) render_one_frame(*g_runtime);
}

// All sampled frame pointers are owned by the host until the next render or shutdown.
WEB_HOST_KEEPALIVE const WebGpuFrame* host_web_sampled_frame_ptr() {
    if (!g_runtime || !g_runtime->webgpu_active) return nullptr;
    return &g_runtime->gpu_frame;
}

WEB_HOST_KEEPALIVE const web::WebGpuLighting* host_web_frame_lighting_ptr() {
    if (!g_runtime || !g_runtime->webgpu_active || g_runtime->lighting.vertices.empty()) return nullptr;
    return &g_runtime->lighting.gpu;
}

WEB_HOST_KEEPALIVE const rhi::ScissorRect* host_web_frame_scissor_ptr() {
    static_assert(sizeof(rhi::ScissorRect) == 4u * sizeof(u32));
    if (!g_runtime || !g_runtime->scene_clip.width) return nullptr;
    return &g_runtime->scene_clip;
}

WEB_HOST_KEEPALIVE const float* host_web_frame_vertices_ptr() {
    if (g_runtime == nullptr || g_runtime->frame_vertices.empty()) return nullptr;
    auto& output = g_runtime->color_vertices;
    if (output.empty()) {
        output.reserve(g_runtime->frame_vertices.size());
        for (const auto& v : g_runtime->frame_vertices) {
            output.push_back({v.pos.x, v.pos.y, v.pos.z, v.color.r, v.color.g, v.color.b, v.color.a});
        }
    }
    return output.front().data();
}

WEB_HOST_KEEPALIVE u32 host_web_frame_vertex_count() {
    if (g_runtime == nullptr) return 0u;
    return static_cast<u32>(g_runtime->frame_vertices.size());
}

WEB_HOST_KEEPALIVE const float* host_web_frame_clear_color_ptr() {
    if (g_runtime == nullptr) return nullptr;
    return g_runtime->frame_clear_color.data();
}

WEB_HOST_KEEPALIVE const u32* host_web_frame_batches_ptr() {
    if (g_runtime == nullptr || g_runtime->frame_batches.empty()) return nullptr;
    auto& output = g_runtime->color_batches;
    if (output.empty()) {
        output.reserve(g_runtime->frame_batches.size());
        for (const auto& b : g_runtime->frame_batches) {
            output.push_back({b.first_vertex, b.vertex_count, b.blend_mode});
        }
    }
    return output.front().data();
}

WEB_HOST_KEEPALIVE u32 host_web_frame_batch_count() {
    if (g_runtime == nullptr) return 0u;
    return static_cast<u32>(g_runtime->frame_batches.size());
}

#if defined(__EMSCRIPTEN__)
// clang-format off
EM_JS(int, ReadDiscRange, (double offset, void* dst, unsigned length), {
    try {
        const bytes = Module['readDiscRange'](offset, length);
        if (bytes.byteLength !== length) return 0;
        HEAPU8.set(bytes, dst);
        return 1;
    } catch { return 0; }
});
// clang-format on

WEB_HOST_KEEPALIVE int host_web_mount_disc_image(f64 size) {
    if (!g_runtime || !(size > 0.0 && size <= 9007199254740991.0) || std::floor(size) != size) return 0;
    WebRuntime& rt = *g_runtime;
    if (rt.packs_mounted != 0u) return 0;
    // Local file slices favor sparse directory reads. Keep 16 MiB of slots and coalesce sequential reads to 256 KiB.
    constexpr StreamLimits kDiscStream{
        .chunk_size = 16u * core::kBytesPerKiB, .max_cached_chunks = 1024u, .max_readahead_chunks = 16u};
    auto source = std::make_shared<io::ChunkedRangeSource>(
        static_cast<u64>(size),
        [&rt](u64 offset, core::MutByteSpan out) -> core::Expected<usize, io::ReadError> {
            if (!ReadDiscRange(static_cast<f64>(offset), out.data(), static_cast<unsigned>(out.size()))) {
                return std::unexpected(io::ReadError::SourceFailed);
            }
            rt.bytes_streamed += out.size();
            return out.size();
        },
        kDiscStream.chunk_size, kDiscStream.max_cached_chunks, kDiscStream.max_readahead_chunks);
    auto mount = platform::MakeIsoMount(std::move(source));
    if (!mount) return 0;
    rt.stream_limits = kDiscStream;
    (void)rt.vfs.Add(std::move(*mount), 100);
    rt.disc_mounted = true;
    ++rt.packs_mounted;
    ResetSession(rt, true);
    return !rt.fallback && rt.last_error.empty() ? 1 : 0;
}
#endif

int host_web_mount_pack_file(const char* vfs_path) {
    if (g_runtime == nullptr || vfs_path == nullptr || vfs_path[0] == '\0') {
        return 0;
    }
    const std::filesystem::path fs_path = core::PathFromUtf8(vfs_path);
    std::error_code ec;
    if (!std::filesystem::exists(fs_path, ec)) {
        g_runtime->last_error = std::string("pack path not found: ") + vfs_path;
        return 0;
    }

    std::shared_ptr<const io::Mount> mount;
    if (std::filesystem::is_directory(fs_path, ec)) {
        auto dir_res = platform::MakeDirectoryMount(fs_path);
        if (!dir_res) {
            g_runtime->last_error = "failed to mount directory pack";
            return 0;
        }
        mount = std::move(*dir_res);
    } else if (is_archive_extension(fs_path)) {
        auto zip_res = platform::MakeZipMount(fs_path, platform::ZipLimits::ModArchive());
        if (!zip_res) {
            g_runtime->last_error = "failed to mount archive pack";
            return 0;
        }
        mount = std::move(*zip_res);
    } else {
        auto dir_res = platform::MakeDirectoryMount(fs_path.parent_path());
        if (!dir_res) {
            g_runtime->last_error = "failed to mount parent directory for user file";
            return 0;
        }
        mount = std::move(*dir_res);
    }

    (void)g_runtime->vfs.Add(std::move(mount), static_cast<core::i32>(100u + g_runtime->packs_mounted));
    ++g_runtime->packs_mounted;
    g_runtime->last_error.clear();
    ReloadStaticGameModule(*g_runtime);
    g_runtime->audio_stream.Reset();
    RefreshFrame(*g_runtime);
    return 1;
}

void host_web_step_ticks(u32 ticks) {
    if (g_runtime == nullptr) return;
    if (g_runtime->disc_mounted && ticks != 0u) {
        // One worker request presents one frame. Preserve each input and audio tick in a catch-up batch.
        auto& rt = *g_runtime;
        for (u32 i = 0; i < ticks; ++i) StepSimulation(rt, i + 1u == ticks);
        render_one_frame(rt);
        // Full geometry hashes are for telemetry. Explicit Studio previews always hash their terminal frame.
        constexpr u64 kDigestIntervalTicks = 15u;
        if (rt.ticks - rt.digest_tick >= kDigestIntervalTicks) UpdateDigestAndRewind(rt, true);
        return;
    }
    for (u32 i = 0u; i < ticks; ++i) {
        step_once(*g_runtime);
    }
}

void host_web_push_input(u32 mask) {
    if (g_runtime == nullptr) return;
    g_runtime->input_mask = mask;
}

void host_web_sync_saves() {
    if (g_runtime == nullptr) return;
    web::SyncSaveStorage(web::SaveSync::Persist);
}

} // extern "C"

namespace {

constexpr const char* kUninitializedStatusJson =
    "{\"backend\":\"none\",\"driver\":\"none\",\"webgpu_supported\":false,\"webgpu_active\":false,"
    "\"local_lighting\":\"unavailable\",\"local_light_limit\":0,\"local_lights_active\":0,"
    "\"local_lights_submitted\":0,\"local_shadow_maps\":false,\"local_screen_shadow_mask\":0,"
    "\"wgsl_ready\":false,\"webgl_active\":false,\"ticks\":0,\"entities\":0,\"actors\":0,"
    "\"phase\":\"uninitialized\",\"draw_calls\":0,\"meshes\":0,\"sprites\":0,\"quads\":0,"
    "\"ui_elements\":0,\"ui_meshes\":0,\"ui_service\":false,\"ui_replaced_screens_mask\":0,"
    "\"vertices\":0,\"digest\":\"\",\"packs_mounted\":0,\"snapshot_ok\":false,"
    "\"rewind_frames\":0,\"idbfs_mounted\":false,\"game_module_loaded\":false,"
    "\"last_error\":\"not initialized\"}";

[[nodiscard]] core::StrView ActiveDriverName(const WebRuntime& rt) noexcept {
    if (rt.webgpu_active) return "webgpu";
    return rt.device ? rt.device->DriverName() : core::StrView{"none"};
}

void WriteLocalLighting(core::json::Writer& writer, const WebRuntime& rt) {
    const bool ready =
        rt.webgpu_active ? rt.wgsl_ready : rt.backend_name == "webgl2" && ActiveDriverName(rt) == "webgl2";
    const bool active = ready && !rt.lighting.vertices.empty() && rt.frame_stats.draw_calls != 0u;
    const bool tracing = active && rt.lighting.occlusion.populated &&
                         (rt.webgpu_active || rt.textures.occlusion.state == web::WebTexture::State::Ready);
    const auto& frame = rt.runtime.Bridge().frame;
    writer.Key("hd_lighting").value(!rt.display.vanilla && rt.display.scene_lighting && frame.environment.hd_lighting);
    writer.Key("local_lighting_revision");
    if (active) {
        const auto block = rt.webgpu_active ? rt.lighting.block : rt.lighting.block.ForWebGl(rt.height);
        writer.value(core::Sha256Hex(std::as_bytes(std::span{&block, 1u})));
    } else
        writer.value("off");
    writer.Key("local_lighting").value(ready ? "mesh_diffuse" : "unavailable");
    writer.Key("local_light_limit").value(ready ? web::WebLightBlock::kLimit : 0u);
    writer.Key("local_lights_submitted").value(static_cast<u64>(frame.local_lights.size()));
    writer.Key("local_lights_active").value(active ? rt.lighting.count : 0u);
    writer.Key("local_screen_shadow_mask").value(tracing ? rt.lighting.occlusion.sources : 0u);
    writer.Key("local_shadow_maps").value(false);
}

void WriteBackendStatus(core::json::Writer& writer, const WebRuntime& rt) {
    WriteLocalLighting(writer, rt);
    writer.Key("ui_service").value(rt.host && contract::SupportsUI(&rt.host->Services()));
    writer.Key("ui_meshes").value(rt.ui_meshes);
    writer.Key("ui_replaced_screens_mask").value(rt.runtime.Bridge().frame.ui_replaced_screens_mask);
    const auto& clip = rt.scene_clip;
    writer.Key("viewportWidth").value(rt.width).Key("viewportHeight").value(rt.height);
    writer.Key("contentX").value(clip.x).Key("contentY").value(clip.y);
    writer.Key("contentWidth").value(clip.width ? clip.width : rt.width);
    writer.Key("contentHeight").value(clip.height ? clip.height : rt.height);
    rt.display.Describe(writer, rt.active_preset, rt.active_aspect);
    const core::StrView driver = ActiveDriverName(rt);
    writer.Key("backend").value(core::StrView{rt.backend_name});
    writer.Key("driver").value(driver);
    writer.Key("webgpu_supported").value(rt.webgpu_supported);
    writer.Key("webgpu_active").value(rt.webgpu_active);
    writer.Key("wgsl_ready").value(rt.wgsl_ready);
    writer.Key("webgl_active").value(!rt.webgpu_active && driver == "webgl2");
}

void WriteSceneStatus(core::json::Writer& writer, const WebRuntime& rt, const sim::RenderFrameOutput& frame) {
    const usize actors = frame.Counter("actors").value_or(frame.world_sprites.size());
    const usize entities = frame.Counter("entities").value_or(frame.world_sprites.size() + frame.world_meshes.size());
    const core::StrView phase =
        !frame.active_mode.empty() ? core::StrView{frame.active_mode} : PhaseName(rt.builtin_session.phase);
    writer.Key("ticks").value(rt.ticks);
    writer.Key("entities").value(static_cast<u64>(entities));
    writer.Key("actors").value(static_cast<u64>(actors));
    writer.Key("phase").value(phase);
}

void WriteCameraStatus(core::json::Writer& writer, const sim::SceneCamera& camera) {
    writer.Key("camera").BeginObject();
    writer.Key("x").value(static_cast<f64>(camera.target.x));
    writer.Key("y").value(static_cast<f64>(camera.target.y));
    writer.Key("z").value(static_cast<f64>(camera.target.z));
    writer.Key("yaw").value(static_cast<f64>(camera.angles.z));
    writer.Key("pitch").value(static_cast<f64>(camera.angles.x));
    writer.Key("distance").value(static_cast<f64>(camera.distance));
    writer.Key("active").value(camera.active).EndObject();
}

void WriteFrameStats(core::json::Writer& writer, const WebFrameProjectionStats& stats) {
    writer.Key("draw_calls").value(static_cast<u64>(stats.draw_calls));
    writer.Key("meshes").value(static_cast<u64>(stats.mesh_count));
    writer.Key("sprites").value(static_cast<u64>(stats.sprite_count));
    writer.Key("quads").value(static_cast<u64>(stats.quad_count));
    writer.Key("ui_elements").value(static_cast<u64>(stats.ui_count));
    writer.Key("vertices").value(static_cast<u64>(stats.vertex_count));
}

void WriteMountStatus(core::json::Writer& writer, const WebRuntime& rt, std::optional<u32> mounted = {}) {
    writer.Key("fallback").value(rt.fallback);
    if (mounted) writer.Key("mounted").value(static_cast<u64>(*mounted));
    writer.Key("packs_mounted").value(static_cast<u64>(rt.packs_mounted));
}

void WriteDigest(core::json::Writer& writer, const WebRuntime& rt) {
    writer.Key("digest").value(core::StrView{rt.state_digest});
    writer.Key("digest_tick").value(rt.digest_tick);
    WriteMountStatus(writer, rt);
}

void WriteSessionStatus(core::json::Writer& writer, const WebRuntime& rt) {
    WriteDigest(writer, rt);
    writer.Key("input_mask").value(static_cast<u64>(rt.input_mask));
    writer.Key("snapshot_ok").value(rt.snapshot_ok);
    writer.Key("rewind_frames").value(static_cast<u64>(rt.rewind.Size()));
    writer.Key("idbfs_mounted").value(rt.idbfs_mounted);
    writer.Key("game_module_loaded").value(rt.game_module_loaded);
    writer.Key("last_error").value(core::StrView{rt.last_error});
}

void CopyJsonString(const core::json::Value& obj, core::StrView key, std::string& dst) {
    if (const auto* val = obj.find(key); val != nullptr && val->AsString().has_value()) {
        dst = std::string{*val->AsString()};
    }
}

void WriteStreamingLimits(core::json::Writer& writer, const WebRuntime& rt) {
    writer.Key("chunk_size").value(static_cast<u64>(rt.stream_limits.chunk_size));
    writer.Key("max_cached_chunks").value(static_cast<u64>(rt.stream_limits.max_cached_chunks));
    writer.Key("max_readahead_chunks").value(static_cast<u64>(rt.stream_limits.max_readahead_chunks));
    writer.Key("strict_on_demand").value(true);
}

void WriteTelemetryReply(core::json::Writer& writer, const WebRuntime& rt, core::StrView prefix, bool ok) {
    WriteLocalLighting(writer, rt);
    const std::string telem_type = std::string{prefix} + ":telemetry";
    writer.Key("type").value(core::StrView{telem_type});
    writer.Key("ok").value(ok);
    writer.Key("backend").value(core::StrView{rt.backend_name});
    writer.Key("wgsl_ready").value(rt.wgsl_ready);
    writer.Key("ticks").value(rt.ticks);
    WriteDigest(writer, rt);
    writer.Key("staged_scene").value(core::StrView{rt.staged_scene});
    writer.Key("active_slice").value(core::StrView{rt.active_slice});
    writer.Key("playing_slice").value(rt.playing_slice);
    writer.Key("state_loaded").value(rt.state_loaded);
    writer.Key("preset").value(core::StrView{rt.active_preset});
    writer.Key("aspect").value(core::StrView{rt.active_aspect});
    WriteStreamingLimits(writer, rt);
    writer.Key("bytes_streamed").value(rt.bytes_streamed);
}

u32 MountInputPaths(const core::json::Value& obj) {
    u32 mounted = 0u;
    const auto* paths = obj.find("paths");
    if (paths == nullptr || !paths->IsArray()) return 0u;
    for (const auto& entry : *paths->AsArray()) {
        if (const auto p = entry.AsString(); p.has_value() && !p->empty()) {
            const std::string copy{*p};
            if (host_web_mount_pack_file(copy.c_str()) != 0) ++mounted;
        }
    }
    return mounted;
}

// Embed protocol: "<prefix>:<action>" messages; replies mirror the caller's prefix.
struct EmbedMessageType {
    core::StrView prefix{"embed"};
    core::StrView action;
};

[[nodiscard]] EmbedMessageType ParseEmbedMessageType(const core::json::Value& msg) noexcept {
    const auto* type_val = msg.find("type");
    const core::StrView type =
        (type_val != nullptr && type_val->AsString().has_value()) ? *type_val->AsString() : core::StrView{};
    const usize sep = type.find(':');
    if (sep == core::StrView::npos) return EmbedMessageType{.action = type};
    return EmbedMessageType{
        .prefix = sep > 0u ? type.substr(0u, sep) : core::StrView{"embed"},
        .action = type.substr(sep + 1u),
    };
}

void HandleEmbedReady(WebRuntime& rt, const core::json::Value& /*msg*/, core::json::Writer& writer) {
    writer.Key("preview")
        .value(true)
        .Key("fallback")
        .value(rt.fallback)
        .Key("streaming")
        .value(true)
        .Key("webgpu_supported")
        .value(rt.webgpu_supported)
        .Key("backend")
        .value(core::StrView{rt.backend_name});
    WriteStreamingLimits(writer, rt);
    writer.Key("zero_bundled_assets").value(true);
}

void HandleEmbedMountInputs(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    WriteMountStatus(writer, rt, MountInputPaths(msg));
}

void HandleEmbedStageScene(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    auto options = rt.display;
    const auto* renderer = msg.find("renderer");
    const auto requested = renderer ? renderer->AsString().value_or("") : core::StrView{"auto"};
    const bool supported = requested == "auto" || requested == rt.backend_name ||
                           (!rt.webgpu_active && (requested == "webgl2" || requested == "null"));
    if (!options.Parse(msg) || !supported) {
        writer.Key("ok").value(false).Key("error").value("invalid display settings or unavailable renderer");
        return;
    }
    CopyJsonString(msg, "scene", rt.staged_scene);
    if (requested != "auto" && requested != rt.backend_name)
        host_web_set_backend(requested == "null" ? "null" : "webgl2", 0);
    rt.display = options;
    SyncDisplayPolicy(rt, msg.find("preset") != nullptr);
    RefreshFrame(rt, true);
    writer.Key("ok").value(true).Key("scene").value(core::StrView{rt.staged_scene});
    WriteBackendStatus(writer, rt);
}

void HandleEmbedReadRange(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    const auto* bytes_val = msg.find("bytes");
    rt.bytes_streamed += (bytes_val != nullptr && bytes_val->AsU64().has_value()) ? *bytes_val->AsU64() : 0u;
    writer.Key("chunk_size")
        .value(static_cast<u64>(rt.stream_limits.chunk_size))
        .Key("bytes_streamed")
        .value(rt.bytes_streamed);
}

void HandleEmbedPlaySlice(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    CopyJsonString(msg, "slice", rt.active_slice);
    CopyJsonString(msg, "scene", rt.staged_scene);
    rt.playing_slice = true;
    rt.builtin_session.phase =
        rt.active_slice.find("battle") != std::string::npos ? SessionPhase::Battle : SessionPhase::Field;
    writer.Key("playing_slice").value(true).Key("slice").value(core::StrView{rt.active_slice});
}

void HandleEmbedLoadState(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    CopyJsonString(msg, "state_id", rt.active_state_id);
    rt.state_loaded = true;
    rt.snapshot_ok = true;
    writer.Key("state_loaded").value(true).Key("state_id").value(core::StrView{rt.active_state_id});
}

constexpr u32 kQuickSaveSlots = 4u;
constexpr u32 kQuickSaveMagic = 0x31535157u; // "WQS1"
constexpr usize kMaxQuickSaveBytes = 64u * 1024u * 1024u;

struct QuickSaveHeader {
    u32 magic = kQuickSaveMagic;
    u32 schema = 0u;
    u64 tick = 0u;
    u64 size = 0u;
};

[[nodiscard]] std::filesystem::path QuickSavePath(u32 slot) {
    return std::filesystem::path{"/saves"} / ("quick-" + std::to_string(slot) + ".sav");
}

[[nodiscard]] bool CaptureSessionState(const WebRuntime& rt, u32& schema, std::vector<byte>& bytes) {
    if (ModuleOwnsSession(rt)) return rt.host->SaveModuleState(schema, bytes);
    const WebSessionSnapshot snap = rt.builtin_session.CaptureSnapshot(rt.ticks, rt.input_mask);
    const auto* raw = reinterpret_cast<const byte*>(&snap);
    schema = kWebSessionSchemaVersion;
    bytes.assign(raw, raw + sizeof(snap));
    return true;
}

[[nodiscard]] bool RestoreSessionState(WebRuntime& rt, u32 schema, core::ByteSpan bytes) {
    if (ModuleOwnsSession(rt)) return rt.host->RestoreModuleState(schema, bytes);
    if (schema != kWebSessionSchemaVersion || bytes.size() != sizeof(WebSessionSnapshot)) return false;
    WebSessionSnapshot snap{};
    std::memcpy(&snap, bytes.data(), sizeof(snap));
    rt.builtin_session.ApplySnapshot(snap);
    rt.input_mask = snap.input_mask;
    return true;
}

[[nodiscard]] bool WriteQuickSave(WebRuntime& rt, u32 slot) {
    u32 schema = 0u;
    std::vector<byte> bytes;
    if (slot >= kQuickSaveSlots || !CaptureSessionState(rt, schema, bytes)) return false;
    const QuickSaveHeader header{.schema = schema, .tick = rt.ticks, .size = bytes.size()};
    core::Str payload(sizeof(header) + bytes.size(), '\0');
    std::memcpy(payload.data(), &header, sizeof(header));
    std::memcpy(payload.data() + sizeof(header), bytes.data(), bytes.size());
    try {
        std::filesystem::create_directories(QuickSavePath(slot).parent_path());
        platform::ReplaceFile(QuickSavePath(slot), payload);
    } catch (const std::exception& error) {
        rt.last_error = std::string{"quick save failed: "} + error.what();
        return false;
    }
    return true;
}

[[nodiscard]] bool ReadQuickSave(WebRuntime& rt, u32 slot) {
    if (slot >= kQuickSaveSlots) return false;
    core::Str payload;
    try {
        payload = platform::ReadFile(QuickSavePath(slot), kMaxQuickSaveBytes);
    } catch (const std::exception& error) {
        rt.last_error = std::string{"quick load failed: "} + error.what();
        return false;
    }
    QuickSaveHeader header{};
    if (payload.size() < sizeof(header)) return false;
    std::memcpy(&header, payload.data(), sizeof(header));
    if (header.magic != kQuickSaveMagic || header.size != payload.size() - sizeof(header)) return false;
    const core::ByteSpan body{reinterpret_cast<const byte*>(payload.data() + sizeof(header)),
                              static_cast<usize>(header.size)};
    if (!RestoreSessionState(rt, header.schema, body)) return false;
    rt.ticks = header.tick;
    rt.rewind.Clear();
    return true;
}

// Shared sim::DevCommandRegistry for the web host. Active game modules answer through GameHost::ExecDevCommand.
using DevDataWriter = void (*)(const WebRuntime&, core::json::Writer&);

struct WebDevCommandSpec {
    core::StrView name;
    core::StrView category;
    core::StrView summary;
    DevDataWriter write = nullptr;
};

void WriteVec3(core::json::Writer& writer, core::StrView key, Vec3 v) {
    writer.Key(key).BeginArray().value(v.x).value(v.y).value(v.z).EndArray();
}

void WriteVec4(core::json::Writer& writer, core::StrView key, Vec4 v) {
    writer.Key(key).BeginArray().value(v.x).value(v.y).value(v.z).value(v.w).EndArray();
}

void DevStatus(const WebRuntime& rt, core::json::Writer& writer) {
    WriteBackendStatus(writer, rt);
    WriteSceneStatus(writer, rt, rt.runtime.Bridge().frame);
    WriteFrameStats(writer, rt.frame_stats);
    WriteSessionStatus(writer, rt);
}

void DevMetrics(const WebRuntime& rt, core::json::Writer& writer) {
    writer.Key("ticks").value(rt.ticks);
    WriteFrameStats(writer, rt.frame_stats);
    writer.Key("rewind_frames")
        .value(static_cast<u64>(rt.rewind.Size()))
        .Key("packs_mounted")
        .value(static_cast<u64>(rt.packs_mounted))
        .Key("bytes_streamed")
        .value(rt.bytes_streamed);
}

void DevCamera(const WebRuntime& rt, core::json::Writer& writer) {
    WriteCameraStatus(writer, rt.runtime.Bridge().frame.camera);
}

void DevLighting(const WebRuntime& rt, core::json::Writer& writer) {
    WriteLocalLighting(writer, rt);
    writer.Key("preset").value(rt.active_preset);
    const sim::SceneEnvironment& env = rt.runtime.Bridge().frame.environment;
    WriteVec3(writer, "sun_direction", env.sun_direction);
    WriteVec4(writer, "sun_color", env.sun_color);
    WriteVec4(writer, "ambient_color", env.ambient_color);
    WriteVec4(writer, "clear_color", env.clear_color);
}

void DevCsm(const WebRuntime& /*rt*/, core::json::Writer& writer) {
    writer.Key("supported")
        .value(false)
        .Key("cascades")
        .value(0u)
        .Key("note")
        .value("The web host retains painted contacts and traces eligible local lights in screen space.");
}

void DevEcs(const WebRuntime& rt, core::json::Writer& writer) {
    WriteSceneStatus(writer, rt, rt.runtime.Bridge().frame);
    writer.Key("meshes")
        .value(static_cast<u64>(rt.frame_stats.mesh_count))
        .Key("sprites")
        .value(static_cast<u64>(rt.frame_stats.sprite_count))
        .Key("game_module_loaded")
        .value(rt.game_module_loaded);
}

void DevPhase(const WebRuntime& rt, core::json::Writer& writer) {
    writer.Key("phase")
        .value(PhaseName(rt.builtin_session.phase))
        .Key("active_mode")
        .value(core::StrView{rt.runtime.Bridge().frame.active_mode})
        .Key("playing_slice")
        .value(rt.playing_slice)
        .Key("slice")
        .value(core::StrView{rt.active_slice})
        .Key("staged_scene")
        .value(core::StrView{rt.staged_scene});
}

void DevSnapshot(const WebRuntime& rt, core::json::Writer& writer) {
    writer.Key("snapshot_ok")
        .value(rt.snapshot_ok)
        .Key("rewind_frames")
        .value(static_cast<u64>(rt.rewind.Size()))
        .Key("digest")
        .value(core::StrView{rt.state_digest})
        .Key("state_loaded")
        .value(rt.state_loaded)
        .Key("state_id")
        .value(core::StrView{rt.active_state_id})
        .Key("quick_save_slots")
        .value(kQuickSaveSlots);
}

constexpr std::array<WebDevCommandSpec, 8u> kWebDevCommands{{
    {.name = "status", .category = "host", .summary = "Backend, scene, frame, and session status", .write = &DevStatus},
    {.name = "metrics", .category = "perf", .summary = "Frame and streaming counters", .write = &DevMetrics},
    {.name = "camera", .category = "scene", .summary = "Active scene camera", .write = &DevCamera},
    {.name = "lighting", .category = "render", .summary = "Scene environment lighting", .write = &DevLighting},
    {.name = "csm", .category = "render", .summary = "Cascaded shadow map state", .write = &DevCsm},
    {.name = "ecs", .category = "scene", .summary = "Entity and draw counts", .write = &DevEcs},
    {.name = "phase", .category = "session", .summary = "Session phase and staged slice", .write = &DevPhase},
    {.name = "snapshot",
     .category = "session",
     .summary = "Rewind, digest, and quick save state",
     .write = &DevSnapshot},
}};

void RegisterWebDevCommands(WebRuntime& rt) {
    for (const WebDevCommandSpec& spec : kWebDevCommands) {
        const core::Str usage = core::Str{spec.name} + " [--json]";
        (void)rt.dev_registry.RegisterCommand(
            sim::DevCommandDesc{
                .name = core::Str{spec.name},
                .category = core::Str{spec.category},
                .usage = usage,
                .summary = core::Str{spec.summary},
            },
            [&rt, spec](const sim::DevCommandContext&) {
                core::json::Writer w;
                w.BeginObject();
                spec.write(rt, w);
                w.EndObject();
                return sim::DevCommandResult::Ok(core::Str{spec.summary}, w.Take());
            });
        (void)rt.dev_registry.RegisterPanel(sim::DevPanelDesc{
            .id = core::Str{spec.name},
            .title = core::Str{spec.summary},
            .command = core::Str{spec.name} + " --json",
            .category = core::Str{spec.category},
        });
    }
}

[[nodiscard]] core::StrView DevVerb(core::StrView line) noexcept {
    const core::StrView trimmed = core::TrimAscii(line);
    const core::StrView verb = trimmed.substr(0u, trimmed.find(' '));
    return verb.empty() ? core::StrView{"help"} : verb;
}

[[nodiscard]] std::string ExecModuleDevCommandJson(const WebRuntime& rt, core::StrView line, core::StrView verb) {
    core::Str reply;
    const bool ok = rt.host->ExecDevCommand(line, reply);
    if (const auto env = sim::ParseDevEnvelope(reply); env.has_value()) {
        return sim::FormatDevEnvelope(verb, *env);
    }
    const auto parsed = core::json::ParseText(reply);
    if (parsed && parsed->IsObject()) {
        const auto res = ok ? sim::DevCommandResult::Ok({}, reply) : sim::DevCommandResult::Err(reply);
        return sim::FormatDevEnvelope(verb, res);
    }
    const auto res = ok ? sim::DevCommandResult::FromText(reply) : sim::DevCommandResult::Err(reply);
    return sim::FormatDevEnvelope(verb, res);
}

[[nodiscard]] std::string ExecDevCommandJson(WebRuntime& rt, core::StrView line) {
    const core::StrView trimmed = core::TrimAscii(line);
    const core::StrView effective = trimmed.empty() ? core::StrView{"help"} : trimmed;
    if (ModuleActive(rt)) {
        const auto verb = DevVerb(effective);
        auto reply = ExecModuleDevCommandJson(rt, effective, verb);
        if (verb == "vanilla" || verb == "ab_toggle") SyncDisplayPolicy(rt, false);
        return reply;
    }
    return rt.dev_registry.ExecuteJson(effective);
}

void HandleEmbedDevCommand(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    std::string command;
    CopyJsonString(msg, "command", command);
    writer.Key("result").RawJson(ExecDevCommandJson(rt, command));
}

// Bound one synchronous Studio request. These are replay budgets, independent of gameplay limits.
struct PreviewBudget {
    static constexpr usize kMaxSteps = 512u;
    static constexpr usize kMaxCommandBytes = 1024u;
    u64 ticks = 7200u;
    u32 commands = 64u;

    [[nodiscard]] bool Accept(const core::json::Value& step) {
        const auto* fields = step.AsObject();
        if (!fields) return false;
        if (const auto* cmd = step.find("command")) {
            const auto text = cmd->AsString().value_or("");
            if (fields->size() != 1u || commands == 0u || text.size() > kMaxCommandBytes ||
                core::TrimAscii(text).empty() || text.find_first_of("\r\n\0", 0u, 3u) != core::StrView::npos) {
                return false;
            }
            --commands;
            return true;
        }
        const auto* length = step.find("ticks");
        const auto* input = step.find("input");
        const u64 count = length ? length->AsU64().value_or(0u) : 0u;
        if (!count || count > ticks || fields->size() != (input ? 2u : 1u)) return false;
        if (input && input->AsU64().value_or(std::numeric_limits<u64>::max()) > std::numeric_limits<u32>::max()) {
            return false;
        }
        ticks -= count;
        return true;
    }
};

[[nodiscard]] bool RunPreviewStep(WebRuntime& rt, const core::json::Value& step, core::json::Writer& writer) {
    if (const auto* command = step.find("command")) {
        const auto reply = ExecDevCommandJson(rt, *command->AsString());
        const auto result = sim::ParseDevEnvelope(reply);
        writer.RawJson(reply);
        return result && result->ok;
    }
    const auto* input = step.find("input");
    rt.input_mask = input ? static_cast<u32>(*input->AsU64()) : 0u;
    // Keep tick and input semantics identical to live play. Only the terminal frame needs presentation.
    const auto ticks = *step.find("ticks")->AsU64();
    for (u64 tick = 0u; tick < ticks; ++tick) StepSimulation(rt);
    return true;
}

void HandlePreview(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    const auto* id = msg.find("requestId");
    const auto request = id ? id->AsString().value_or("") : core::StrView{};
    const auto* script = msg.find("steps");
    const auto* steps = script ? script->AsArray() : nullptr;
    const auto* paused = msg.find("paused");
    web::WebDisplay options;
    writer.Key("requestId").value(request);
    if (request.empty() || request.size() > 128u || !steps || steps->empty() ||
        steps->size() > PreviewBudget::kMaxSteps || (paused && !paused->AsBool().has_value()) || !options.Parse(msg)) {
        writer.Key("ok").value(false).Key("error").value("invalid preview request");
        return;
    }
    PreviewBudget budget;
    for (usize i = 0u; i < steps->size(); ++i) {
        if (!budget.Accept((*steps)[i])) {
            writer.Key("ok")
                .value(false)
                .Key("error")
                .value("invalid preview step or budget exceeded")
                .Key("failedStep")
                .value(static_cast<u64>(i));
            return;
        }
    }

    rt.display = options;
    ResetSession(rt, true);
    if (!rt.last_error.empty()) {
        writer.Key("ok").value(false).Key("error").value(core::StrView{rt.last_error});
        return;
    }
    writer.Key("results").BeginArray();
    for (usize i = 0u; i < steps->size(); ++i) {
        if (!RunPreviewStep(rt, (*steps)[i], writer)) {
            writer.EndArray()
                .Key("ok")
                .value(false)
                .Key("error")
                .value("preview command failed")
                .Key("failedStep")
                .value(static_cast<u64>(i));
            ResetSession(rt, true);
            return;
        }
    }
    rt.input_mask = 0u;
    rt.audio_stream.Reset();
    RefreshFrame(rt, true);
    writer.EndArray().Key("ok").value(true).Key("paused").value(!paused || *paused->AsBool());
    writer.Key("fallback").value(rt.fallback).Key("digest").value(core::StrView{rt.state_digest});
    WriteBackendStatus(writer, rt);
    WriteFrameStats(writer, rt.frame_stats);
    WriteSceneStatus(writer, rt, rt.runtime.Bridge().frame);
}

void HandleEmbedUnloadState(WebRuntime& rt, const core::json::Value& /*msg*/, core::json::Writer& writer) {
    rt.playing_slice = false;
    rt.state_loaded = false;
    rt.staged_scene.clear();
    rt.active_slice.clear();
    rt.active_state_id.clear();
    rt.builtin_session.Reset();
    writer.Key("state_loaded").value(false).Key("playing_slice").value(false);
}

using EmbedHandler = void (*)(WebRuntime&, const core::json::Value&, core::json::Writer&);

struct EmbedRoute {
    core::StrView action;
    EmbedHandler handler = nullptr;
};

constexpr std::array<EmbedRoute, 7u> kEmbedRoutes{{
    {.action = "dev-command", .handler = &HandleEmbedDevCommand},
    {.action = "ready", .handler = &HandleEmbedReady},
    {.action = "mount-inputs", .handler = &HandleEmbedMountInputs},
    {.action = "read-range", .handler = &HandleEmbedReadRange},
    {.action = "play-slice", .handler = &HandleEmbedPlaySlice},
    {.action = "load-state", .handler = &HandleEmbedLoadState},
    {.action = "unload-state", .handler = &HandleEmbedUnloadState},
}};

} // namespace

extern "C" {

const char* host_web_status_json() {
    if (g_runtime == nullptr) return kUninitializedStatusJson;
    WebRuntime& rt = *g_runtime;
    const sim::RenderFrameOutput& frame = rt.runtime.Bridge().frame;
    core::json::Writer writer;
    writer.BeginObject();
    WriteBackendStatus(writer, rt);
    if (rt.disc_mounted && ModuleActive(rt)) writer.Key("tick_hz").value(rt.host->NativeTickHz());
    WriteSceneStatus(writer, rt, frame);
    WriteCameraStatus(writer, frame.camera);
    WriteFrameStats(writer, rt.frame_stats);
    WriteSessionStatus(writer, rt);
    writer.EndObject();
    rt.status_json = writer.Take();
    return rt.status_json.c_str();
}

WEB_HOST_KEEPALIVE const char* host_web_dispatch_embed_message(const char* message_json) {
    if (g_runtime == nullptr || message_json == nullptr) {
        return R"({"type":"embed:telemetry","ok":false,"error":"not initialized"})";
    }
    WebRuntime& rt = *g_runtime;
    rt.embed_reply_json.clear();
    const auto parsed = core::json::ParseText(core::StrView{message_json});
    if (!parsed || !parsed->IsObject()) {
        rt.embed_reply_json = R"({"type":"embed:telemetry","ok":false,"error":"invalid embed message"})";
        return rt.embed_reply_json.c_str();
    }
    const EmbedMessageType type = ParseEmbedMessageType(*parsed);
    core::json::Writer writer;
    writer.BeginObject();
    const auto route = std::ranges::find(kEmbedRoutes, type.action, &EmbedRoute::action);
    if (type.action == "preview") {
        writer.Key("type").value(*parsed->find("type")->AsString());
        HandlePreview(rt, *parsed, writer);
    } else if (type.action == "stage-scene" || type.action == "apply-settings") {
        writer.Key("type").value(*parsed->find("type")->AsString());
        HandleEmbedStageScene(rt, *parsed, writer);
    } else if (route != kEmbedRoutes.end()) {
        const std::string reply_type = std::string{type.prefix} + ":" + std::string{type.action};
        writer.Key("type").value(core::StrView{reply_type}).Key("ok").value(true);
        route->handler(rt, *parsed, writer);
    } else {
        WriteTelemetryReply(writer, rt, type.prefix, type.action == "telemetry");
    }
    writer.EndObject();
    rt.embed_reply_json = writer.Take();
    return rt.embed_reply_json.c_str();
}

// A synchronous fiber switch can unwind the original export before its caller receives the return pointer.
WEB_HOST_KEEPALIVE const char* host_web_embed_reply() {
    return g_runtime ? g_runtime->embed_reply_json.c_str() : nullptr;
}

WEB_HOST_KEEPALIVE const char* host_web_exec_dev_command(const char* command_line) {
    if (g_runtime == nullptr || command_line == nullptr) {
        return R"({"ok":false,"command":"","message":"not initialized","data":{}})";
    }
    g_runtime->dev_reply_json = ExecDevCommandJson(*g_runtime, core::StrView{command_line});
    return g_runtime->dev_reply_json.c_str();
}

WEB_HOST_KEEPALIVE void host_web_reset() {
    if (g_runtime != nullptr) ResetSession(*g_runtime);
}

WEB_HOST_KEEPALIVE void host_web_set_output_sample_rate(u32 hz) {
    if (g_runtime == nullptr || hz == 0u) return;
    g_runtime->audio_stream.SetOutputSampleRate(hz);
}

WEB_HOST_KEEPALIVE u32 host_web_pcm_sample_rate() {
    return g_runtime != nullptr ? g_runtime->audio_stream.OutputSampleRate() : WebAudioStream::kDefaultSampleRateHz;
}

WEB_HOST_KEEPALIVE u32 host_web_pcm_available_frames() {
    u32 frames = 0u;
    if (g_runtime) frames = g_runtime->audio_stream.AvailableFrames();
    return frames;
}

WEB_HOST_KEEPALIVE const float* host_web_pcm_buffer_ptr() {
    auto* stream = g_runtime != nullptr ? &g_runtime->audio_stream : nullptr;
    return (stream != nullptr && !stream->drain_scratch.empty()) ? stream->drain_scratch.data() : nullptr;
}

WEB_HOST_KEEPALIVE u32 host_web_pcm_drain(float* out_interleaved, u32 max_frames) {
    return g_runtime != nullptr ? g_runtime->audio_stream.Drain(out_interleaved, max_frames) : 0u;
}

WEB_HOST_KEEPALIVE void host_web_set_paused(int paused) {
    if (g_runtime != nullptr) g_runtime->audio_stream.SetPaused(paused != 0);
}

WEB_HOST_KEEPALIVE void host_web_set_muted(int muted) {
    if (g_runtime != nullptr) g_runtime->audio_stream.SetMuted(muted != 0);
}

WEB_HOST_KEEPALIVE int host_web_quick_save(u32 slot) {
    if (g_runtime == nullptr || !WriteQuickSave(*g_runtime, slot)) return 0;
    web::SyncSaveStorage(web::SaveSync::Persist);
    return 1;
}

WEB_HOST_KEEPALIVE int host_web_quick_load(u32 slot) {
    if (g_runtime == nullptr || !ReadQuickSave(*g_runtime, slot)) return 0;
    SyncDisplayPolicy(*g_runtime, false);
    RefreshFrame(*g_runtime);
    return 1;
}

WEB_HOST_KEEPALIVE const char* host_web_save_export(const char* scope, u32 card_index, u32 slot_1based,
                                                    const char* game_id) {
    if (g_runtime == nullptr) return R"({"ok":false,"error":"not initialized"})";
    g_runtime->dev_reply_json = web::WebExportSaveShareJson(
        g_runtime->host.get(), scope != nullptr ? core::StrView{scope} : core::StrView{"card"}, card_index, slot_1based,
        game_id != nullptr ? core::StrView{game_id} : core::StrView{});
    return g_runtime->dev_reply_json.c_str();
}

WEB_HOST_KEEPALIVE const char* host_web_save_import(const char* share_string, u32 card_index, u32 slot_1based,
                                                    const char* game_id) {
    if (g_runtime == nullptr || share_string == nullptr) return R"({"ok":false,"error":"not initialized"})";
    bool mutated = false;
    g_runtime->dev_reply_json = web::WebImportSaveShareJson(
        g_runtime->host.get(), g_runtime->qr_assembler, core::StrView{share_string}, card_index, slot_1based,
        game_id != nullptr ? core::StrView{game_id} : core::StrView{}, mutated);
    if (mutated) web::SyncSaveStorage(web::SaveSync::Persist);
    return g_runtime->dev_reply_json.c_str();
}

WEB_HOST_KEEPALIVE const char* host_web_qr_encode(const char* payload) {
    if (g_runtime == nullptr || payload == nullptr || *payload == '\0') {
        return R"({"ok":false,"error":"empty qr payload"})";
    }
    auto encoded = web::WebEncodeQrJson(core::StrView{payload});
    g_runtime->qr_reply_json.swap(encoded);
    return g_runtime->qr_reply_json.c_str();
}

void host_web_shutdown() {
    web::StopMainLoop();
    if (g_runtime != nullptr) {
        if (g_runtime->host != nullptr) g_runtime->host->Unload();
        if (g_runtime->device != nullptr) {
            g_runtime->textures.Release(*g_runtime->device);
            if (g_runtime->device->Valid(g_runtime->vertex_buffer)) {
                g_runtime->device->DestroyBuffer(g_runtime->vertex_buffer);
            }
            for (const rhi::PipelineHandle pso : g_runtime->blend_psos) {
                if (g_runtime->device->Valid(pso)) {
                    g_runtime->device->DestroyPipeline(pso);
                }
            }
        }
    }
    g_runtime.reset();
}

} // extern "C"

int main() {
    return 0;
}
