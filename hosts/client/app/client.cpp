#include "client.hpp"

#include <engine/client/settings/registry.hpp>
#include <engine/core/hardware_caps.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/memory/spsc_ring.hpp>
#include <engine/core/perf_config.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/platform/fs/writable_directory.hpp>
#include <engine/platform/os.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include "../../profile_cards.hpp"
#include "client_replay.hpp"
#include "client_save_share.hpp"
#include "dev_script_runner.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace client {

using namespace core;
using namespace sim;

namespace {

using core::PathFromUtf8;
using core::PathToUtf8;
namespace fs = std::filesystem;

constexpr u32 kDefaultFastForward = 3u;
constexpr f64 kMaxStreamTickRateHz = 1000.0;
constexpr int kFramePrintPrecision = 9;
constexpr usize kTraceNameMaxBytes = 64u;
constexpr usize kTraceRingCapacity = 2048u;
constexpr usize kMaxTraceProducerLanes = 16u;
constexpr i64 kNanosecondsPerMicrosecond = 1000;
constexpr StrView kDefaultTraceZoneName = "zone";

f64 ResolveTickSeconds(const PlaybackStream* stream, f64 native_tick_hz, f64 fallback) {
    if (!stream) return native_tick_hz > 0.0 ? (1.0 / native_tick_hz) : fallback;
    if (!std::isfinite(stream->tick_rate) || stream->tick_rate < 1 || stream->tick_rate > kMaxStreamTickRateHz)
        throw std::runtime_error("invalid stream tick rate");
    return 1.0 / stream->tick_rate;
}

struct TraceEventRecord {
    std::array<char, kTraceNameMaxBytes> name{};
    i64 ts_us = 0;
    u32 tid = 1u;
    char phase = 'B';
};

struct TraceProducerLane {
    std::atomic<bool> claimed{false};
    u32 tid = 1u;
    core::SPSCRingBuffer<TraceEventRecord, kTraceRingCapacity> ring{};
};

struct TraceSinkState {
    std::array<TraceProducerLane, kMaxTraceProducerLanes> lanes{};
    std::atomic<u64> lost_events{0u};
    std::atomic<i64> origin_ns{0};
    std::atomic<bool> active{false};
};

TraceSinkState g_trace_sink{};

[[nodiscard]] TraceProducerLane* AcquireTraceLane() noexcept {
    thread_local TraceProducerLane* tls_lane = nullptr;
    if (tls_lane != nullptr) return tls_lane;
    for (usize i = 0u; i < kMaxTraceProducerLanes; ++i) {
        if (!g_trace_sink.lanes[i].claimed.exchange(true, std::memory_order_acq_rel)) {
            g_trace_sink.lanes[i].tid = static_cast<u32>(i + 1u);
            tls_lane = &g_trace_sink.lanes[i];
            return tls_lane;
        }
    }
    return nullptr;
}

void PushTraceEventRt(cstr name, char phase) noexcept {
    if (!g_trace_sink.active.load(std::memory_order_acquire)) return;
    TraceProducerLane* lane = AcquireTraceLane();
    if (lane == nullptr) {
        g_trace_sink.lost_events.fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    TraceEventRecord rec{};
    if (name != nullptr) {
        const usize len = std::min(std::strlen(name), kTraceNameMaxBytes - 1u);
        std::memcpy(rec.name.data(), name, len);
        rec.name[len] = '\0';
    } else if (phase == 'B') {
        std::memcpy(rec.name.data(), kDefaultTraceZoneName.data(), kDefaultTraceZoneName.size());
        rec.name[kDefaultTraceZoneName.size()] = '\0';
    }
    const i64 now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
    rec.ts_us = (now_ns - g_trace_sink.origin_ns.load(std::memory_order_relaxed)) / kNanosecondsPerMicrosecond;
    rec.tid = lane->tid;
    rec.phase = phase;
    if (!lane->ring.Push(rec)) {
        g_trace_sink.lost_events.fetch_add(1u, std::memory_order_relaxed);
    }
}

void DrainTraceSink(std::vector<TraceEventRecord>& out) {
    TraceEventRecord rec{};
    for (auto& lane : g_trace_sink.lanes) {
        if (!lane.claimed.load(std::memory_order_acquire)) continue;
        while (lane.ring.Pop(rec)) {
            out.push_back(rec);
        }
    }
}

void OnTraceBegin(cstr name) {
    PushTraceEventRt(name, 'B');
}

void OnTraceEnd() {
    PushTraceEventRt(nullptr, 'E');
}

[[nodiscard]] platform::VSyncMode ParseVSyncMode(StrView mode) noexcept {
    if (mode == "off") return platform::VSyncMode::Off;
    if (mode == "on") return platform::VSyncMode::On;
    return platform::VSyncMode::Adaptive;
}

[[nodiscard]] bool TryApplyNamedPreset(StrView preset, settings::VideoSettings& video) noexcept {
    if (preset == "enhanced") {
        settings::ApplyLookPreset(video, settings::LookPresetId::Enhanced);
        return true;
    }
    if (preset == "smooth") {
        settings::ApplyLookPreset(video, settings::LookPresetId::Smooth);
        return true;
    }
    if (preset == "steam_deck") {
        settings::ApplyLookPreset(video, settings::LookPresetId::SteamDeck);
        return true;
    }
    if (preset == "modern_hd") {
        settings::ApplyLookPreset(video, settings::LookPresetId::ModernHd);
        return true;
    }
    if (preset == "crisp_hd") {
        settings::ApplyScenePreset(video, settings::ScenePresetId::CrispHd);
        return true;
    }
    if (preset == "2d_hd") {
        settings::ApplyScenePreset(video, settings::ScenePresetId::Hd2d);
        return true;
    }
    if (preset == "2d_hd_plus") {
        settings::ApplyScenePreset(video, settings::ScenePresetId::Hd2dPlus);
        return true;
    }
    return false;
}

[[nodiscard]] Opt<Hd2dPresetId> TryParseLegacyPresetId(StrView preset) noexcept {
    if (preset == "classic") return Hd2dPresetId::ClassicCrisp;
    if (preset == "balanced") return Hd2dPresetId::Hd2dBalanced;
    if (preset == "hd2d") return Hd2dPresetId::Hd2dCinematic;
    if (preset == "diorama") return Hd2dPresetId::Diorama;
    if (preset == "handheld") return Hd2dPresetId::HandheldLowPower;
    return std::nullopt;
}

[[nodiscard]] Hd2dPostConfig ResolveHostPostConfig(const Options& options, const rhi::DeviceCapabilities& gpu_caps,
                                                   settings::ClientSettings& loaded_settings) {
    if (options.vanilla) {
        Hd2dPostConfig classic = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
        classic.diorama_details = false;
        classic.reduced_motion = options.reduced_motion;
        classic.flash_reduction = options.flash_reduction;
        return classic;
    }

    settings::SettingsRegistry registry = settings::SettingsRegistry::WithBuiltins();
    loaded_settings.gameplay.fast_forward_speed = kDefaultFastForward;
    bool has_video_tuning = false;
    const fs::path settings_path = PathFromUtf8(options.profile) / "settings.toml";
    if (fs::exists(settings_path)) {
        std::ifstream in(settings_path, std::ios::binary);
        if (in) {
            Str toml_text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            Str parse_err;
            if (!settings::ParseSettingsToml(toml_text, registry, loaded_settings, &parse_err, &has_video_tuning)) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Engine,
                                   "settings.toml parse error (using defaults): " + parse_err);
            }
        }
    }

    auto& speed = loaded_settings.gameplay.fast_forward_speed;
    speed = std::clamp(options.fast_forward.value_or(speed), settings::kMinFastForwardSpeed,
                       ui::UiSettingsController::kMaxInteractiveSpeed);
    const auto legacy = TryParseLegacyPresetId(options.preset);
    const bool named = !options.preset.empty() && TryApplyNamedPreset(options.preset, loaded_settings.video);
    const auto automatic = gpu_caps.is_constrained_backend || gpu_caps.is_software_rasterizer
                               ? Hd2dPresetId::HandheldLowPower
                               : Hd2dPresetId::Hd2dBalanced;
    Hd2dPostConfig post_cfg = named || (!legacy && has_video_tuning)
                                  ? BuildHd2dPostConfigFromSettings(loaded_settings.video)
                                  : MakeHd2dPostPreset(legacy.value_or(automatic));
    post_cfg.precise_geometry = loaded_settings.video.precise_geometry;
    post_cfg.fxaa = loaded_settings.video.FxaaEnabled();
    post_cfg.diorama_details = post_cfg.diorama_details || options.diorama;
    post_cfg.reduced_motion = post_cfg.reduced_motion || options.reduced_motion || loaded_settings.video.reduced_motion;
    post_cfg.flash_reduction =
        post_cfg.flash_reduction || options.flash_reduction || loaded_settings.ui.flash_reduction;
    return post_cfg;
}

void LogRuntimeCapabilities(const Renderer& renderer, const rhi::DeviceCapabilities& gpu_caps) {
    core::RuntimeCapabilities rt_caps{};
    rt_caps.cpu = core::ProbeCpuCapabilities();
    if (rt_caps.cpu.system_ram_mb == 0u) rt_caps.cpu.system_ram_mb = client::QuerySystemRamMb();
    rt_caps.gpu.driver_name = Str{renderer.DriverName()};
    rt_caps.gpu.api_major = gpu_caps.api_major;
    rt_caps.gpu.api_minor = gpu_caps.api_minor;
    rt_caps.gpu.supports_spirv =
        (gpu_caps.supported_shader_formats & rhi::DeviceCapabilities::kShaderFormatSpirv) != 0u;
    rt_caps.gpu.supports_dxil = (gpu_caps.supported_shader_formats & rhi::DeviceCapabilities::kShaderFormatDxil) != 0u;
    rt_caps.gpu.supports_msl = (gpu_caps.supported_shader_formats & rhi::DeviceCapabilities::kShaderFormatMsl) != 0u;
    rt_caps.gpu.supports_hdr_float = rhi::HasHdrTargetSupport(gpu_caps);
    rt_caps.gpu.supports_depth_d32 = gpu_caps.supports_depth_mrt;
    rt_caps.gpu.supports_r8_textures = gpu_caps.supports_r8_textures;
    rt_caps.gpu.supports_msaa_4x = gpu_caps.supports_msaa_4x;
    rt_caps.gpu.supports_anisotropy = gpu_caps.supports_anisotropy;
    rt_caps.gpu.supports_compute = gpu_caps.supports_compute;
    rt_caps.gpu.is_constrained = gpu_caps.is_constrained_backend;
    if (gpu_caps.is_software_rasterizer) {
        rt_caps.gpu.acceleration = core::GpuAcceleration::Software;
    } else if (gpu_caps.is_constrained_backend || gpu_caps.is_handheld_apu || gpu_caps.is_low_power_igpu) {
        rt_caps.gpu.acceleration = core::GpuAcceleration::Integrated;
    } else {
        rt_caps.gpu.acceleration = core::GpuAcceleration::Hardware;
    }
#ifdef ENGINE_HAS_AV1
    rt_caps.has_av1_decoder = true;
#endif
    ENGINE_LOG_CH_INFO(core::LogChannel::Engine, rt_caps.FormatSummary());
}

} // namespace

struct Client::PcmCapture {
    std::ofstream stream{};
};

struct Client::Telemetry {
    std::ofstream frametime_csv{};
    Str trace_path{};
    std::vector<TraceEventRecord> drained_events{};
    u64 frame_index = 0u;
    bool trace_installed = false;
};

Client::SessionState::SessionState() = default;
Client::SessionState::~SessionState() = default;

Client::Client(const Options& opts) : m_sim(opts, m_core) {}

Client::~Client() {
    m_present.media.Shutdown();
}

void Client::OpenPcmCapture(const Str& pcm_out, bool has_stream) {
    if (pcm_out.empty()) return;
    if (!has_stream) throw std::invalid_argument("this game does not supply continuous PCM");
    if (!m_session.pcm) m_session.pcm = core::MakeHeapBox<PcmCapture>();
    m_session.pcm->stream.open(PathFromUtf8(pcm_out), std::ios::binary | std::ios::noreplace);
    if (!m_session.pcm->stream) throw std::runtime_error("cannot create new PCM capture");
}

bool Client::IsPcmCaptureOpen() const noexcept {
    return m_session.pcm && m_session.pcm->stream.is_open();
}

void Client::WritePcmCapture(Span<const i16> samples) {
    if (!IsPcmCaptureOpen()) return;
    if (!samples.empty()) {
        m_session.pcm->stream.write(reinterpret_cast<const char*>(samples.data()),
                                    static_cast<std::streamsize>(samples.size_bytes()));
    }
    if (!m_session.pcm->stream) throw std::runtime_error("PCM capture write failed");
}

void Client::FlushPcmCapture() {
    if (IsPcmCaptureOpen() && !m_session.pcm->stream.flush()) throw std::runtime_error("PCM capture flush failed");
}

void Client::ConfigureBridgeAndPerf() {
    auto& bridge = m_sim.bridge;
    const auto& options = m_sim.options;
    m_session.window_size = options.size;
    bridge.width = options.size.x;
    bridge.height = options.size.y;
    bridge.profile_dir = options.profile;
    bridge.active_locale = options.vanilla ? Str{} : options.lang;
    bridge.quad_capacity = Renderer::QuadCapacity();
    if (!options.vanilla) {
        if (options.mods.size() == 1) bridge.mod_path = options.mods.front();
        if (options.mods.size() > 1) m_sim.mod_sources.emplace(ModSources{options.mods});
    }
    m_sim.host.SetPackVfs(m_core.mounts.Open(m_core.vfs, options));
    sim::BindBridgeVfs(bridge, m_core.vfs);
    m_present.media.BindVideoProvider(bridge, &m_core.vfs);

    core::RuntimePerfConfig perf_cfg =
        options.fluid ? core::RuntimePerfConfig::Fluid(options.present_hz) : core::RuntimePerfConfig{};
    const u64 sdl_ram_mb = client::QuerySystemRamMb();
    const u64 host_ram_mb = sdl_ram_mb > 0u ? sdl_ram_mb : core::ProbeCpuCapabilities().system_ram_mb;
    perf_cfg.ApplySystemRamBudget(host_ram_mb);
    perf_cfg.deterministic_mode = options.offscreen;
    perf_cfg.vanilla_mode = options.vanilla;
    bridge.perf = perf_cfg.Effective();
    bridge.perf.mod_live_reload = options.hot_reload;
    m_sim.rewind = sim::RewindBuffer(sim::RewindConfig{.capacity = options.vanilla ? 0u : options.rewind_frames});

    using core::operator""_id;
    bridge.reload_options.emplace_back("precision"_id, options.precision == "modern" ? 1 : 0);
    if (!options.difficulty.empty()) {
        constexpr i32 kDifficultyChallenge = 3;
        constexpr i32 kDifficultyOverdrive = 4;
        i32 diff_code = 1;
        if (options.difficulty == "off" || options.difficulty == "classic") {
            diff_code = 0;
        } else if (options.difficulty == "dynamic") {
            diff_code = 2;
        } else if (options.difficulty == "challenge") {
            diff_code = kDifficultyChallenge;
        } else if (options.difficulty == "overdrive") {
            diff_code = kDifficultyOverdrive;
        }
        bridge.reload_options.emplace_back("difficulty"_id, diff_code);
    }
    if (options.dragon_tier >= 0) {
        bridge.reload_options.emplace_back("dragon_tier"_id, options.dragon_tier);
    }
}

void Client::OpenRuntimeModule() {
    const bool shadow_copy =
        m_sim.options.dev_mode || (m_sim.bridge.perf.mod_live_reload && !m_sim.bridge.perf.vanilla_mode);
    const Str& content_source = !m_sim.options.disc.empty() ? m_sim.options.disc : m_sim.options.disc_url;
    if (m_sim.options.standalone || (!m_sim.options.packs.empty() && content_source.empty())) {
        if (!m_sim.host.LoadDynamic(m_sim.options.game, nullptr, shadow_copy))
            throw std::runtime_error("cannot start game module " + m_sim.options.game + ": " +
                                     m_sim.bridge.frame.status_banner);
    } else {
        OpenGame();
    }
}

void Client::OpenHotReloadWatcher() {
    using Kind = HotReloadDispatch::Kind;
    auto& watches = m_session.hot_reload_watcher;
    watches.Stop();
    const auto& options = m_sim.options;
    if (!options.hot_reload) return;
    if (!options.watch_game.empty() && !watches.Watch(options.watch_game, Kind::Source))
        throw std::invalid_argument("cannot watch game source directory");

    const auto attach = [&](const Str& path, Kind kind) {
        if (path.empty()) return;
        std::error_code ec;
        const auto status = fs::status(PathFromUtf8(path), ec);
        if (ec || !fs::exists(status)) return;
        if (kind == Kind::Content && fs::is_regular_file(status)) kind = Kind::Archive;
        if (!watches.Watch(path, kind)) ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "Cannot watch " + path);
    };
    attach(options.shader_dir, Kind::Shader);
    if (options.launch_policy.allow_mods) {
        for (const Str& mod : options.mods) attach(mod, Kind::Content);
        for (const Str& pack : options.packs) attach(pack, Kind::Content);
    }
    for (const Str& dir : options.asset_dirs) attach(dir, Kind::Content);
    attach(options.ui_document, Kind::Content);
    attach(m_sim.host.SourcePath(), Kind::Game);
}

void Client::OpenStreamAndMedia() {
    const auto& options = m_sim.options;
    const auto* movie = options.offscreen && options.movie.empty() ? "none" : options.movie.c_str();
    const auto* stream = m_sim.playback_stream ? &*m_sim.playback_stream : nullptr;
    const Str& content_source = !options.disc.empty() ? options.disc : options.disc_url;
    const bool pack_mode = !options.packs.empty() && content_source.empty();
    if (options.standalone && !pack_mode && !stream && options.pcm_out.empty()) return;
    const f64 native_tick_hz = m_sim.host.NativeTickHz();
    m_session.tick_seconds = ResolveTickSeconds(stream, native_tick_hz, m_session.tick_seconds);
    OpenPcmCapture(options.pcm_out, stream != nullptr || m_sim.host.IsModuleContract());
    const u32 stream_rate = stream ? stream->sample_rate : 0u;
    const bool expect_continuous_pcm = (stream != nullptr) || (native_tick_hz > 0.0);
    const platform::os::DynLib empty_adapter{};
    const platform::os::DynLib& adapter_ref = m_adapter ? *m_adapter : empty_adapter;
    if (!m_present.media.Open(adapter_ref, content_source.c_str(), *movie ? movie : nullptr, &m_sim.bridge.media_names,
                              options.mute_audio, stream_rate, &m_core.vfs, !options.pcm_out.empty(),
                              expect_continuous_pcm))
        throw std::runtime_error("media initialization failed");
    m_present.media.SetAudioMastering(!options.vanilla && !expect_continuous_pcm, !options.vanilla);
}

void Client::SyncViewportForFrame() noexcept {
    const auto display = m_present.window.CurrentDisplayInput();
    const auto drawable =
        !m_sim.options.offscreen && display.drawable_width > 0 && display.drawable_height > 0
            ? UVec2{static_cast<u32>(display.drawable_width), static_cast<u32>(display.drawable_height)}
            : m_session.window_size;
    m_session.window_size = drawable;
    const auto vp = m_present.renderer.ResolveViewport(drawable.x, drawable.y);
    const auto& preview = m_present.preview;
    const auto& current = preview.Active() ? preview.EffectiveSettings() : m_present.settings;
    const auto scale = static_cast<f32>(current.ui.ui_scale_percent) / settings::kDefaultUiScalePercent;
    auto& spaces = m_present.spaces;
    spaces =
        ui::ResolveResolutionSpaces(vp.render_extent, drawable, m_sim.options.offscreen ? 1.0f : display.display_scale,
                                    ui::LayoutDensityStyle::Modern, scale);
    m_sim.bridge.width = spaces.game_res.x;
    m_sim.bridge.height = spaces.game_res.y;
    if (m_present.overlay_host) m_present.overlay_host->SetDpRatio(spaces.dp_ratio);
}

DisplayRectPx Client::OverlayRect() const noexcept {
    // The camera can restrict widescreen during extraction. Use the same physical
    // presentation area as Draw, independently of internal resolution scaling.
    const auto& camera = m_sim.bridge.frame.camera;
    const auto size = m_session.window_size;
    return m_present.renderer.ResolveViewport(size.x, size.y, !camera.active || camera.allow_widescreen).present_rect;
}

void Client::OpenTelemetry() {
    const auto& options = m_sim.options;
    if (!options.update_dir.empty()) {
        fs::create_directories(PathFromUtf8(options.update_dir));
        ENGINE_LOG_CH_INFO(core::LogChannel::Engine, "update staging directory: " + options.update_dir);
    }
    if (options.frametime_log.empty() && options.trace_file.empty()) return;
    m_session.telemetry = core::MakeHeapBox<Telemetry>();
    if (!options.frametime_log.empty()) {
        m_session.telemetry->frametime_csv.open(PathFromUtf8(options.frametime_log), std::ios::out | std::ios::trunc);
        if (m_session.telemetry->frametime_csv) {
            m_session.telemetry->frametime_csv << "frame,ms\n";
        }
    }
    if (!options.trace_file.empty()) {
        g_trace_sink.active.store(false, std::memory_order_release);
        for (auto& lane : g_trace_sink.lanes) lane.ring.clear();
        g_trace_sink.lost_events.store(0u, std::memory_order_release);
        g_trace_sink.origin_ns.store(std::chrono::steady_clock::now().time_since_epoch().count(),
                                     std::memory_order_release);
        g_trace_sink.active.store(true, std::memory_order_release);
        m_session.telemetry->drained_events.clear();
        m_session.telemetry->trace_path = options.trace_file;
        m_session.telemetry->trace_installed = true;
        core::SetTraceHooks(&OnTraceBegin, &OnTraceEnd);
    }
}

void Client::RecordFrameTime(std::chrono::steady_clock::time_point start) {
    if (m_tools.profile || m_tools.metrics) {
        const auto dt = std::chrono::steady_clock::now() - start;
        m_tools.frame_ms = std::chrono::duration<f64, std::milli>(dt).count();
    }
    if (!m_session.telemetry) return;
    if (m_session.telemetry->trace_installed) DrainTraceSink(m_session.telemetry->drained_events);
    if (!m_session.telemetry->frametime_csv.is_open()) return;
    constexpr int kFrameTimePrecision = 3;
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const f64 ms = std::chrono::duration<f64, std::milli>(elapsed).count();
    m_session.telemetry->frametime_csv << ++m_session.telemetry->frame_index << ',' << std::fixed
                                       << std::setprecision(kFrameTimePrecision) << ms << '\n';
}

void Client::CloseTelemetry() {
    if (!m_session.telemetry) return;
    if (m_session.telemetry->frametime_csv.is_open()) {
        m_session.telemetry->frametime_csv.flush();
        m_session.telemetry->frametime_csv.close();
    }
    if (m_session.telemetry->trace_installed) {
        core::SetTraceHooks(nullptr, nullptr);
        g_trace_sink.active.store(false, std::memory_order_release);
        DrainTraceSink(m_session.telemetry->drained_events);
        const u64 lost = g_trace_sink.lost_events.load(std::memory_order_acquire);
        if (lost > 0u) {
            ENGINE_LOG_CH_WARN(core::LogChannel::Engine,
                               "trace ring dropped " + std::to_string(lost) + " telemetry events");
        }
        const auto& snapshot = m_session.telemetry->drained_events;
        std::ofstream trace_out(PathFromUtf8(m_session.telemetry->trace_path), std::ios::out | std::ios::trunc);
        if (trace_out) {
            trace_out << R"({"traceEvents":[)";
            for (usize i = 0u; i < snapshot.size(); ++i) {
                if (i > 0u) trace_out << ',';
                trace_out << R"({"name":")" << snapshot[i].name.data() << R"(","ph":")" << snapshot[i].phase
                          << R"(","ts":)" << snapshot[i].ts_us << R"(,"pid":1,"tid":)" << snapshot[i].tid << '}';
            }
            trace_out << R"(],"lostTraceEvents":)" << lost << "}\n";
        }
        m_session.telemetry->drained_events.clear();
        m_session.telemetry->trace_installed = false;
    }
    m_session.telemetry.reset();
}

void Client::OpenPresentation() {
    const auto& options = m_sim.options;
    if (!options.vanilla) {
        RunClientStartupAssetCook(m_core.vfs, m_session.cooker, options, m_session.last_cook_summary);
        m_session.cooker_initialized = true;
    }
    auto assets = ResolveUiAssets(m_core.vfs.Snapshot(), options.font, options.vanilla);
    if (assets.images) (void)m_core.vfs.AddMount(std::move(assets.images));
    m_present.interface_fonts = std::move(assets.fonts);
    if (!m_present.window.Initialize(
            {DEFAULT_WINDOW_TITLE, m_session.window_size.x, m_session.window_size.y, false, options.fullscreen}))
        throw std::runtime_error("window creation failed");
    m_present.window.SetVSyncMode(ParseVSyncMode(options.vsync));
    rhi::Device::ConfigureDevicePreferences(options.renderer, options.gpu_debug);
    const Str shader_cache_dir = PathToUtf8(PathFromUtf8(options.profile) / "shader_cache");
    if (!m_present.renderer.Open(
            options.offscreen ? nullptr : m_present.window.NativeWindow(), &m_present.interface_fonts, options.filter,
            options.shader_dir.empty() ? nullptr : options.shader_dir.c_str(), &m_core.jobs, shader_cache_dir.c_str()))
        throw std::runtime_error("graphics initialization failed");
    if (!options.vanilla) {
        if (const auto ext_res = m_present.renderer.ReloadSpriteExtensions(m_core.vfs.Snapshot()); !ext_res) {
            ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "sprite extensions load skipped: " + ext_res.error());
        }
    }
    m_present.renderer.SetDisplayConfig(options.display);
}

void Client::BindSaveShareUi() {
    if (m_present.overlay_host) {
        m_present.overlay_host->SetTextureFallback(OverlayTextureFallback{
            .ctx = &m_present.settings_ui,
            .synthesize =
                [](void* raw, core::StrView source, OverlayTexture& out_tex) {
                    if (!source.starts_with("qr://save/")) return false;
                    const auto* ctrl = static_cast<const ui::UiSettingsController*>(raw);
                    const core::StrView payload = ctrl->CurrentQrPayload();
                    if (payload.empty()) return false;
                    const auto qr = core::EncodeQrCode(payload);
                    if (!qr) return false;
                    constexpr core::u32 kQrPixelScale = 2u;
                    core::u32 w = 0u;
                    core::u32 h = 0u;
                    out_tex.rgba = core::RenderQrCodeRgba8(*qr, kQrPixelScale, w, h);
                    out_tex.width = static_cast<core::i32>(w);
                    out_tex.height = static_cast<core::i32>(h);
                    out_tex.pixel_art = true;
                    return true;
                },
        });
    }
    m_present.settings_ui.SetSaveShareActions(ui::SaveShareActions{
        .export_clipboard =
            [this](const ui::SaveShareRequest& req) {
                const auto res = ExecuteSaveShareExport(m_sim.host, m_sim.cards.get(), m_sim.options.profile, req);
                if (!res) {
                    Notify("Save export failed: " + res.error(), true);
                    return;
                }
                const core::Str label{core::SaveShareKindName(res->kind)};
                const core::usize page_count = res->qr_pages.size();
                m_present.settings_ui.SetQrPreview(label, res->qr_pages);
                const bool copied = m_present.window.SetClipboardText(res->share_string);
                Notify(copied ? std::format("Copied {} ({} chars, {} QR page{})", label, res->share_string.size(),
                                            page_count, page_count == 1u ? "" : "s")
                              : std::format("Exported {} ({} chars, {} QR page{})", label, res->share_string.size(),
                                            page_count, page_count == 1u ? "" : "s"));
            },
        .import_clipboard =
            [this](const ui::SaveShareRequest& req) {
                const auto clip = m_present.window.GetClipboardText();
                if (!clip || core::TrimAscii(*clip).empty()) {
                    Notify("Clipboard is empty (copy a compressed save string first)", true);
                    return;
                }
                const auto res = ExecuteSaveShareImport(m_sim.host, m_sim.cards.get(), m_sim.options.profile, *clip,
                                                        req.card_index, req.slot_1based, &m_session.qr_assembler);
                if (!res) {
                    Notify("Save import failed: " + res.error(), true);
                    return;
                }
                if (res->pending_qr_chunks) {
                    Notify(std::format("QR chunk received ({}/{})", res->qr_received, res->qr_total));
                    return;
                }
                Notify(std::format("Imported {} ({} bytes)", core::SaveShareKindName(res->kind), res->raw_bytes));
            },
    });
}

void Client::Open() {
    const auto& options = m_sim.options;
    auto& bridge = m_sim.bridge;
    if (options.capture_only && !options.offscreen)
        throw std::invalid_argument("capture-only mode requires offscreen commands");
    fs::create_directories(PathFromUtf8(options.profile));
    OpenTelemetry();
    ConfigureBridgeAndPerf();
    if (!options.pcm_out.empty() && !options.offscreen)
        throw std::invalid_argument("stream capture requires an offscreen game module");
    m_sim.cards = hosts::ProfileCards::Bind(m_sim.host, options.profile, options.mcr_file, options.load_save);
    OpenRuntimeModule();
    sim::ApplyRuntimeCliOverrides(m_sim.host, options, options.preset);
    OpenPresentation();
    bridge.track_retired_meshes = true;
    SyncViewportForFrame();
    const rhi::DeviceCapabilities gpu_caps = m_present.renderer.Caps();
    LogRuntimeCapabilities(m_present.renderer, gpu_caps);
    const Hd2dPostConfig post_cfg = ResolveHostPostConfig(options, gpu_caps, m_present.settings);
    SyncInputProfile(ProfileAction::Load);
    m_sim.host.SetPreviewReframing(!options.vanilla && !m_present.settings.video.camera_lock);
    m_services.post_config = ResolveEffectivePostConfig(post_cfg, gpu_caps);
    m_present.renderer.SetPostConfig(m_services.post_config);
    OpenOverlay();
    BindSaveShareUi();
    if (m_present.overlay_host) {
        // Flush initial module data-model bindings before mounting pack screens so dynamic styles bind cleanly.
        m_present.settings_ui.SyncViewModel(*m_present.overlay_host);
        SyncOverlayCommands(0.0f);
        SyncTools();
        SyncControlHints();
        if (options.ui_document.empty()) {
            LoadPackOverlayScreens();
            m_present.overlay_host->HideAllDocuments();
        }
    }
    bridge.frame.ui_replaced_screens_mask = ActiveReplacedUiScreensMask();
    SyncViewportForFrame();
    OpenStreamAndMedia();
    OpenHotReloadWatcher();
    OpenClientReplay(*this, m_sim.options, m_sim.host, m_sim.bridge, m_core.rng);
    OpenClientDevRunner(*this, m_sim.options, m_sim.host, m_sim.bridge, m_present.renderer, m_present.media,
                        [this](Command c) { Step(std::move(c)); });
    if (m_sim.cards) m_sim.cards->CommitImport();
}

void Client::PrintFrame() const {
    const auto& f = m_sim.bridge.frame;
    auto banner = f.status_banner;
    for (auto& ch : banner)
        if (ch <= ' ') ch = '_';
    Str pos_x;
    Str pos_z;
    core::AppendFloat(pos_x, f.position.x, kFramePrintPrecision);
    core::AppendFloat(pos_z, f.position.z, kFramePrintPrecision);
    std::cout << "FRAME mode=" << f.active_mode << " area=" << (f.location.empty() ? "-" : f.location) << " x=" << pos_x
              << " z=" << pos_z;
    for (const auto& [name, value] : f.counters) std::cout << ' ' << name << '=' << value;
    std::cout << " saves=" << f.save_count << " editing=" << f.menu_editing << " xruns=" << m_present.media.XrunCount()
              << " audio=" << m_present.media.RenderedFrames() << " audible=" << m_present.media.AudibleFrames()
              << " playing_movie=" << m_present.media.PlayingMovie() << " movie=" << m_present.media.MovieFrames()
              << " active_media=" << m_present.media.ActiveSelection() << " score=" << f.background_music.value_or(0)
              << " cues=" << m_present.media.LastTriggerCount() << " reloads=" << f.reload_count
              << " generation=" << m_sim.host.ReloadGeneration() << " share=" << m_session.shares;
    std::cout << " banner=" << banner << '\n' << std::flush;
}

void Client::SaveMenuChanges() {
    auto before = std::exchange(m_present.menu_snapshot, std::nullopt);
    if (!before || *before == m_present.settings || m_sim.options.vanilla) return;
    constexpr StrView kFile = "settings.toml";
    auto profile = platform::WritableDirectory::OpenRoot(PathFromUtf8(m_sim.options.profile));
    if (!profile) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "Cannot open the profile for settings changes");
        return;
    }
    const auto bytes = io::ReadBoundedFromMount(**profile, kFile, 0u);
    if (!bytes && bytes.error() != io::VfsError::NotFound) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "Cannot read settings.toml, leaving it untouched");
        return;
    }
    StrView source;
    if (bytes && !bytes->empty()) source = {reinterpret_cast<const char*>(bytes->data()), bytes->size()};
    const auto text = settings::UpdateSettingsToml(source, *before, m_present.settings);
    if (!text) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "Leaving settings.toml untouched: " + text.error());
        return;
    }
    if (!(*profile)->Replace(kFile, std::as_bytes(std::span{*text})))
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "Cannot save settings.toml");
}

void Client::Close() {
    SaveMenuChanges();
    m_session.hot_reload_watcher.Stop();
    CloseClientDevRunner(*this);
    CloseClientReplay(*this, m_sim.options, m_sim.host, m_sim.bridge);
    CloseTelemetry();
    if (m_present.overlay_host) m_present.overlay_host->Shutdown();
    m_present.media.Shutdown();
    m_sim.host.Unload();
    m_sim.bridge.content = {};
}

} // namespace client
