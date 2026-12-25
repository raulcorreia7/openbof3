#include "client.hpp"

#include <engine/core/crash_report.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/fs/directory_mount.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/perf_config.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/zip/zip_file_mount.hpp>
#include <engine/modding/pack_planner.hpp>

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

constexpr f32 kVisualWarningTtlSec = 4.0f;
constexpr u8 kVisualWarningPriority = 2u;
constexpr f64 kMaxStreamTickRateHz = 1000.0;
constexpr u64 kModWatcherDebounceMs = 100u;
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

void AttachModWatchers(const Options& options, const HostBridge& bridge,
                       std::vector<std::unique_ptr<io::IFileWatcher>>& watchers) {
    if ((!bridge.perf.mod_live_reload || bridge.perf.vanilla_mode) && !options.dev_mode) return;
    for (const auto& path : options.mods) {
        if (auto watcher = client::OpenDirectoryWatcher(path, kModWatcherDebounceMs)) {
            watchers.push_back(std::move(watcher));
        }
    }
}

void MountVfsEntries(io::AsyncVFS& vfs, Span<const Str> paths, i32 base_priority) {
    std::vector<modding::PackMountInput> planned;
    std::vector<std::pair<std::shared_ptr<const io::Mount>, Str>> unmanifested;
    constexpr usize kMaxManifestBytes = 16u << 20;

    for (const Str& path : paths) {
        const fs::path fs_path = PathFromUtf8(path);
        std::error_code ec;
        const bool is_dir = fs::is_directory(fs_path, ec);
        const auto raw = is_dir ? platform::MakeDirectoryMount(fs_path) : platform::MakeZipMount(fs_path);
        if (!raw) {
            ENGINE_LOG_CH_WARN(core::LogChannel::Engine,
                               "failed to mount " + path + ": " + Str{io::VfsErrorName(raw.error())});
            continue;
        }
        auto manifest_text = io::ReadText(**raw, "pack.toml", kMaxManifestBytes);
        if (!manifest_text || manifest_text->empty()) {
            manifest_text = io::ReadText(**raw, "mod.toml", kMaxManifestBytes);
        }
        if (manifest_text && !manifest_text->empty()) {
            if (auto parsed = modding::PackPlanner::ParseManifestToml(*manifest_text)) {
                planned.push_back(modding::PackMountInput{std::move(*parsed), *raw});
                continue;
            }
        }
        unmanifested.emplace_back(*raw, path);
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

} // namespace

struct Client::PcmCapture {
    std::ofstream stream{};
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

void Client::ConfigureCleanroomServices() {
    using core::operator""_id;
    m_services.visuals.SetWarningCallback([this](StrView msg) {
        (void)m_services.notifications.Push({NotificationSeverity::Warning, "visual.fallback"_id, "Visual Fallback",
                                             msg, kVisualWarningTtlSec, kVisualWarningPriority, true});
    });
    m_services.nextgen.BindExternalServices(&m_services.visuals, &m_services.feedback);
    m_services.nextgen.SetRumbleCallback([this](const NextGenRumbleEvent& evt) {
        m_present.window.Rumble(evt.low_frequency, evt.high_frequency, evt.duration_ms);
    });
    m_services.overlay_ui = std::make_shared<NativeOverlayBackend>();
    m_services.rml_ui = std::make_shared<RmlUiBackend>();
    m_services.ui_backend = m_sim.options.ui_backend == "rml"
                                ? std::static_pointer_cast<IUIBackend>(m_services.rml_ui)
                                : std::static_pointer_cast<IUIBackend>(m_services.overlay_ui);
}

void Client::ConfigureBridgeAndPerf() {
    auto& bridge = m_sim.bridge;
    const auto& options = m_sim.options;
    auto& world = m_sim.world;
    m_session.window_size = options.size;
    bridge.width = options.size.x;
    bridge.height = options.size.y;
    bridge.profile_dir = options.profile;
    bridge.quad_capacity = Renderer::QuadCapacity();
    if (options.mods.size() == 1) bridge.mod_path = options.mods.front();
    if (options.mods.size() > 1) world.Registry().ctx().emplace<ModSources>(ModSources{options.mods});
    constexpr i32 kPackBasePriority = 100;
    constexpr i32 kModBasePriority = 200;
    constexpr i32 kAssetDirBasePriority = 300;
    MountVfsEntries(m_core.vfs, options.packs, kPackBasePriority);
    MountVfsEntries(m_core.vfs, options.mods, kModBasePriority);
    MountVfsEntries(m_core.vfs, options.asset_dirs, kAssetDirBasePriority);
    BindBridgeVfs(bridge, m_core.vfs);
    m_present.media.BindVideoProvider(bridge, &m_core.vfs);
    if (!options.mods.empty()) {
        m_overlays.mod_overlay.LoadProfile(options.profile);
        world.Registry().ctx().emplace<ModStateSnapshot>(m_overlays.mod_overlay.InitialState());
    }
    core::RuntimePerfConfig perf_cfg =
        options.fluid ? core::RuntimePerfConfig::Fluid(options.present_hz) : core::RuntimePerfConfig{};
    perf_cfg.ApplySystemRamBudget(client::QuerySystemRamMb());
    perf_cfg.deterministic_mode = options.offscreen;
    perf_cfg.vanilla_mode = options.vanilla;
    bridge.perf = perf_cfg.Effective();
    {
        using core::operator""_id;
        bridge.reload_options.emplace_back("precision"_id, options.precision == "modern" ? 1 : 0);
    }
    AttachModWatchers(options, bridge, m_overlays.mod_watchers);
    if (options.dev_mode) {
        DevOverlayContext ctx{};
        ctx.world = &world;
        ctx.assets = &m_core.assets;
        ctx.host = &m_sim.host;
        ctx.renderer = &m_present.renderer;
        ctx.game_path = options.game;
        ctx.shader_dir = options.shader_dir;
        ctx.paused = &m_session.paused;
        ctx.request_quit = &bridge.request_quit;
        ctx.before_game_reload = [this] {
            ReclaimOverlays();
            m_overlays.mod_overlay.Invalidate();
            m_sim.late_input.clear();
        };
        ctx.trigger_mod_reload = [this] { m_session.dev_mod_reload_pending = true; };
        ctx.request_step_frames = [this](u32 count) { m_session.pending_dev_steps = count; };
        m_overlays.dev_overlay.Initialize(std::move(ctx), options.asset_dirs, options.shader_dir);
    }
    if (options.editor) {
        m_overlays.editor_workspace.SetOpen(true);
    }
    if (!options.compare_golden.empty()) {
        m_overlays.editor_workspace.SetGoldenDiffOverlay(true);
        std::ifstream in(PathFromUtf8(options.compare_golden), std::ios::binary | std::ios::ate);
        if (in) {
            const auto sz = in.tellg();
            if (sz > 0) {
                std::vector<byte> raw(static_cast<usize>(sz));
                in.seekg(0, std::ios::beg);
                if (in.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()))) {
                    if (auto decoded = core::DecodeImage(raw)) {
                        m_overlays.golden_rgba = std::move(decoded->rgba8);
                        m_overlays.golden_w = decoded->width;
                        m_overlays.golden_h = decoded->height;
                    }
                }
            }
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
    const auto* stream = m_sim.world.Registry().ctx().find<PlaybackStream>();
    const bool pack_mode = !options.packs.empty() && options.disc.empty();
    if (options.standalone && !pack_mode && !stream && options.pcm_out.empty()) return;
    m_session.tick_seconds = ResolveTickSeconds(stream, m_session.tick_seconds);
    OpenPcmCapture(options.pcm_out, stream != nullptr || m_sim.host.IsModuleContract());
    const u32 stream_rate = stream ? stream->sample_rate : 0u;
    if (!m_present.media.Open(m_adapter, options.disc.c_str(), *movie ? movie : nullptr, &m_sim.bridge.media_names,
                              options.mute_audio, stream_rate, &m_core.vfs, !options.pcm_out.empty()))
        throw std::runtime_error("media initialization failed");
}

void Client::SyncViewportForFrame() noexcept {
    const UVec2 win = m_session.window_size;
    const ViewportPlan vp = m_present.renderer.ResolveViewport(win.x, win.y);
    m_sim.bridge.width = vp.render_extent.x;
    m_sim.bridge.height = vp.render_extent.y;
}

void Client::Open() {
    const auto& options = m_sim.options;
    auto& bridge = m_sim.bridge;
    if (options.capture_only && !options.offscreen)
        throw std::invalid_argument("capture-only mode requires offscreen commands");
    fs::create_directories(PathFromUtf8(options.profile));
    ConfigureCleanroomServices();
    ConfigureBridgeAndPerf();
    if (!options.pcm_out.empty() && !options.offscreen)
        throw std::invalid_argument("stream capture requires an offscreen game module");
    OpenRuntimeModule();
    if (!m_present.window.Initialize(
            {DEFAULT_WINDOW_TITLE, m_session.window_size.x, m_session.window_size.y, false, options.fullscreen}))
        throw std::runtime_error("window creation failed");
    LoadInputBindings();
    const Str shader_cache_dir = PathToUtf8(PathFromUtf8(options.profile) / "shader_cache");
    if (!m_present.renderer.Open(options.offscreen ? nullptr : m_present.window.NativeWindow(),
                                 options.font.empty() ? nullptr : options.font.c_str(), options.filter,
                                 options.shader_dir.empty() ? nullptr : options.shader_dir.c_str(), &m_core.jobs,
                                 shader_cache_dir.c_str()))
        throw std::runtime_error("graphics initialization failed");
    m_present.renderer.SetDisplayConfig(options.display);
    bridge.track_retired_meshes = true;
    SyncViewportForFrame();
    NextGenConfig ng_cfg{};
    ng_cfg.caps = m_present.renderer.Caps();
    ng_cfg.viewport_width = bridge.width;
    ng_cfg.viewport_height = bridge.height;
    ng_cfg.post_preset = options.vanilla ? Hd2dPresetId::ClassicCrisp : Hd2dPresetId::Hd2dBalanced;
    // Start lean: heavy optional sims stay null (0 bytes) until enabled by scene, area, or mod.
    ng_cfg.subsystem_mask = options.vanilla ? kNextGenSubsystemsNone : kNextGenSubsystemsLean;
    m_services.nextgen.Configure(ng_cfg);
    OpenStreamAndMedia();
}

void Client::OpenGame() {
    const auto& options = m_sim.options;
    auto& bridge = m_sim.bridge;
    if (options.disc.empty()) throw std::runtime_error("game disc is required");
    Str resolved_adapter = core::ResolveModulePath(options.adapter);
    if (resolved_adapter.empty()) resolved_adapter = options.adapter;
    if (!m_adapter.Open(resolved_adapter)) throw std::runtime_error("cannot open content adapter " + options.adapter);
    using LoadContentC11 =
        bool (*)(cstr, const cstr*, usize, u64*, const void**, void**, void (**)(void*), char*, usize);
    const auto load_c11 = reinterpret_cast<LoadContentC11>(m_adapter.Symbol("engine_adapter_load_content"));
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
    bridge.content.schema = schema;
    bridge.content.data = std::shared_ptr<const void>(raw_data, [raw_handle, release_fn](const void*) {
        if (release_fn && raw_handle) release_fn(raw_handle);
    });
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
    if (m_sim.options.dev_mode) std::cout << " dev_reloads=" << m_overlays.dev_overlay.TotalReloads();
    std::cout << " banner=" << banner << '\n' << std::flush;
}

void Client::Close() {
    m_present.media.Shutdown();
    ReclaimOverlays();
    m_services.nextgen.SetRumbleCallback({});
    if (m_core.vfs_dev_overlay.Active()) (void)m_core.vfs_dev_overlay.Detach(m_core.dev_vfs);
    m_overlays.dev_overlay.Shutdown();
    m_services.ui_backend.reset();
    m_services.rml_ui.reset();
    m_services.overlay_ui.reset();
    m_sim.host.Unload();
    if (auto* saved = m_sim.world.Registry().ctx().find<ModStateSnapshot>();
        saved && !m_overlays.mod_overlay.SaveBlobs(saved->saves))
        throw std::runtime_error("Could not save mod data. Check the profile and concurrent edits.");
}

} // namespace client
