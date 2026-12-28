#include "client.hpp"

#include <engine/core/crash_report.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/fs/directory_mount.hpp>
#include <engine/core/hardware_caps.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/memory/spsc_ring.hpp>
#include <engine/core/perf_config.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/zip/file_mount.hpp>
#include <engine/modding/pack_planner.hpp>
#include <engine/modding/provider_mount.hpp>
#include <engine/rhi/rhi.hpp>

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

constexpr f64 kMaxStreamTickRateHz = 1000.0;
constexpr int kFramePrintPrecision = 9;

f64 ResolveTickSeconds(const PlaybackStream* stream, f64 fallback) {
    if (!stream) return fallback;
    if (!std::isfinite(stream->tick_rate) || stream->tick_rate < 1 || stream->tick_rate > kMaxStreamTickRateHz)
        throw std::runtime_error("invalid stream tick rate");
    return 1.0 / stream->tick_rate;
}

bool VfsStatFile(void* ctx, cstr path, u64* out_size, bool* out_dir, bool* out_exists) {
    auto* vfs = static_cast<io::AsyncVFS*>(ctx);
    if (!vfs || !path) return false;
    const auto snap = vfs->Snapshot();
    const auto st = snap.Stat(path);
    if (!st) {
        if (out_exists) *out_exists = false;
        return true;
    }
    if (out_size) *out_size = st->size;
    if (out_dir) *out_dir = st->directory;
    if (out_exists) *out_exists = true;
    return true;
}

bool VfsReadFile(void* ctx, cstr path, u8* out, usize capacity, usize* out_size) {
    auto* vfs = static_cast<io::AsyncVFS*>(ctx);
    if (!vfs || !path || !out_size) return false;
    const auto snap = vfs->Snapshot();
    const auto st = snap.Stat(path);
    if (!st || st->directory) return false;
    *out_size = static_cast<usize>(st->size);
    if (st->size > capacity || (st->size > 0 && !out)) return false;
    if (st->size == 0) return true;
    const auto read = snap.ReadRange(path, 0u, std::span<std::byte>{reinterpret_cast<std::byte*>(out), *out_size});
    if (!read) return false;
    *out_size = *read;
    return true;
}

bool VfsPrefetchFile(void* ctx, cstr path) {
    auto* vfs = static_cast<io::AsyncVFS*>(ctx);
    if (!vfs || !path) return false;
    vfs->ReadAsync(path, [](io::AsyncVFS::ReadResult) {});
    return true;
}

void BindBridgeVfs(HostBridge& bridge, io::AsyncVFS& vfs) noexcept {
    bridge.vfs_provider.context = &vfs;
    bridge.vfs_provider.stat_file = VfsStatFile;
    bridge.vfs_provider.read_file = VfsReadFile;
    bridge.vfs_provider.prefetch_file = VfsPrefetchFile;
}

void ClassifyVfsMount(const Str& path, std::vector<modding::PackMountInput>& planned,
                      std::vector<std::pair<std::shared_ptr<const io::Mount>, Str>>& unmanifested) {
    constexpr usize kMaxManifestBytes = 16u << 20;
    const fs::path fs_path = PathFromUtf8(path);
    std::error_code ec;
    const auto raw =
        fs::is_directory(fs_path, ec) ? platform::MakeDirectoryMount(fs_path) : platform::MakeZipMount(fs_path);
    if (!raw) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine,
                           "failed to mount " + path + ": " + Str{io::VfsErrorName(raw.error())});
        return;
    }
    auto manifest_text = io::ReadText(**raw, "pack.toml", kMaxManifestBytes);
    if (!manifest_text || manifest_text->empty()) {
        manifest_text = io::ReadText(**raw, "mod.toml", kMaxManifestBytes);
    }
    if (manifest_text && !manifest_text->empty()) {
        if (auto parsed = modding::PackPlanner::ParseManifestToml(*manifest_text)) {
            planned.push_back(modding::PackMountInput{std::move(*parsed), *raw});
            return;
        }
    }
    unmanifested.emplace_back(*raw, path);
}

void MountVfsEntries(io::AsyncVFS& vfs, Span<const Str> paths, i32 base_priority) {
    std::vector<modding::PackMountInput> planned;
    std::vector<std::pair<std::shared_ptr<const io::Mount>, Str>> unmanifested;
    for (const Str& path : paths) {
        ClassifyVfsMount(path, planned, unmanifested);
    }
    if (!planned.empty()) {
        const auto mounted = modding::PackPlanner::MountResolved(vfs, planned, modding::SemVer{1, 0, 0}, false);
        if (!mounted) {
            ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "PackPlanner::MountResolved failed for " +
                                                             mounted.error().pack_id + ": " + mounted.error().detail);
            for (usize i = 0u; i < planned.size(); ++i) {
                vfs.AddMount(planned[i].mount, base_priority + static_cast<i32>(i), planned[i].manifest.id);
            }
        }
    }
    for (usize i = 0u; i < unmanifested.size(); ++i) {
        vfs.AddMount(unmanifested[i].first, base_priority + static_cast<i32>(planned.size() + i),
                     unmanifested[i].second);
    }
}

void MountProviders(io::AsyncVFS& vfs, Span<const Str> specs, i32 base_priority) {
    for (usize i = 0u; i < specs.size(); ++i) {
        const StrView spec = specs[i];
        const usize eq = spec.find('=');
        if (eq == StrView::npos || eq == 0u || eq + 1u >= spec.size()) {
            ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "ignoring malformed --provider spec: " + Str{spec});
            continue;
        }
        const StrView lib = spec.substr(0u, eq);
        const StrView src = spec.substr(eq + 1u);
        auto mount = modding::LoadMountProvider(lib, src);
        if (!mount) {
            ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "failed to mount provider " + Str{lib} + ": " + mount.error());
            continue;
        }
        vfs.AddMount(*mount, base_priority + static_cast<i32>(i), Str{"provider:"} + Str{lib});
    }
}

void MountDefaultProvider(io::AsyncVFS& vfs, StrView disc_path, i32 priority) {
#ifdef DEFAULT_PROVIDER_PATH
    constexpr StrView kDefaultProvider = DEFAULT_PROVIDER_PATH;
    if (kDefaultProvider.empty() || disc_path.empty()) return;
    const auto probed = modding::ProbeMountProvider(kDefaultProvider, disc_path);
    if (!probed || !probed->probed) return;
    if (auto mount = modding::LoadMountProvider(kDefaultProvider, disc_path)) {
        vfs.AddMount(*mount, priority, Str{"provider:default"});
    }
#else
    (void)vfs;
    (void)disc_path;
    (void)priority;
#endif
}

constexpr usize kMaxRmlDocBytes = usize{4u} << 20u;

bool ReadVfsTextForRml(void* ctx, StrView path, Str& out) {
    const auto* vfs = static_cast<const io::AsyncVFS*>(ctx);
    if (vfs == nullptr || path.empty()) return false;
    auto text = io::ReadText(vfs->Snapshot(), path, kMaxRmlDocBytes);
    if (!text) return false;
    out = std::move(*text);
    return true;
}

constexpr StrView kDefaultFallbackRmlHud =
    "<rml><head><style>body { width: 100%; height: 100%; } "
    ".hud { position: fixed; top: 8px; left: 8px; width: 220px; height: 28px; "
    "background-color: rgba(16,24,40,180); border-width: 1px; border-color: #6080b0; color: #ffffff; }</style></head>"
    "<body><div class=\"hud\">HUD Ready</div></body></rml>";

[[nodiscard]] constexpr StrView HostBuildCompatToken() noexcept {
#if defined(__clang__)
  #define ENGINE_COMPAT_COMPILER "clang"
#elif defined(__GNUC__)
  #define ENGINE_COMPAT_COMPILER "gcc"
#elif defined(_MSC_VER)
  #define ENGINE_COMPAT_COMPILER "msvc"
#else
  #define ENGINE_COMPAT_COMPILER "unknown"
#endif
#if defined(_LIBCPP_VERSION)
  #define ENGINE_COMPAT_STDLIB "libcxx"
#elif defined(__GLIBCXX__)
  #define ENGINE_COMPAT_STDLIB "libstdcxx"
#elif defined(_MSC_VER)
  #define ENGINE_COMPAT_STDLIB "msvcstl"
#else
  #define ENGINE_COMPAT_STDLIB "unknown"
#endif
    constexpr usize kPointerBytes64Bit = 8u;
    return sizeof(void*) == kPointerBytes64Bit
               ? StrView{"engine-abi1-" ENGINE_COMPAT_COMPILER "-" ENGINE_COMPAT_STDLIB "-64"}
               : StrView{"engine-abi1-" ENGINE_COMPAT_COMPILER "-" ENGINE_COMPAT_STDLIB "-32"};
#undef ENGINE_COMPAT_COMPILER
#undef ENGINE_COMPAT_STDLIB
}

void ValidateAdapterCompatToken(const core::DynLib& adapter) {
    using BuildCompatTokenFn = cstr (*)();
    const auto token_fn = reinterpret_cast<BuildCompatTokenFn>(adapter.Symbol("engine_adapter_build_compat_token"));
    if (token_fn == nullptr) return;
    const cstr adapter_token = token_fn();
    if (adapter_token == nullptr || StrView{adapter_token} != HostBuildCompatToken()) {
        throw std::runtime_error("content adapter build-compatibility token mismatch");
    }
}

void ValidateAdapterContentSchema(const core::DynLib& adapter, u64 schema) {
    if (schema == 0u) {
        throw std::runtime_error("content adapter returned invalid zero GameContent schema");
    }
    using ContentSchemaFn = u64 (*)();
    const auto schema_fn = reinterpret_cast<ContentSchemaFn>(adapter.Symbol("engine_adapter_content_schema"));
    if (schema_fn != nullptr) {
        const u64 expected = schema_fn();
        if (expected == 0u || schema != expected) {
            throw std::runtime_error("content adapter GameContent schema mismatch");
        }
    }
}

} // namespace

struct Client::PcmCapture {
    std::ofstream stream{};
};

constexpr usize kTraceNameMaxBytes = 64u;
constexpr usize kTraceRingCapacity = 2048u;
constexpr usize kMaxTraceProducerLanes = 16u;
constexpr i64 kNanosecondsPerMicrosecond = 1000;
constexpr StrView kDefaultTraceZoneName = "zone";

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
    bridge.quad_capacity = Renderer::QuadCapacity();
    if (options.mods.size() == 1) bridge.mod_path = options.mods.front();
    if (options.mods.size() > 1) m_sim.mod_sources.emplace(ModSources{options.mods});
    constexpr i32 kProviderBasePriority = 50;
    constexpr i32 kPackBasePriority = 100;
    constexpr i32 kModBasePriority = 200;
    constexpr i32 kAssetDirBasePriority = 300;
    if (!options.providers.empty()) {
        MountProviders(m_core.vfs, options.providers, kProviderBasePriority);
    } else if (!options.disc.empty() && !options.standalone) {
        MountDefaultProvider(m_core.vfs, options.disc, kProviderBasePriority);
    }
    MountVfsEntries(m_core.vfs, options.packs, kPackBasePriority);
    MountVfsEntries(m_core.vfs, options.mods, kModBasePriority);
    MountVfsEntries(m_core.vfs, options.asset_dirs, kAssetDirBasePriority);
    BindBridgeVfs(bridge, m_core.vfs);
    m_present.media.BindVideoProvider(bridge, &m_core.vfs);
    core::RuntimePerfConfig perf_cfg =
        options.fluid ? core::RuntimePerfConfig::Fluid(options.present_hz) : core::RuntimePerfConfig{};
    const u64 sdl_ram_mb = client::QuerySystemRamMb();
    const u64 host_ram_mb = sdl_ram_mb > 0u ? sdl_ram_mb : core::ProbeCpuCapabilities().system_ram_mb;
    perf_cfg.ApplySystemRamBudget(host_ram_mb);
    perf_cfg.deterministic_mode = options.offscreen;
    perf_cfg.vanilla_mode = options.vanilla;
    bridge.perf = perf_cfg.Effective();
    {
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
}

void Client::OpenRuntimeModule() {
    const bool shadow_copy =
        m_sim.options.dev_mode || (m_sim.bridge.perf.mod_live_reload && !m_sim.bridge.perf.vanilla_mode);
    if (m_sim.options.standalone || (!m_sim.options.packs.empty() && m_sim.options.disc.empty())) {
        if (!m_sim.host.LoadDynamic(m_sim.options.game, nullptr, shadow_copy))
            throw std::runtime_error("cannot start game module " + m_sim.options.game + ": " +
                                     m_sim.bridge.frame.status_banner);
    } else {
        OpenGame();
    }
}

void Client::OpenStreamAndMedia() {
    const auto& options = m_sim.options;
    const auto* movie = options.offscreen && options.movie.empty() ? "none" : options.movie.c_str();
    const auto* stream = m_sim.playback_stream ? &*m_sim.playback_stream : nullptr;
    const bool pack_mode = !options.packs.empty() && options.disc.empty();
    if (options.standalone && !pack_mode && !stream && options.pcm_out.empty()) return;
    m_session.tick_seconds = ResolveTickSeconds(stream, m_session.tick_seconds);
    OpenPcmCapture(options.pcm_out, stream != nullptr || m_sim.host.IsModuleContract());
    const u32 stream_rate = stream ? stream->sample_rate : 0u;
    if (!m_present.media.Open(*m_adapter, options.disc.c_str(), *movie ? movie : nullptr, &m_sim.bridge.media_names,
                              options.mute_audio, stream_rate, &m_core.vfs, !options.pcm_out.empty()))
        throw std::runtime_error("media initialization failed");
}

void Client::SyncViewportForFrame() noexcept {
    const UVec2 win = m_session.window_size;
    const ViewportPlan vp = m_present.renderer.ResolveViewport(win.x, win.y);
    m_sim.bridge.width = vp.render_extent.x;
    m_sim.bridge.height = vp.render_extent.y;
}

void Client::ApplyRuntimeCliOverrides() {
    const auto& options = m_sim.options;
    Str ignored_reply{};
    if (options.precision == "modern") {
        (void)m_sim.host.ExecDevCommand("precision modern", ignored_reply);
    }
    if (!options.difficulty.empty()) {
        (void)m_sim.host.ExecDevCommand("difficulty " + options.difficulty, ignored_reply);
    }
    if (options.dragon_tier >= 0) {
        (void)m_sim.host.ExecDevCommand("dragon_tier " + std::to_string(options.dragon_tier), ignored_reply);
    }
    if (options.party_limit >= 0) {
        (void)m_sim.host.ExecDevCommand("party_limit " + std::to_string(options.party_limit), ignored_reply);
    }
    if (options.encounter_rate >= 0) {
        (void)m_sim.host.ExecDevCommand("encounter_rate " + std::to_string(options.encounter_rate), ignored_reply);
    }
    if (options.exp_mult >= 0) {
        (void)m_sim.host.ExecDevCommand("exp_mult " + std::to_string(options.exp_mult), ignored_reply);
    }
    if (options.currency_mult >= 0) {
        (void)m_sim.host.ExecDevCommand("currency_mult " + std::to_string(options.currency_mult), ignored_reply);
    }
    if (options.auto_battle) {
        (void)m_sim.host.ExecDevCommand("auto_battle on", ignored_reply);
    }
    if (options.no_autosave) {
        (void)m_sim.host.ExecDevCommand("autosave off", ignored_reply);
    }
    if (!options.vanilla && (options.diorama || options.preset == "diorama")) {
        (void)m_sim.host.ExecDevCommand("diorama on", ignored_reply);
    }
    if (options.reduced_motion) {
        (void)m_sim.host.ExecDevCommand("reduced_motion on", ignored_reply);
    }
    if (options.flash_reduction) {
        (void)m_sim.host.ExecDevCommand("flash_reduction on", ignored_reply);
    }
    if (options.vanilla) {
        (void)m_sim.host.ExecDevCommand("vanilla on", ignored_reply);
    }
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

void Client::RecordFrameTime(std::chrono::steady_clock::time_point start) const {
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

[[nodiscard]] platform::VSyncMode ParseVSyncMode(StrView mode) noexcept {
    if (mode == "off") return platform::VSyncMode::Off;
    if (mode == "on") return platform::VSyncMode::On;
    return platform::VSyncMode::Adaptive;
}

[[nodiscard]] Hd2dPresetId ResolvePostPresetId(const Options& options,
                                               const rhi::DeviceCapabilities& gpu_caps) noexcept {
    if (options.vanilla) return Hd2dPresetId::ClassicCrisp;
    if (options.preset == "classic") return Hd2dPresetId::ClassicCrisp;
    if (options.preset == "balanced") return Hd2dPresetId::Hd2dBalanced;
    if (options.preset == "hd2d") return Hd2dPresetId::Hd2dCinematic;
    if (options.preset == "diorama") return Hd2dPresetId::Diorama;
    if (options.preset == "handheld") return Hd2dPresetId::HandheldLowPower;
    if (options.diorama) return Hd2dPresetId::Diorama;
    return (gpu_caps.is_constrained_backend || gpu_caps.is_software_rasterizer) ? Hd2dPresetId::HandheldLowPower
                                                                                : Hd2dPresetId::Hd2dBalanced;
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
    OpenRuntimeModule();
    ApplyRuntimeCliOverrides();
    if (!m_present.window.Initialize(
            {DEFAULT_WINDOW_TITLE, m_session.window_size.x, m_session.window_size.y, false, options.fullscreen}))
        throw std::runtime_error("window creation failed");
    m_present.window.SetVSyncMode(ParseVSyncMode(options.vsync));
    LoadInputBindings();
    rhi::Device::ConfigureDevicePreferences(options.renderer, options.gpu_debug);
    const Str shader_cache_dir = PathToUtf8(PathFromUtf8(options.profile) / "shader_cache");
    if (!m_present.renderer.Open(options.offscreen ? nullptr : m_present.window.NativeWindow(),
                                 options.font.empty() ? nullptr : options.font.c_str(), options.filter,
                                 options.shader_dir.empty() ? nullptr : options.shader_dir.c_str(), &m_core.jobs,
                                 shader_cache_dir.c_str()))
        throw std::runtime_error("graphics initialization failed");
    m_present.renderer.SetDisplayConfig(options.display);
    bridge.track_retired_meshes = true;
    SyncViewportForFrame();
    const rhi::DeviceCapabilities gpu_caps = m_present.renderer.Caps();
    {
        core::RuntimeCapabilities rt_caps{};
        rt_caps.cpu = core::ProbeCpuCapabilities();
        if (rt_caps.cpu.system_ram_mb == 0u) rt_caps.cpu.system_ram_mb = client::QuerySystemRamMb();
        rt_caps.gpu.driver_name = Str{m_present.renderer.DriverName()};
        rt_caps.gpu.api_major = gpu_caps.vulkan_api_major;
        rt_caps.gpu.api_minor = gpu_caps.vulkan_api_minor;
        rt_caps.gpu.supports_spirv =
            (gpu_caps.supported_shader_formats & rhi::DeviceCapabilities::kShaderFormatSpirv) != 0u;
        rt_caps.gpu.supports_dxil =
            (gpu_caps.supported_shader_formats & rhi::DeviceCapabilities::kShaderFormatDxil) != 0u;
        rt_caps.gpu.supports_msl =
            (gpu_caps.supported_shader_formats & rhi::DeviceCapabilities::kShaderFormatMsl) != 0u;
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
#if defined(ENGINE_HAS_AV1)
        rt_caps.has_av1_decoder = true;
#endif
        ENGINE_LOG_CH_INFO(core::LogChannel::Engine, rt_caps.FormatSummary());
    }
    const Hd2dPresetId post_preset = ResolvePostPresetId(options, gpu_caps);
    Hd2dPostConfig post_cfg = MakeHd2dPostPreset(post_preset);
    post_cfg.diorama_details = !options.vanilla && (post_cfg.diorama_details || options.diorama);
    post_cfg.reduced_motion = options.reduced_motion;
    post_cfg.flash_reduction = options.flash_reduction;
    m_services.post_config = ResolveEffectivePostConfig(post_cfg, gpu_caps);
    OpenRmlOverlay();
    OpenStreamAndMedia();
}

void Client::OpenRmlOverlay() {
    const auto& options = m_sim.options;
    if ((options.ui_backend != "rml" && options.ui_rml.empty()) || !RmlUiHost::IsAvailable()) return;
    m_present.rml_ui.SetFileLoader(RmlFileLoader{.ctx = &m_core.vfs, .read = &ReadVfsTextForRml});
    if (!m_present.rml_ui.Initialize(static_cast<i32>(m_session.window_size.x),
                                     static_cast<i32>(m_session.window_size.y), "client_hud")) {
        return;
    }
    m_present.rml_viewport = m_session.window_size;
    if (!options.ui_rml.empty()) {
        if (m_present.rml_ui.LoadDocument(options.ui_rml)) return;
        Str markup;
        std::ifstream rml_file(PathFromUtf8(options.ui_rml), std::ios::binary);
        if (rml_file.good()) {
            markup.assign((std::istreambuf_iterator<char>(rml_file)), std::istreambuf_iterator<char>());
        } else if (auto vfs_text = io::ReadText(m_core.vfs.Snapshot(), options.ui_rml, kMaxRmlDocBytes)) {
            markup = std::move(*vfs_text);
        }
        if (!markup.empty()) (void)m_present.rml_ui.LoadDocumentFromMemory(markup);
        return;
    }
    if (m_present.rml_ui.LoadDocument("ui/screens/field_hud.rml")) return;
    if (m_present.rml_ui.LoadDocument("ui/screens/settings_and_mods.rml")) return;
    (void)m_present.rml_ui.LoadDocumentFromMemory(kDefaultFallbackRmlHud);
}

void Client::OpenGame() {
    const auto& options = m_sim.options;
    auto& bridge = m_sim.bridge;
    if (options.disc.empty()) throw std::runtime_error("game disc is required");
    Str resolved_adapter = core::ResolveModulePath(options.adapter);
    if (resolved_adapter.empty()) resolved_adapter = options.adapter;
    auto adapter_lib = std::make_shared<core::DynLib>();
    if (!adapter_lib->Open(resolved_adapter)) {
        throw std::runtime_error("cannot open content adapter " + options.adapter);
    }
    ValidateAdapterCompatToken(*adapter_lib);
    using LoadContentC11 =
        bool (*)(cstr, const cstr*, usize, u64*, const void**, void**, void (**)(void*), char*, usize);
    const auto load_c11 = reinterpret_cast<LoadContentC11>(adapter_lib->Symbol("engine_adapter_load_content"));
    if (!load_c11) throw std::runtime_error("content adapter does not export engine_adapter_load_content");
    std::vector<cstr> mod_ptrs;
    if (!options.vanilla) {
        mod_ptrs.reserve(options.mods.size());
        for (const auto& m : options.mods) mod_ptrs.push_back(m.c_str());
    }
    u64 schema = 0u;
    const void* raw_data = nullptr;
    void* raw_handle = nullptr;
    void (*release_fn)(void*) = nullptr;
    constexpr usize kErrorBufBytes = 512u;
    char err_buf[kErrorBufBytes]{};
    if (!load_c11(options.disc.c_str(), mod_ptrs.empty() ? nullptr : mod_ptrs.data(), mod_ptrs.size(), &schema,
                  &raw_data, &raw_handle, &release_fn, err_buf, sizeof(err_buf))) {
        throw std::runtime_error("cannot load disc content: " + Str{err_buf});
    }
    if (raw_data == nullptr || raw_handle == nullptr || release_fn == nullptr || schema == 0u) {
        if (release_fn != nullptr && raw_handle != nullptr) release_fn(raw_handle);
        throw std::runtime_error("content adapter returned incomplete GameContent payload or schema");
    }
    try {
        ValidateAdapterContentSchema(*adapter_lib, schema);
    } catch (...) {
        release_fn(raw_handle);
        throw;
    }
    bridge.content.schema = schema;
    // Pin the importer DSO alive through the final area callback and library-owned release.
    bridge.content.data = std::shared_ptr<const void>(
        raw_data, [adapter_pin = adapter_lib, raw_handle, release_fn](const void*) noexcept {
            release_fn(raw_handle);
            (void)adapter_pin;
        });
    m_adapter = std::move(adapter_lib);
    const bool shadow_copy = options.dev_mode || (bridge.perf.mod_live_reload && !bridge.perf.vanilla_mode);
    if (!m_sim.host.LoadDynamic(options.game, nullptr, shadow_copy))
        throw std::runtime_error("cannot start game: " + bridge.frame.status_banner);
}

void Client::Report(StrView reason) const {
    const auto& options = m_sim.options;
    const auto& bridge = m_sim.bridge;
    core::CrashReportInput data;
    data.app_name = PathToUtf8(PathFromUtf8(options.game).stem());
    data.reason = reason;
    data.summary_title = bridge.frame.active_mode;
    data.raw_log = bridge.frame.status_banner;
    data.private_roots = {options.profile};
    const auto result = core::CreateCrashBundle(PathToUtf8(PathFromUtf8(options.profile) / "reports"), data);
    if (!result) throw std::runtime_error(result.error());
    std::cerr << "Diagnostic bundle " << result->share_zip_path << '\n';
}

void Client::Screenshot() const try {
    const auto& options = m_sim.options;
    const auto& bridge = m_sim.bridge;
    const auto folder = PathFromUtf8(options.profile) / "screenshots";
    fs::create_directories(folder);
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
    const auto path = PathToUtf8(folder / (std::to_string(stamp) + ".png"));
    // Keep the native image free of borders and host overlays. Vector scenes
    // use the offscreen pipeline so swapchain format never affects readback.
    const auto& frame = bridge.frame;
    if (frame.images.size() == 1 && frame.triangles.empty() && frame.quads.empty()) {
        const auto& image = frame.images.front();
        const auto bytes = image.view.empty() ? ByteSpan{image.rgba} : image.view;
        std::vector<byte> pixels(bytes.begin(), bytes.end());
        if (!SavePngRgba8(path.c_str(), image.width, image.height, pixels))
            throw std::runtime_error("native PNG write failed");
    } else {
        Renderer capture;
        if (!capture.Open(nullptr, options.font.empty() ? nullptr : options.font.c_str(), options.filter))
            throw std::runtime_error("scene PNG write failed");
        capture.SetDisplayConfig(options.display);
        if (!capture.Draw(frame, m_session.window_size.x, m_session.window_size.y, path.c_str(), &bridge))
            throw std::runtime_error("scene PNG write failed");
    }
    std::cerr << "Screenshot saved to " << path << '\n';
} catch (const std::exception& e) {
    std::cerr << "Screenshot failed: " << e.what() << '\n';
}

void Client::PrintFrame() const {
    const auto& f = m_sim.bridge.frame;
    auto banner = f.status_banner;
    for (auto& ch : banner)
        if (ch <= ' ') ch = '_';
    std::cout << std::setprecision(kFramePrintPrecision) << "FRAME mode=" << f.active_mode
              << " area=" << (f.location.empty() ? "-" : f.location) << " x=" << f.position.x << " z=" << f.position.z;
    for (const auto& [name, value] : f.counters) std::cout << ' ' << name << '=' << value;
    std::cout << " saves=" << f.save_count << " editing=" << f.menu_editing << " xruns=" << m_present.media.XrunCount()
              << " audio=" << m_present.media.RenderedFrames() << " audible=" << m_present.media.AudibleFrames()
              << " playing_movie=" << m_present.media.PlayingMovie() << " movie=" << m_present.media.MovieFrames()
              << " active_media=" << m_present.media.ActiveSelection() << " score=" << f.background_music.value_or(0)
              << " cues=" << m_present.media.LastTriggerCount() << " reloads=" << f.reload_count
              << " generation=" << m_sim.host.ReloadGeneration() << " share=" << m_session.shares;
    std::cout << " banner=" << banner << '\n' << std::flush;
}

void Client::Close() {
    CloseTelemetry();
    m_present.rml_ui.Shutdown();
    m_present.media.Shutdown();
    m_sim.host.Unload();
    m_sim.bridge.content = {};
}

} // namespace client
