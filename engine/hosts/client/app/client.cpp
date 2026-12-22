#include "client.hpp"

#include <engine/base/crash_report.hpp>
#include <engine/base/log.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/base/perf_config.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace client {

using namespace core;
using namespace sim;

namespace {

using core::path_from_utf8;
using core::path_to_utf8;
namespace fs = std::filesystem;

constexpr f32 kVisualWarningTtlSec = 4.0f;
constexpr u8 kVisualWarningPriority = 2u;

f64 resolve_tick_seconds(const PlaybackStream* stream, f64 fallback) {
    if (!stream) return fallback;
    if (!std::isfinite(stream->tick_rate) || stream->tick_rate < 1 || stream->tick_rate > 1000)
        throw std::runtime_error("invalid stream tick rate");
    return 1.0 / stream->tick_rate;
}

void open_pcm_capture(const Str& pcm_out, bool has_stream, std::ofstream& pcm) {
    if (pcm_out.empty()) return;
    if (!has_stream) throw std::invalid_argument("this game does not supply continuous PCM");
    pcm.open(path_from_utf8(pcm_out), std::ios::binary | std::ios::noreplace);
    if (!pcm) throw std::runtime_error("cannot create new PCM capture");
}

} // namespace

Client::Client(const Options& opts) : sim_(opts, core_) {}

void Client::configure_cleanroom_services() {
    using core::operator""_id;
    services_.visuals.set_warning_callback([this](StrView msg) {
        (void)services_.notifications.push({NotificationSeverity::Warning, "visual.fallback"_id, "Visual Fallback", msg,
                                            kVisualWarningTtlSec, kVisualWarningPriority, true});
    });
    services_.overlay_ui = std::make_shared<NativeOverlayBackend>();
    services_.rml_ui = std::make_shared<RmlUiBackend>();
    services_.ui_backend = services_.overlay_ui;
}

void Client::configure_bridge_and_perf() {
    auto& bridge = sim_.bridge;
    const auto& options = sim_.options;
    auto& world = sim_.world;
    bridge.width = options.size.x;
    bridge.height = options.size.y;
    bridge.profile_dir = options.profile;
    bridge.quad_capacity = Renderer::quad_capacity();
    if (options.mods.size() == 1) bridge.mod_path = options.mods.front();
    if (options.mods.size() > 1) world.registry().ctx().emplace<ModSources>(ModSources{options.mods});
    if (!options.mods.empty()) {
        overlays_.mod_overlay.load_profile(options.profile);
        world.registry().ctx().emplace<ModStateSnapshot>(overlays_.mod_overlay.initial_state());
    }
    core::RuntimePerfConfig perf_cfg =
        options.fluid ? core::RuntimePerfConfig::fluid(options.present_hz) : core::RuntimePerfConfig{};
    perf_cfg.apply_system_ram_budget(client::query_system_ram_mb());
    perf_cfg.deterministic_mode = options.offscreen;
    perf_cfg.vanilla_mode = options.vanilla;
    bridge.perf = perf_cfg.effective();
    if ((bridge.perf.mod_live_reload && !bridge.perf.vanilla_mode) || options.dev_mode) {
        for (const auto& path : options.mods) {
            auto watcher = client::make_polling_file_watcher(100u);
            if (watcher->watch_directory(path)) overlays_.mod_watchers.push_back(std::move(watcher));
        }
    }
    if (options.dev_mode) {
        DevOverlayContext ctx{};
        ctx.world = &world;
        ctx.assets = &core_.assets;
        ctx.host = &sim_.host;
        ctx.renderer = &present_.renderer;
        ctx.game_path = options.game;
        ctx.shader_dir = options.shader_dir;
        ctx.paused = &session_.paused;
        ctx.request_quit = &bridge.request_quit;
        ctx.before_game_reload = [this] {
            reclaim_overlays();
            overlays_.mod_overlay.invalidate();
            sim_.late_input.clear();
        };
        ctx.trigger_mod_reload = [this] { session_.dev_mod_reload_pending = true; };
        ctx.request_step_frames = [this](u32 count) { session_.pending_dev_steps = count; };
        overlays_.dev_overlay.initialize(std::move(ctx), options.asset_dirs, options.shader_dir);
    }
}

void Client::open_runtime_module() {
    if (sim_.options.standalone) {
        if (!sim_.host.load_dynamic(sim_.options.game))
            throw std::runtime_error("cannot start game module " + sim_.options.game + ": " +
                                     sim_.bridge.frame.status_banner);
    } else if (sim_.options.core.empty()) {
        open_game();
    }
}

void Client::open_stream_and_media() {
    const auto& options = sim_.options;
    const auto* movie = options.offscreen && options.movie.empty() ? "none" : options.movie.c_str();
    const auto* stream = sim_.world.registry().ctx().find<PlaybackStream>();
    if (options.standalone && !stream && options.pcm_out.empty()) return;
    session_.tick_seconds = resolve_tick_seconds(stream, session_.tick_seconds);
    open_pcm_capture(options.pcm_out, stream != nullptr, session_.pcm);
    const u32 stream_rate = stream ? stream->sample_rate : 0u;
    if (!present_.media.open(adapter, options.disc.c_str(), *movie ? movie : nullptr, &sim_.bridge.media_names,
                             options.mute_audio, stream_rate))
        throw std::runtime_error("media initialization failed");
}

void Client::open() {
    const auto& options = sim_.options;
    auto& bridge = sim_.bridge;
    if (options.capture_only && !options.offscreen)
        throw std::invalid_argument("capture-only mode requires offscreen commands");
    fs::create_directories(path_from_utf8(options.profile));
    configure_cleanroom_services();
    configure_bridge_and_perf();
    if (!options.pcm_out.empty() && (!options.offscreen || !options.core.empty()))
        throw std::invalid_argument("stream capture requires an offscreen game module");
    open_runtime_module();
    if (!present_.window.initialize({DEFAULT_WINDOW_TITLE, bridge.width, bridge.height, false, options.fullscreen}))
        throw std::runtime_error("window creation failed");
    load_input_bindings();
    if (!present_.renderer.open(options.offscreen ? nullptr : present_.window.native_window(),
                                options.font.empty() ? nullptr : options.font.c_str(), options.filter,
                                options.shader_dir.empty() ? nullptr : options.shader_dir.c_str(), &core_.jobs))
        throw std::runtime_error("graphics initialization failed");
    if (!options.core.empty()) {
        present_.retro.emplace().open(options.core, options.disc, options.profile);
        return;
    }
    open_stream_and_media();
}

void Client::open_game() {
    const auto& options = sim_.options;
    auto& bridge = sim_.bridge;
    if (options.disc.empty()) throw std::runtime_error("game disc is required");
    Str resolved_adapter = core::resolve_module_path(options.adapter);
    if (resolved_adapter.empty()) resolved_adapter = options.adapter;
    if (!adapter.open(resolved_adapter)) throw std::runtime_error("cannot open content adapter " + options.adapter);
    const auto load = reinterpret_cast<LoadContent>(adapter.symbol("engine_load_content"));
    const auto modded = options.vanilla || options.mods.empty()
                            ? nullptr
                            : reinterpret_cast<LoadContentWithMods>(adapter.symbol("engine_load_content_with_mods"));
    Str error;
    const bool loaded = modded ? modded(options.disc.c_str(), options.mods, &bridge.content, &error)
                               : load && load(options.disc.c_str(), &bridge.content, &error);
    if (!loaded) throw std::runtime_error("cannot load disc content: " + error);
    if (!sim_.host.load_dynamic(options.game))
        throw std::runtime_error("cannot start game: " + bridge.frame.status_banner);
}

void Client::report(StrView reason) const {
    const auto& options = sim_.options;
    const auto& bridge = sim_.bridge;
    core::CrashReportInput data;
    data.app_name = path_to_utf8(path_from_utf8(options.game).stem());
    data.reason = reason;
    data.summary_title = bridge.frame.active_mode;
    data.raw_log = bridge.frame.status_banner;
    data.private_roots = {options.profile};
    const auto result = core::create_crash_bundle(path_to_utf8(path_from_utf8(options.profile) / "reports"), data);
    if (!result) throw std::runtime_error(result.error());
    std::cerr << "Diagnostic bundle " << result->share_zip_path << '\n';
}

void Client::screenshot() const try {
    const auto& options = sim_.options;
    const auto& bridge = sim_.bridge;
    const auto folder = path_from_utf8(options.profile) / "screenshots";
    fs::create_directories(folder);
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
    const auto path = path_to_utf8(folder / (std::to_string(stamp) + ".png"));
    // Keep the native image free of borders and host overlays. Vector scenes
    // use the offscreen pipeline so swapchain format never affects readback.
    const auto& frame = bridge.frame;
    if (frame.images.size() == 1 && frame.triangles.empty() && frame.quads.empty()) {
        const auto& image = frame.images.front();
        const auto bytes = image.view.empty() ? ByteSpan{image.rgba} : image.view;
        std::vector<byte> pixels(bytes.begin(), bytes.end());
        if (!save_png_rgba8(path.c_str(), image.width, image.height, pixels))
            throw std::runtime_error("native PNG write failed");
    } else {
        Renderer capture;
        if (!capture.open(nullptr, options.font.empty() ? nullptr : options.font.c_str(), options.filter) ||
            !capture.draw(frame, bridge.width, bridge.height, path.c_str()))
            throw std::runtime_error("scene PNG write failed");
    }
    std::cerr << "Screenshot saved to " << path << '\n';
} catch (const std::exception& e) {
    std::cerr << "Screenshot failed: " << e.what() << '\n';
}

void Client::print_frame() const {
    const auto& f = sim_.bridge.frame;
    auto banner = f.status_banner;
    for (auto& ch : banner)
        if (ch <= ' ') ch = '_';
    std::cout << std::setprecision(9) << "FRAME mode=" << f.active_mode
              << " area=" << (f.location.empty() ? "-" : f.location) << " x=" << f.position.x << " z=" << f.position.z;
    for (const auto& [name, value] : f.counters) std::cout << ' ' << name << '=' << value;
    std::cout << " saves=" << f.save_count << " editing=" << f.menu_editing
              << " xruns=" << (present_.retro ? present_.retro->xrun_count() : present_.media.xrun_count())
              << " audio=" << (present_.retro ? present_.retro->rendered_frames() : present_.media.rendered_frames())
              << " audible=" << (present_.retro ? present_.retro->audible_frames() : present_.media.audible_frames())
              << " playing_movie=" << present_.media.playing_movie() << " movie=" << present_.media.movie_frames()
              << " active_media=" << present_.media.active_selection() << " score=" << f.background_music.value_or(0)
              << " cues=" << f.audio_triggers.size() << " reloads=" << f.reload_count
              << " generation=" << sim_.host.reload_generation() << " share=" << session_.shares;
    if (sim_.options.dev_mode) std::cout << " dev_reloads=" << overlays_.dev_overlay.total_reloads();
    std::cout << " banner=" << banner << '\n' << std::flush;
}

void Client::close() {
    reclaim_overlays();
    if (core_.vfs_dev_overlay.active()) (void)core_.vfs_dev_overlay.detach(core_.dev_vfs);
    overlays_.dev_overlay.shutdown();
    services_.ui_backend.reset();
    services_.rml_ui.reset();
    services_.overlay_ui.reset();
    sim_.host.unload();
    if (auto* saved = sim_.world.registry().ctx().find<ModStateSnapshot>();
        saved && !overlays_.mod_overlay.save_blobs(saved->saves))
        throw std::runtime_error("Could not save mod data. Check the profile and concurrent edits.");
}

} // namespace client
