#include <engine/base/profile.hpp>

#include "client.hpp"

#include <chrono>
#include <iostream>
#include <stdexcept>

namespace client {

using namespace core;
using namespace sim;

namespace {

using Clock = std::chrono::steady_clock;

bool should_present_frame(bool capture_only, bool offscreen, bool has_retro, bool last, const Str& capture) noexcept {
    if (capture_only) return last && !capture.empty();
    return last || (offscreen && !has_retro);
}

} // namespace

void Client::handle_host_commands(Command& cmd) {
    auto& host = sim_.host;
    auto& bridge = sim_.bridge;
    const auto& options = sim_.options;
    const auto* module = host.game_module_api();
    const bool reloadable =
        module ? (module->flags & ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE) != 0 : bridge.frame.reload_safe;
    if ((cmd.input.pressed_mask & InputKeyReloadGame) && reloadable) {
        reclaim_overlays();
        overlays_.mod_overlay.invalidate();
        sim_.late_input.clear();
        cmd.input = {};
        const bool ok = host.reload_dynamic(options.game);
        if (options.dev_mode) overlays_.dev_overlay.note_game_reload(ok, ok ? "F5 reload" : "reload rejected");
        constexpr f32 kReloadNoticeTtlSec = 3.0f;
        constexpr u8 kReloadNoticePriority = 2u;
        using core::operator""_id;
        (void)services_.notifications.push({ok ? NotificationSeverity::Success : NotificationSeverity::Error,
                                            "hotreload.game"_id, "Game Module", ok ? "Reloaded" : "Reload rejected",
                                            kReloadNoticeTtlSec, kReloadNoticePriority, true});
        if (!ok) {
            if (!host.is_loaded()) throw std::runtime_error("game module reload failed");
            std::cerr << "Reload rejected. Continuing with the previous game module.\n";
        }
    }
    if (cmd.input.pressed_mask & InputKeyShare) {
        report("Player diagnostic");
        ++session_.shares;
    }
    if (cmd.input.pressed_mask & InputKeyEscape) cmd.input.pressed_mask |= InputKeyCancel;
    if (cmd.input.held_mask & InputKeyEscape) cmd.input.held_mask |= InputKeyCancel;
}

void Client::present_frame_with_overlay(const Command& cmd, bool extract_game, bool take_screenshot, cstr error_msg) {
    if (extract_game && !present_.retro && !present_.media.playing_movie())
        sim_.host.render_extract(sim_.bridge.present_alpha);
    if (take_screenshot) screenshot();
    draw_overlays();
    if (!present_.renderer.draw(sim_.bridge.frame, sim_.bridge.width, sim_.bridge.height,
                                cmd.capture.empty() ? nullptr : cmd.capture.c_str()))
        throw std::runtime_error(error_msg);
}

void Client::present_single_frame(const Command& cmd, bool last, bool snapshot, Clock::time_point frame_start) {
    if (snapshot && last) screenshot();
    if (sim_.options.dev_mode) {
        const f64 ms = std::chrono::duration<f64, std::milli>(Clock::now() - frame_start).count();
        overlays_.dev_overlay.record_frame(ms, 1u, sim_.bridge.frame);
    }
    draw_overlays();
    const cstr capture_path = last && !cmd.capture.empty() ? cmd.capture.c_str() : nullptr;
    if (!present_.renderer.draw(sim_.bridge.frame, sim_.bridge.width, sim_.bridge.height, capture_path))
        throw std::runtime_error("GPU draw or capture failed");
    ENGINE_PROFILE_FRAME_MARK();
}

void Client::run_single_frame(Command& cmd, bool last, bool fast, bool snapshot) {
    ENGINE_PROFILE_ZONE_NAMED("client_frame");
    const auto frame_start = Clock::now();
    const auto& options = sim_.options;
    auto& bridge = sim_.bridge;
    const bool present =
        should_present_frame(options.capture_only, options.offscreen, present_.retro.has_value(), last, cmd.capture);
    const bool extract = present || (snapshot && last);
    reclaim_overlays();
    if (cmd.input.pressed_mask & InputKeyReload) {
        overlays_.mod_overlay.invalidate();
        if (options.dev_mode) overlays_.dev_overlay.note_mod_reload();
    }
    if (present_.media.should_skip(cmd.input)) {
        present_.media.skip_movie();
        cmd.input = {};
    }
    if (!present_.media.present_opening(bridge.frame, session_.tick_seconds, bridge.width, bridge.height)) {
        tick_game(cmd.input, session_.tick_seconds, fast, extract);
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
        if (sim_.bridge.request_quit) break;
    }
}

void Client::handle_dev_command(Command& cmd) {
    if (!sim_.options.dev_mode) {
        std::cerr << "DEV command ignored (start with --dev-mode)\n";
        present_frame_with_overlay(cmd, true, false, "frame presentation failed");
        return;
    }
    const Str result = overlays_.dev_overlay.execute_command(cmd.dev_command);
    if (!result.empty()) std::cerr << "DEV " << result << '\n';
    if (session_.dev_mod_reload_pending) {
        session_.dev_mod_reload_pending = false;
        cmd = {};
        cmd.input.pressed_mask = InputKeyReload;
        cmd.frames = 1u;
        run_command_frames(cmd, false, false);
        return;
    }
    if (session_.pending_dev_steps > 0u) {
        const u32 count = session_.pending_dev_steps;
        session_.pending_dev_steps = 0u;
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
    if (sim_.options.dev_mode) overlays_.dev_overlay.consume_input(cmd.input);
    handle_host_commands(cmd);
    if (overlays_.mod_overlay.consume(cmd.input, sim_.world.registry().ctx().find<ModOptions>())) {
        present_frame_with_overlay(cmd, true, false, "mod overlay presentation failed");
        return;
    }
    if (cmd.input.pressed_mask & InputKeyPause) session_.paused = !session_.paused;
    const bool single = (cmd.input.pressed_mask & InputKeyFrameStep) != 0;
    if (single) session_.paused = true;
    const bool snapshot = (cmd.input.pressed_mask & InputKeyScreenshot) != 0;
    const bool fast = !sim_.options.vanilla && !session_.paused && !present_.retro && !present_.media.playing_movie() &&
                      (cmd.input.held_mask & InputKeyFastForward) != 0;
    constexpr u32 host_keys = InputKeyPause | InputKeyFrameStep | InputKeyFastForward | InputKeyScreenshot;
    cmd.input.held_mask &= ~host_keys;
    cmd.input.pressed_mask &= ~host_keys;
    if (session_.paused && !single) {
        present_frame_with_overlay(cmd, true, snapshot, "paused frame presentation failed");
        return;
    }
    if (single) cmd.frames = 1;
    if (fast) cmd.frames *= sim_.options.fast_forward;
    run_command_frames(cmd, fast, snapshot);
}

void Client::process_playback_stream(bool fast) {
    auto* stream = sim_.world.registry().ctx().find<PlaybackStream>();
    if (!stream) return;
    if (stream->stereo.size() % 2 != 0) throw std::runtime_error("incomplete stereo frame");
    if (session_.pcm.is_open()) {
        const auto samples = stream->stereo;
        if (!samples.empty())
            session_.pcm.write(reinterpret_cast<const char*>(samples.data()),
                               static_cast<std::streamsize>(samples.size_bytes()));
        if (!session_.pcm) throw std::runtime_error("PCM capture write failed");
        sim_.bridge.frame.counters.emplace_back("sample_rate", stream->sample_rate);
    }
    // Record every source sample above. Do not queue accelerated PCM at normal device speed.
    if (!fast) {
        const auto mode = sim_.options.offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
        present_.media.submit(stream->stereo, sim_.bridge.frame, mode);
    }
    stream->stereo = {};
}

void Client::tick_game(const InputSnapshot& input, f64 dt, bool fast, bool extract) {
    auto& bridge = sim_.bridge;
    const auto& options = sim_.options;
    bridge.input = !options.standalone && present_.media.playing_movie() ? InputSnapshot{} : input;
    sim_.world.begin_frame(dt);
    if (present_.retro) {
        present_.retro->tick(bridge);
    } else {
        sim_.host.tick(dt);
        const bool update_media = !options.standalone || sim_.world.registry().ctx().find<PlaybackStream>() != nullptr;
        process_playback_stream(fast);
        // End the audio borrow before another game callback. Movies own the display while playing.
        if (extract && !present_.media.playing_movie()) sim_.host.render_extract(bridge.present_alpha);
        if (update_media) present_.media.update(bridge.frame, dt, bridge.width, bridge.height);
        if (bridge.frame.rumble.duration_ms > 0u) {
            present_.window.rumble(bridge.frame.rumble.low_frequency, bridge.frame.rumble.high_frequency,
                                   bridge.frame.rumble.duration_ms);
            bridge.frame.rumble = {};
        }
    }
    const f32 dt_f = static_cast<f32>(dt);
    services_.feedback.update(dt_f);
    (void)services_.notifications.update(dt_f);
    if (services_.ui_backend) services_.ui_backend->update(dt_f);
    sim_.world.end_frame();
}

void Client::reclaim_overlays() noexcept {
    overlays_.dev_overlay.reclaim(sim_.bridge.frame);
    overlays_.mod_overlay.reclaim(sim_.bridge.frame);
}

void Client::draw_overlays() {
    auto& bridge = sim_.bridge;
    if (overlays_.mod_overlay.is_open()) {
        auto* mod_options = sim_.world.registry().ctx().find<ModOptions>();
        if (!mod_options) {
            overlays_.mod_overlay.sync(nullptr);
        } else {
            overlays_.mod_overlay.draw(bridge.frame, *mod_options, bridge.width, bridge.height);
        }
    }
    if (sim_.options.dev_mode) {
        overlays_.dev_overlay.draw(bridge.frame, bridge.width, bridge.height);
    }
}

} // namespace client
