#include "client.hpp"

#include <engine/core/crash_report.hpp>
#include <engine/core/log.hpp>
#include <engine/core/perf_config.hpp>
#include <engine/core/profile.hpp>
#include <foundation/host/files.hpp>
#include <foundation/paths/utf8.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace engine::client::app {

using namespace engine::types;
using namespace engine::sim;

namespace {

using foundation::paths::path_from_utf8;
using foundation::paths::path_to_utf8;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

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

std::chrono::nanoseconds compute_frame_period(const Opt<Retro>& retro, f64 tick_seconds) {
    if (!retro) return std::chrono::nanoseconds{std::llround(1e9 * tick_seconds)};
    const auto rate = retro->fps();
    if (!std::isfinite(rate) || rate < 1 || rate > 1000) throw std::runtime_error("invalid core frame rate");
    return std::chrono::nanoseconds{std::llround(1e9 / rate)};
}

bool should_present_frame(bool capture_only, bool offscreen, bool has_retro, bool last, const Str& capture) noexcept {
    if (capture_only) return last && !capture.empty();
    return last || (offscreen && !has_retro);
}

} // namespace

Client::Client(const Options& opts)
    : options(opts), bridge(world.registry().ctx().emplace<HostBridge>()), host(world, &jobs, &assets, nullptr, &rng) {}

void Client::configure_bridge_and_perf() {
    bridge.width = options.size.x;
    bridge.height = options.size.y;
    bridge.profile_dir = options.profile;
    bridge.quad_capacity = Renderer::quad_capacity();
    if (options.mods.size() == 1) bridge.mod_path = options.mods.front();
    if (options.mods.size() > 1) world.registry().ctx().emplace<ModSources>(ModSources{options.mods});
    if (!options.mods.empty()) {
        mod_overlay.load_profile(options.profile);
        world.registry().ctx().emplace<ModStateSnapshot>(mod_overlay.initial_state());
    }
    engine::core::RuntimePerfConfig perf_cfg =
        options.fluid ? engine::core::RuntimePerfConfig::fluid(options.present_hz) : engine::core::RuntimePerfConfig{};
    perf_cfg.apply_system_ram_budget(engine::client::query_system_ram_mb());
    perf_cfg.deterministic_mode = options.offscreen;
    perf_cfg.vanilla_mode = options.vanilla;
    bridge.perf = perf_cfg.effective();
    if ((bridge.perf.mod_live_reload && !bridge.perf.vanilla_mode) || options.dev_mode) {
        for (const auto& path : options.mods) {
            auto watcher = engine::client::make_polling_file_watcher(100u);
            if (watcher->watch_directory(path)) mod_watchers.push_back(std::move(watcher));
        }
    }
    if (options.dev_mode) {
        DevOverlayContext ctx{};
        ctx.world = &world;
        ctx.assets = &assets;
        ctx.host = &host;
        ctx.renderer = &renderer;
        ctx.game_path = options.game;
        ctx.shader_dir = options.shader_dir;
        ctx.paused = &paused;
        ctx.request_quit = &bridge.request_quit;
        ctx.before_game_reload = [this] {
            reclaim_overlays();
            mod_overlay.invalidate();
            late_input.clear();
        };
        ctx.trigger_mod_reload = [this] { dev_mod_reload_pending = true; };
        ctx.request_step_frames = [this](u32 count) { pending_dev_steps = count; };
        dev_overlay.initialize(std::move(ctx), options.asset_dirs, options.shader_dir);
    }
}

void Client::open_runtime_module() {
    if (options.standalone) {
        if (!host.load_dynamic(options.game))
            throw std::runtime_error("cannot start game module " + options.game + ": " + bridge.frame.status_banner);
    } else if (options.core.empty()) {
        open_game();
    }
}

void Client::open_stream_and_media() {
    const auto* movie = options.offscreen && options.movie.empty() ? "none" : options.movie.c_str();
    const auto* stream = world.registry().ctx().find<PlaybackStream>();
    if (options.standalone && !stream && options.pcm_out.empty()) return;
    tick_seconds = resolve_tick_seconds(stream, tick_seconds);
    open_pcm_capture(options.pcm_out, stream != nullptr, pcm);
    const u32 stream_rate = stream ? stream->sample_rate : 0u;
    if (!media.open(adapter, options.disc.c_str(), *movie ? movie : nullptr, &bridge.media_names, options.mute_audio,
                    stream_rate))
        throw std::runtime_error("media initialization failed");
}

void Client::open() {
    if (options.capture_only && !options.offscreen)
        throw std::invalid_argument("capture-only mode requires offscreen commands");
    fs::create_directories(path_from_utf8(options.profile));
    configure_bridge_and_perf();
    if (!options.pcm_out.empty() && (!options.offscreen || !options.core.empty()))
        throw std::invalid_argument("stream capture requires an offscreen game module");
    open_runtime_module();
    if (!window.initialize({DEFAULT_WINDOW_TITLE, bridge.width, bridge.height, false, options.fullscreen}))
        throw std::runtime_error("window creation failed");
    load_input_bindings();
    if (!renderer.open(options.offscreen ? nullptr : window.native_window(),
                       options.font.empty() ? nullptr : options.font.c_str(), options.filter,
                       options.shader_dir.empty() ? nullptr : options.shader_dir.c_str(), &jobs))
        throw std::runtime_error("graphics initialization failed");
    if (!options.core.empty()) {
        retro.emplace().open(options.core, options.disc, options.profile);
        return;
    }
    open_stream_and_media();
}

void Client::open_game() {
    if (options.disc.empty()) throw std::runtime_error("game disc is required");
    Str resolved_adapter = engine::core::resolve_module_path(options.adapter);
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
    if (!host.load_dynamic(options.game)) throw std::runtime_error("cannot start game: " + bridge.frame.status_banner);
}

void Client::report(StrView reason) const {
    engine::core::CrashReportInput data;
    data.app_name = path_to_utf8(path_from_utf8(options.game).stem());
    data.reason = reason;
    data.summary_title = bridge.frame.active_mode;
    data.raw_log = bridge.frame.status_banner;
    data.private_roots = {options.profile};
    const auto result =
        engine::core::create_crash_bundle(path_to_utf8(path_from_utf8(options.profile) / "reports"), data);
    if (!result) throw std::runtime_error(result.error());
    std::cerr << "Diagnostic bundle " << result->share_zip_path << '\n';
}

void Client::screenshot() const try {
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

void Client::handle_host_commands(Command& cmd) {
    const auto* module = host.game_module_api();
    const bool reloadable =
        module ? (module->flags & ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE) != 0 : bridge.frame.reload_safe;
    if ((cmd.input.pressed_mask & InputKeyReloadGame) && reloadable) {
        reclaim_overlays();
        mod_overlay.invalidate();
        late_input.clear();
        cmd.input = {};
        const bool ok = host.reload_dynamic(options.game);
        if (options.dev_mode) dev_overlay.note_game_reload(ok, ok ? "F5 reload" : "reload rejected");
        if (!ok) {
            if (!host.is_loaded()) throw std::runtime_error("game module reload failed");
            std::cerr << "Reload rejected. Continuing with the previous game module.\n";
        }
    }
    if (cmd.input.pressed_mask & InputKeyShare) {
        report("Player diagnostic");
        ++shares;
    }
    if (cmd.input.pressed_mask & InputKeyEscape) cmd.input.pressed_mask |= InputKeyCancel;
    if (cmd.input.held_mask & InputKeyEscape) cmd.input.held_mask |= InputKeyCancel;
}

void Client::present_frame_with_overlay(const Command& cmd, bool extract_game, bool take_screenshot, cstr error_msg) {
    if (extract_game && !retro && !media.playing_movie()) host.render_extract(bridge.present_alpha);
    if (take_screenshot) screenshot();
    draw_overlays();
    if (!renderer.draw(bridge.frame, bridge.width, bridge.height, cmd.capture.empty() ? nullptr : cmd.capture.c_str()))
        throw std::runtime_error(error_msg);
}

void Client::present_single_frame(const Command& cmd, bool last, bool snapshot, Clock::time_point frame_start) {
    if (snapshot && last) screenshot();
    if (options.dev_mode) {
        const f64 ms = std::chrono::duration<f64, std::milli>(Clock::now() - frame_start).count();
        dev_overlay.record_frame(ms, 1u, bridge.frame);
    }
    draw_overlays();
    const cstr capture_path = last && !cmd.capture.empty() ? cmd.capture.c_str() : nullptr;
    if (!renderer.draw(bridge.frame, bridge.width, bridge.height, capture_path))
        throw std::runtime_error("GPU draw or capture failed");
    ENGINE_PROFILE_FRAME_MARK();
}

void Client::run_single_frame(Command& cmd, bool last, bool fast, bool snapshot) {
    ENGINE_PROFILE_ZONE_NAMED("client_frame");
    const auto frame_start = Clock::now();
    const bool present =
        should_present_frame(options.capture_only, options.offscreen, retro.has_value(), last, cmd.capture);
    const bool extract = present || (snapshot && last);
    reclaim_overlays();
    if (cmd.input.pressed_mask & InputKeyReload) {
        mod_overlay.invalidate();
        if (options.dev_mode) dev_overlay.note_mod_reload();
    }
    if (media.should_skip(cmd.input)) {
        media.skip_movie();
        cmd.input = {};
    }
    if (!media.present_opening(bridge.frame, tick_seconds, bridge.width, bridge.height)) {
        tick_game(cmd.input, tick_seconds, fast, extract);
    }
    cmd.input.pressed_mask = 0;
    // Offscreen scripts exercise each draw. A delayed window presents the latest tick.
    if (bridge.request_quit || !extract) return;
    if (!present) {
        if (snapshot && last) screenshot();
        return;
    }
    present_single_frame(cmd, last, snapshot, frame_start);
}

void Client::run_command_frames(Command& cmd, bool fast, bool snapshot) {
    for (u32 i = 0; i < cmd.frames; ++i) {
        run_single_frame(cmd, i + 1 == cmd.frames, fast, snapshot);
        if (bridge.request_quit) break;
    }
}

void Client::handle_dev_command(Command& cmd) {
    if (!options.dev_mode) {
        std::cerr << "DEV command ignored (start with --dev-mode)\n";
        present_frame_with_overlay(cmd, true, false, "frame presentation failed");
        return;
    }
    const Str result = dev_overlay.execute_command(cmd.dev_command);
    if (!result.empty()) std::cerr << "DEV " << result << '\n';
    if (dev_mod_reload_pending) {
        dev_mod_reload_pending = false;
        cmd = {};
        cmd.input.pressed_mask = InputKeyReload;
        cmd.frames = 1u;
        run_command_frames(cmd, false, false);
        return;
    }
    if (pending_dev_steps > 0u) {
        const u32 count = pending_dev_steps;
        pending_dev_steps = 0u;
        cmd = {};
        cmd.frames = count;
        run_command_frames(cmd, false, false);
        return;
    }
    present_frame_with_overlay(cmd, true, false, "dev command presentation failed");
}

void Client::step(Command cmd) {
    reclaim_overlays();
    if (!cmd.dev_command.empty()) {
        handle_dev_command(cmd);
        return;
    }
    if (options.dev_mode) dev_overlay.consume_input(cmd.input);
    handle_host_commands(cmd);
    if (mod_overlay.consume(cmd.input, world.registry().ctx().find<ModOptions>())) {
        present_frame_with_overlay(cmd, true, false, "mod overlay presentation failed");
        return;
    }
    if (cmd.input.pressed_mask & InputKeyPause) paused = !paused;
    const bool single = (cmd.input.pressed_mask & InputKeyFrameStep) != 0;
    if (single) paused = true;
    const bool snapshot = (cmd.input.pressed_mask & InputKeyScreenshot) != 0;
    const bool fast = !options.vanilla && !paused && !retro && !media.playing_movie() &&
                      (cmd.input.held_mask & InputKeyFastForward) != 0;
    constexpr u32 host_keys = InputKeyPause | InputKeyFrameStep | InputKeyFastForward | InputKeyScreenshot;
    cmd.input.held_mask &= ~host_keys;
    cmd.input.pressed_mask &= ~host_keys;
    if (paused && !single) {
        present_frame_with_overlay(cmd, true, snapshot, "paused frame presentation failed");
        return;
    }
    if (single) cmd.frames = 1;
    if (fast) cmd.frames *= options.fast_forward;
    run_command_frames(cmd, fast, snapshot);
}

void Client::process_playback_stream(bool fast) {
    auto* stream = world.registry().ctx().find<PlaybackStream>();
    if (!stream) return;
    if (stream->stereo.size() % 2 != 0) throw std::runtime_error("incomplete stereo frame");
    if (pcm.is_open()) {
        const auto samples = stream->stereo;
        if (!samples.empty())
            pcm.write(reinterpret_cast<const char*>(samples.data()),
                      static_cast<std::streamsize>(samples.size_bytes()));
        if (!pcm) throw std::runtime_error("PCM capture write failed");
        bridge.frame.counters.emplace_back("sample_rate", stream->sample_rate);
    }
    // Record every source sample above. Do not queue accelerated PCM at normal device speed.
    if (!fast) {
        const auto mode = options.offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
        media.submit(stream->stereo, bridge.frame, mode);
    }
    stream->stereo = {};
}

void Client::tick_game(const InputSnapshot& input, f64 dt, bool fast, bool extract) {
    bridge.input = !options.standalone && media.playing_movie() ? InputSnapshot{} : input;
    world.begin_frame(dt);
    if (retro) {
        retro->tick(bridge);
    } else {
        host.tick(dt);
        const bool update_media = !options.standalone || world.registry().ctx().find<PlaybackStream>() != nullptr;
        process_playback_stream(fast);
        // End the audio borrow before another game callback. Movies own the display while playing.
        if (extract && !media.playing_movie()) host.render_extract(bridge.present_alpha);
        if (update_media) media.update(bridge.frame, dt, bridge.width, bridge.height);
        if (bridge.frame.rumble.duration_ms > 0u) {
            window.rumble(bridge.frame.rumble.low_frequency, bridge.frame.rumble.high_frequency,
                          bridge.frame.rumble.duration_ms);
            bridge.frame.rumble = {};
        }
    }
    world.end_frame();
}

void Client::print_frame() const {
    const auto& f = bridge.frame;
    auto banner = f.status_banner;
    for (auto& ch : banner)
        if (ch <= ' ') ch = '_';
    std::cout << std::setprecision(9) << "FRAME mode=" << f.active_mode
              << " area=" << (f.location.empty() ? "-" : f.location) << " x=" << f.position.x << " z=" << f.position.z;
    for (const auto& [name, value] : f.counters) std::cout << ' ' << name << '=' << value;
    std::cout << " saves=" << f.save_count << " editing=" << f.menu_editing
              << " xruns=" << (retro ? retro->xrun_count() : media.xrun_count())
              << " audio=" << (retro ? retro->rendered_frames() : media.rendered_frames())
              << " audible=" << (retro ? retro->audible_frames() : media.audible_frames())
              << " playing_movie=" << media.playing_movie() << " movie=" << media.movie_frames()
              << " active_media=" << media.active_selection() << " score=" << f.background_music.value_or(0)
              << " cues=" << f.audio_triggers.size() << " reloads=" << f.reload_count
              << " generation=" << host.reload_generation() << " share=" << shares;
    if (options.dev_mode) std::cout << " dev_reloads=" << dev_overlay.total_reloads();
    std::cout << " banner=" << banner << '\n' << std::flush;
}

void Client::close() {
    reclaim_overlays();
    dev_overlay.shutdown();
    host.unload();
    if (auto* saved = world.registry().ctx().find<ModStateSnapshot>(); saved && !mod_overlay.save_blobs(saved->saves))
        throw std::runtime_error("Could not save mod data. Check the profile and concurrent edits.");
}

void Client::apply_reset_bindings() {
    if (!bridge.reset_bindings) return;
    bridge.reset_bindings = false;
    reset_input_bindings();
    save_input_bindings();
    bridge.last_rebind_status = "Controls reset to defaults";
    mod_overlay.reclaim(bridge.frame);
    mod_overlay.invalidate();
    late_input.clear();
}

void Client::handle_rebinding() {
    if (bridge.rebind_action_bit == 0u) return;
    const u32 sc = window.last_pressed_scancode();
    if (sc == 0u) return;
    constexpr u32 kEscapeScancode = 41u;
    if (sc == kEscapeScancode) {
        bridge.last_rebind_status = "Rebind cancelled";
    } else {
        window.action_map().rebind_primary_key(bridge.rebind_action_bit, sc);
        save_input_bindings();
        bridge.last_rebind_status = "Bound to " + InputActionMap::scancode_name(sc);
    }
    bridge.rebind_action_bit = 0u;
    mod_overlay.reclaim(bridge.frame);
    mod_overlay.invalidate();
    late_input.clear();
}

void Client::sync_dev_console_input() {
    const bool open = dev_overlay.console_open();
    if (open != dev_console_was_open) {
        dev_console_was_open = open;
        window.set_text_input_enabled(open);
        (void)window.take_text_input();
        (void)window.drain_pressed_scancodes();
        return;
    }
    if (!open) return;
    const Str text = window.take_text_input();
    const auto scancodes = window.drain_pressed_scancodes();
    dev_overlay.handle_text_and_keys(text, scancodes);
}

void Client::poll_live_input(bool mod_live_reload, u32& suppressed) {
    const bool rebinding = bridge.rebind_action_bit != 0u;
    if (rebinding || !window.has_focus()) late_input.clear();
    suppressed &= window.input_mask();
    if (rebinding) suppressed |= window.input_mask() | window.pressed_mask();
    const bool console_capturing = options.dev_mode && dev_overlay.console_open();
    const Vec2 stick = (rebinding || console_capturing) ? Vec2{} : window.analog_move();
    u32 live_held = window.input_mask() & ~suppressed;
    u32 live_pressed = window.pressed_mask() & ~suppressed;
    if (options.dev_mode) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
        dev_overlay.poll_watchers(ms > 0 ? static_cast<u64>(ms) : 0u);
        sync_dev_console_input();
        if (dev_overlay.console_open()) {
            constexpr u32 kDevKeys = InputKeyDevOverlay | InputKeyDevConsole;
            live_held &= kDevKeys;
            live_pressed &= kDevKeys;
        }
        if (dev_mod_reload_pending) {
            dev_mod_reload_pending = false;
            live_pressed |= InputKeyReload;
        }
    }
    if (mod_live_reload || options.dev_mode) {
        for (auto& watcher : mod_watchers) {
            if (!watcher->poll_changes().empty()) live_pressed |= InputKeyReload;
        }
    }
    // Keep short taps until a simulation tick consumes them, including high refresh frames.
    late_input.publish(live_held, live_pressed, stick.x, stick.y);
}

void Client::present_decoupled_frame(FixedTimestepClock& fixed_clock, f64 elapsed) {
    const auto res = fixed_clock.advance(elapsed);
    bridge.present_alpha = res.alpha;
    if (res.sim_ticks > 0u) {
        const auto latched = late_input.latch(true, {});
        step({latched, res.sim_ticks, {}, {}});
        return;
    }
    reclaim_overlays();
    if (!media.playing_movie()) host.render_extract(bridge.present_alpha);
    draw_overlays();
    if (!renderer.draw(bridge.frame, bridge.width, bridge.height, nullptr)) {
        throw std::runtime_error("GPU draw failed");
    }
}

bool Client::step_offscreen_command(Str& line) {
    if (!std::getline(std::cin, line)) return false;
    step(parse_command(line));
    apply_reset_bindings();
    if (pcm.is_open() && !pcm.flush()) throw std::runtime_error("PCM capture flush failed");
    print_frame();
    return true;
}

void Client::step_paced_frame(FrameSchedule& schedule, FrameSchedule& present_schedule, FixedTimestepClock& fixed_clock,
                              bool decoupled_present, f64& elapsed) {
    if (decoupled_present) {
        present_decoupled_frame(fixed_clock, elapsed);
        (void)present_schedule.advance(Clock::now());
        if (present_schedule.sleep_duration(Clock::now()).count() > 0) {
            std::this_thread::sleep_until(present_schedule.deadline());
        }
        return;
    }
    const auto ticks = schedule.advance(Clock::now());
    if (ticks) {
        const auto latched = late_input.latch(true, {});
        step({latched, ticks, {}, {}});
    }
    if (schedule.sleep_duration(Clock::now()).count() > 0) {
        std::this_thread::sleep_until(schedule.deadline());
    }
}

void Client::run() {
    const auto period = compute_frame_period(retro, tick_seconds);
    FrameSchedule schedule(Clock::now(), period);
    const auto effective_perf = bridge.perf.effective();
    const bool decoupled_present =
        !options.offscreen && !retro && effective_perf.high_hz_interpolation && effective_perf.present_hz > 60u;
    if (!decoupled_present && host.game_module_api()) bridge.present_alpha = 1.0;
    const auto present_period =
        decoupled_present ? std::chrono::nanoseconds{std::llround(1e9 / static_cast<f64>(effective_perf.present_hz))}
                          : period;
    FixedTimestepClock fixed_clock(tick_seconds, FrameSchedule::catch_up_limit);
    FrameSchedule present_schedule(Clock::now(), present_period);
    auto last_present = Clock::now();
    Str line;
    u32 suppressed = 0u;
    while (!bridge.request_quit && !window.should_close()) {
        window.poll_events();
        if (options.offscreen) {
            if (!step_offscreen_command(line)) break;
            continue;
        }
        apply_reset_bindings();
        handle_rebinding();
        poll_live_input(effective_perf.mod_live_reload, suppressed);
        const auto size = window.framebuffer_size();
        if (!size.x || !size.y) {
            // Power-efficient OS-blocking wait while minimized/occluded (zero spin-wait).
            window.wait_event_timeout_ms(100);
            const auto after_wait = Clock::now();
            schedule = FrameSchedule(after_wait + period, period);
            present_schedule = FrameSchedule(after_wait + present_period, present_period);
            fixed_clock.reset();
            last_present = after_wait;
            continue;
        }
        bridge.width = size.x;
        bridge.height = size.y;
        const auto now = Clock::now();
        f64 elapsed = std::chrono::duration<f64>(now - last_present).count();
        if (decoupled_present) last_present = now;
        step_paced_frame(schedule, present_schedule, fixed_clock, decoupled_present, elapsed);
    }
}

void Client::reclaim_overlays() noexcept {
    dev_overlay.reclaim(bridge.frame);
    mod_overlay.reclaim(bridge.frame);
}

void Client::draw_overlays() {
    if (mod_overlay.is_open()) {
        auto* mod_options = world.registry().ctx().find<ModOptions>();
        if (!mod_options) {
            mod_overlay.sync(nullptr);
        } else {
            mod_overlay.draw(bridge.frame, *mod_options, bridge.width, bridge.height);
        }
    }
    if (options.dev_mode) {
        dev_overlay.draw(bridge.frame, bridge.width, bridge.height);
    }
}

void Client::reset_input_bindings() {
    auto& bindings = window.action_map();
    bindings.reset_defaults();
    const auto* defaults = world.registry().ctx().find<InputDefaults>();
    if (defaults && !bindings.load_toml(defaults->bindings)) throw std::runtime_error("invalid game controls");
}

void Client::load_input_bindings() {
    reset_input_bindings();
    const auto path = path_from_utf8(options.profile) / "input.toml";
    try {
        if (fs::exists(path)) {
            const auto text = foundation::host::read_file(path, 64u * 1024u);
            if (!window.action_map().load_toml(text)) {
                ENGINE_LOG_CH_WARN(engine::core::LogChannel::Engine, "invalid input.toml, using game defaults");
            }
        }
    } catch (const std::exception& e) {
        ENGINE_LOG_CH_WARN(engine::core::LogChannel::Engine, Str("failed reading input.toml: ") + e.what());
    }
    bridge.action_binding_labels = window.action_map().summary_labels();
}

void Client::save_input_bindings() {
    const auto path = path_from_utf8(options.profile) / "input.toml";
    try {
        foundation::host::replace_file(path, window.action_map().serialize_toml());
    } catch (const std::exception& e) {
        ENGINE_LOG_CH_WARN(engine::core::LogChannel::Engine, Str("failed writing input.toml: ") + e.what());
    }
    bridge.action_binding_labels = window.action_map().summary_labels();
}

} // namespace engine::client::app
