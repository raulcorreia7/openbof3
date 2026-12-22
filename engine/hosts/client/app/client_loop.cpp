#include <engine/base/log.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/files.hpp>

#include "client.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace client {

using namespace core;
using namespace sim;

namespace {

using core::path_from_utf8;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

std::chrono::nanoseconds compute_frame_period(const Opt<Retro>& retro, f64 tick_seconds) {
    if (!retro) return std::chrono::nanoseconds{std::llround(1e9 * tick_seconds)};
    const auto rate = retro->fps();
    if (!std::isfinite(rate) || rate < 1 || rate > 1000) throw std::runtime_error("invalid core frame rate");
    return std::chrono::nanoseconds{std::llround(1e9 / rate)};
}

} // namespace

void Client::apply_reset_bindings() {
    auto& bridge = sim_.bridge;
    if (!bridge.reset_bindings) return;
    bridge.reset_bindings = false;
    reset_input_bindings();
    save_input_bindings();
    bridge.last_rebind_status = "Controls reset to defaults";
    overlays_.mod_overlay.reclaim(bridge.frame);
    overlays_.mod_overlay.invalidate();
    sim_.late_input.clear();
}

void Client::handle_rebinding() {
    auto& bridge = sim_.bridge;
    if (bridge.rebind_action_bit == 0u) return;
    const u32 sc = present_.window.last_pressed_scancode();
    if (sc == 0u) return;
    constexpr u32 kEscapeScancode = 41u;
    if (sc == kEscapeScancode) {
        bridge.last_rebind_status = "Rebind cancelled";
    } else {
        present_.window.action_map().rebind_primary_key(bridge.rebind_action_bit, sc);
        save_input_bindings();
        bridge.last_rebind_status = "Bound to " + InputActionMap::scancode_name(sc);
    }
    bridge.rebind_action_bit = 0u;
    overlays_.mod_overlay.reclaim(bridge.frame);
    overlays_.mod_overlay.invalidate();
    sim_.late_input.clear();
}

void Client::sync_dev_console_input() {
    const bool open = overlays_.dev_overlay.console_open();
    if (open != session_.dev_console_was_open) {
        session_.dev_console_was_open = open;
        present_.window.set_text_input_enabled(open);
        (void)present_.window.take_text_input();
        (void)present_.window.drain_pressed_scancodes();
        return;
    }
    if (!open) return;
    const Str text = present_.window.take_text_input();
    const auto scancodes = present_.window.drain_pressed_scancodes();
    overlays_.dev_overlay.handle_text_and_keys(text, scancodes);
}

void Client::poll_live_input(bool mod_live_reload, u32& suppressed) {
    auto& window = present_.window;
    const auto& options = sim_.options;
    const bool rebinding = sim_.bridge.rebind_action_bit != 0u;
    if (rebinding || !window.has_focus()) sim_.late_input.clear();
    suppressed &= window.input_mask();
    if (rebinding) suppressed |= window.input_mask() | window.pressed_mask();
    const bool console_capturing = options.dev_mode && overlays_.dev_overlay.console_open();
    const Vec2 stick = (rebinding || console_capturing) ? Vec2{} : window.analog_move();
    u32 live_held = window.input_mask() & ~suppressed;
    u32 live_pressed = window.pressed_mask() & ~suppressed;
    if (options.dev_mode) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
        overlays_.dev_overlay.poll_watchers(ms > 0 ? static_cast<u64>(ms) : 0u);
        sync_dev_console_input();
        if (overlays_.dev_overlay.console_open()) {
            constexpr u32 kDevKeys = InputKeyDevOverlay | InputKeyDevConsole;
            live_held &= kDevKeys;
            live_pressed &= kDevKeys;
        }
        if (session_.dev_mod_reload_pending) {
            session_.dev_mod_reload_pending = false;
            live_pressed |= InputKeyReload;
        }
    }
    if (mod_live_reload || options.dev_mode) {
        for (auto& watcher : overlays_.mod_watchers) {
            if (!watcher->poll_changes().empty()) live_pressed |= InputKeyReload;
        }
    }
    // Keep short taps until a simulation tick consumes them, including high refresh frames.
    sim_.late_input.publish(live_held, live_pressed, stick.x, stick.y);
}

void Client::present_decoupled_frame(FixedTimestepClock& fixed_clock, f64 elapsed) {
    const auto res = fixed_clock.advance(elapsed);
    sim_.bridge.present_alpha = res.alpha;
    if (res.sim_ticks > 0u) {
        const auto latched = sim_.late_input.latch(true, {});
        step({latched, res.sim_ticks, {}, {}});
        return;
    }
    reclaim_overlays();
    if (!present_.media.playing_movie()) sim_.host.render_extract(sim_.bridge.present_alpha);
    draw_overlays();
    if (!present_.renderer.draw(sim_.bridge.frame, sim_.bridge.width, sim_.bridge.height, nullptr)) {
        throw std::runtime_error("GPU draw failed");
    }
}

bool Client::step_offscreen_command(Str& line) {
    if (!std::getline(std::cin, line)) return false;
    step(parse_command(line));
    apply_reset_bindings();
    if (session_.pcm.is_open() && !session_.pcm.flush()) throw std::runtime_error("PCM capture flush failed");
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
        const auto latched = sim_.late_input.latch(true, {});
        step({latched, ticks, {}, {}});
    }
    if (schedule.sleep_duration(Clock::now()).count() > 0) {
        std::this_thread::sleep_until(schedule.deadline());
    }
}

void Client::run() {
    auto& bridge = sim_.bridge;
    const auto& options = sim_.options;
    const auto period = compute_frame_period(present_.retro, session_.tick_seconds);
    FrameSchedule schedule(Clock::now(), period);
    const auto effective_perf = bridge.perf.effective();
    const bool decoupled_present = !options.offscreen && !present_.retro && effective_perf.high_hz_interpolation &&
                                   effective_perf.present_hz > 60u;
    if (!decoupled_present && sim_.host.game_module_api()) bridge.present_alpha = 1.0;
    const auto present_period =
        decoupled_present ? std::chrono::nanoseconds{std::llround(1e9 / static_cast<f64>(effective_perf.present_hz))}
                          : period;
    FixedTimestepClock fixed_clock(session_.tick_seconds, FrameSchedule::catch_up_limit);
    FrameSchedule present_schedule(Clock::now(), present_period);
    auto last_present = Clock::now();
    Str line;
    u32 suppressed = 0u;
    while (!bridge.request_quit && !present_.window.should_close()) {
        present_.window.poll_events();
        if (options.offscreen) {
            if (!step_offscreen_command(line)) break;
            continue;
        }
        apply_reset_bindings();
        handle_rebinding();
        poll_live_input(effective_perf.mod_live_reload, suppressed);
        const auto size = present_.window.framebuffer_size();
        if (!size.x || !size.y) {
            // Power-efficient OS-blocking wait while minimized/occluded (zero spin-wait).
            present_.window.wait_event_timeout_ms(100);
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

void Client::reset_input_bindings() {
    auto& bindings = present_.window.action_map();
    bindings.reset_defaults();
    const auto* defaults = sim_.world.registry().ctx().find<InputDefaults>();
    if (defaults && !bindings.load_toml(defaults->bindings)) throw std::runtime_error("invalid game controls");
}

void Client::load_input_bindings() {
    reset_input_bindings();
    const auto path = path_from_utf8(sim_.options.profile) / "input.toml";
    try {
        if (fs::exists(path)) {
            const auto text = platform::read_file(path, 64u * 1024u);
            if (!present_.window.action_map().load_toml(text)) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "invalid input.toml, using game defaults");
            }
        }
    } catch (const std::exception& e) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, Str("failed reading input.toml: ") + e.what());
    }
    sim_.bridge.action_binding_labels = present_.window.action_map().summary_labels();
}

void Client::save_input_bindings() {
    const auto path = path_from_utf8(sim_.options.profile) / "input.toml";
    try {
        platform::replace_file(path, present_.window.action_map().serialize_toml());
    } catch (const std::exception& e) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, Str("failed writing input.toml: ") + e.what());
    }
    sim_.bridge.action_binding_labels = present_.window.action_map().summary_labels();
}

} // namespace client
