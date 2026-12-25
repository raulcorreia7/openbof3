#include <engine/core/clock.hpp>
#include <engine/core/fs/files.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/utf8.hpp>

#include "client.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace client {

using namespace core;
using namespace sim;

namespace {

using core::PathFromUtf8;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

template <typename MakeActionsFn>
void UpdateEditorInput(EditorWorkspace& ws, SDLWindowPlatform& window, bool vanilla,
                       const sim::RenderFrameOutput& frame, SimWorld& world, GameHost& host,
                       MakeActionsFn&& make_actions, u32& suppressed, u32& live_held, u32& live_pressed) {
    if (!vanilla && window.ConsumeEditorTogglePressed()) {
        ws.Toggle();
        suppressed |= InputKeyScreenshot;
        live_pressed &= ~InputKeyScreenshot;
    }
    if (!ws.IsOpen()) return;
    const MouseState mouse = window.CurrentMouseState();
    if (ws.HandleMouse(mouse, frame, &world, &host, make_actions())) {
        live_pressed &= ~(InputKeyConfirm | InputKeyCancel);
        live_held &= ~(InputKeyConfirm | InputKeyCancel);
    }
}

void PollDevWatchers(DevOverlay& dev_overlay) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
    dev_overlay.PollWatchers(ms > 0 ? static_cast<u64>(ms) : 0u);
}

void FilterDevOverlayKeys(const DevOverlay& dev_overlay, bool& dev_mod_reload_pending, u32& live_held,
                          u32& live_pressed) noexcept {
    if (dev_overlay.ConsoleOpen()) {
        constexpr u32 kDevKeys = InputKeyDevOverlay | InputKeyDevConsole;
        live_held &= kDevKeys;
        live_pressed &= kDevKeys;
    }
    if (dev_mod_reload_pending) {
        dev_mod_reload_pending = false;
        live_pressed |= InputKeyReload;
    }
}

[[nodiscard]] bool PollModWatchers(Span<const std::unique_ptr<io::IFileWatcher>> watchers) {
    bool changed = false;
    for (const auto& watcher : watchers) {
        if (!watcher->PollChanges().empty()) changed = true;
    }
    return changed;
}

struct LiveAnalogSample {
    Vec2 move{};
    Vec2 look{};
    f32 trigger_l = 0.0f;
    f32 trigger_r = 0.0f;
};

[[nodiscard]] LiveAnalogSample SampleLiveAnalog(const SDLWindowPlatform& window, bool blocked) noexcept {
    if (blocked) return {};
    return {window.AnalogMove(), window.LookAxes(), window.LeftTrigger(), window.RightTrigger()};
}

} // namespace

void Client::ApplyResetBindings() {
    auto& bridge = m_sim.bridge;
    if (!bridge.reset_bindings) return;
    bridge.reset_bindings = false;
    ResetInputBindings();
    SaveInputBindings();
    bridge.last_rebind_status = "Controls reset to defaults";
    m_overlays.mod_overlay.Reclaim(bridge.frame);
    m_overlays.mod_overlay.Invalidate();
    m_sim.late_input.clear();
}

void Client::HandleRebinding() {
    auto& bridge = m_sim.bridge;
    if (bridge.rebind_action_bit == 0u) return;
    const u32 sc = m_present.window.LastPressedScancode();
    if (sc == 0u) return;
    constexpr u32 kEscapeScancode = 41u;
    if (sc == kEscapeScancode) {
        bridge.last_rebind_status = "Rebind cancelled";
    } else {
        m_present.window.ActionMap().RebindPrimaryKey(bridge.rebind_action_bit, sc);
        SaveInputBindings();
        bridge.last_rebind_status = "Bound to " + InputActionMap::ScancodeName(sc);
    }
    bridge.rebind_action_bit = 0u;
    m_overlays.mod_overlay.Reclaim(bridge.frame);
    m_overlays.mod_overlay.Invalidate();
    m_sim.late_input.clear();
}

void Client::SyncDevConsoleInput() {
    const bool open = m_overlays.dev_overlay.ConsoleOpen();
    if (open != m_session.dev_console_was_open) {
        m_session.dev_console_was_open = open;
        m_present.window.SetTextInputEnabled(open);
        (void)m_present.window.TakeTextInput();
        (void)m_present.window.DrainPressedScancodes();
        return;
    }
    if (!open) return;
    const Str text = m_present.window.TakeTextInput();
    const auto scancodes = m_present.window.DrainPressedScancodes();
    m_overlays.dev_overlay.HandleTextAndKeys(text, scancodes);
}

void Client::PollLiveInput(bool mod_live_reload, u32& suppressed) {
    auto& window = m_present.window;
    const auto& options = m_sim.options;
    const bool rebinding = m_sim.bridge.rebind_action_bit != 0u;
    if (rebinding || !window.HasFocus()) m_sim.late_input.clear();
    suppressed &= window.InputMask();
    if (rebinding) suppressed |= window.InputMask() | window.PressedMask();
    const bool block_analog = rebinding || (options.dev_mode && m_overlays.dev_overlay.ConsoleOpen());
    const LiveAnalogSample analog = SampleLiveAnalog(window, block_analog);
    u32 live_held = window.InputMask() & ~suppressed;
    u32 live_pressed = window.PressedMask() & ~suppressed;
    u32 live_repeated = block_analog ? 0u : (window.RepeatedMask() & ~suppressed);
    UpdateEditorInput(
        m_overlays.editor_workspace, window, options.vanilla, m_sim.bridge.frame, m_sim.world, m_sim.host,
        [this] { return BuildEditorActions(); }, suppressed, live_held, live_pressed);
    if (m_services.ui_backend && !m_services.mounted_screens.empty()) {
        const auto mouse = window.CurrentMouseState();
        (void)m_services.ui_backend->HandleInput(
            UIInputEvent::PointerMove(mouse.normalized_pos.x * static_cast<f32>(m_sim.bridge.width),
                                      mouse.normalized_pos.y * static_cast<f32>(m_sim.bridge.height)));
    }
    if (options.dev_mode) {
        PollDevWatchers(m_overlays.dev_overlay);
        SyncDevConsoleInput();
        FilterDevOverlayKeys(m_overlays.dev_overlay, m_session.dev_mod_reload_pending, live_held, live_pressed);
    }
    if ((mod_live_reload || options.dev_mode) && PollModWatchers(m_overlays.mod_watchers)) {
        live_pressed |= InputKeyReload;
    }
    // Keep short taps and repeat pulses until a simulation tick consumes them, including high refresh frames.
    m_sim.late_input.Publish(live_held, live_pressed, analog.move.x, analog.move.y, live_repeated, analog.look.x,
                             analog.look.y, analog.trigger_l, analog.trigger_r);
}

void Client::PresentDecoupledFrame(FixedTimestepClock& fixed_clock, f64 elapsed) {
    const auto res = fixed_clock.Advance(elapsed);
    m_sim.bridge.present_alpha = res.alpha;
    const bool editor_frozen =
        m_overlays.editor_workspace.IsOpen() && (m_overlays.editor_workspace.PlayMode() == EditorPlayMode::Edit ||
                                                 m_overlays.editor_workspace.PlayMode() == EditorPlayMode::Paused);
    if (res.sim_ticks > 0u && !editor_frozen) {
        const auto latched = m_sim.late_input.Latch(true, {});
        Step({latched, res.sim_ticks, {}, {}, {}});
        return;
    }
    ReclaimOverlays();
    SyncViewportForFrame();
    if (!m_present.media.PlayingMovie()) m_sim.host.RenderExtract(m_sim.bridge.present_alpha);
    DrawOverlays();
    m_present.renderer.DrainRetiredMeshes(m_sim.bridge);
    if (!m_present.renderer.Draw(m_sim.bridge.frame, m_session.window_size.x, m_session.window_size.y, nullptr,
                                 &m_sim.bridge)) {
        throw std::runtime_error("GPU draw failed");
    }
}

bool Client::StepOffscreenCommand(Str& line) {
    if (!std::getline(std::cin, line)) return false;
    Step(ParseCommand(line));
    ApplyResetBindings();
    FlushPcmCapture();
    PrintFrame();
    return true;
}

void Client::StepPacedFrame(FrameSchedule& schedule, FrameSchedule& present_schedule, FixedTimestepClock& fixed_clock,
                            bool decoupled_present, f64& elapsed) {
    if (decoupled_present) {
        PresentDecoupledFrame(fixed_clock, elapsed);
        (void)present_schedule.Advance(Clock::now());
        if (present_schedule.SleepDuration(Clock::now()).count() > 0) {
            std::this_thread::sleep_until(present_schedule.Deadline());
        }
        return;
    }
    const auto ticks = schedule.Advance(Clock::now());
    if (ticks) {
        const auto latched = m_sim.late_input.Latch(true, {});
        Step({latched, ticks, {}, {}, {}});
    }
    if (schedule.SleepDuration(Clock::now()).count() > 0) {
        std::this_thread::sleep_until(schedule.Deadline());
    }
}

namespace {

constexpr long kMinAutoPresentHz = 60L;
constexpr long kMaxAutoPresentHz = 360L;
constexpr i32 kMinimizedWaitMs = 100;
constexpr i32 kUnfocusedThrottleMs = 33;

[[nodiscard]] u32 ResolveTargetPresentHz(const core::RuntimePerfConfig& perf,
                                         const SDLWindowPlatform& window) noexcept {
    if (!perf.high_hz_interpolation) return perf.present_hz;
    if (perf.present_hz != 0u) return perf.present_hz;
    return static_cast<u32>(std::clamp(std::lround(window.DisplayRefreshHz()), kMinAutoPresentHz, kMaxAutoPresentHz));
}

} // namespace

void Client::Run() {
    auto& bridge = m_sim.bridge;
    const auto& options = m_sim.options;
    const auto period = std::chrono::nanoseconds{std::llround(1e9 * m_session.tick_seconds)};
    FrameSchedule schedule(Clock::now(), period);
    const auto effective_perf = bridge.perf.Effective();
    const u32 target_present_hz = ResolveTargetPresentHz(effective_perf, m_present.window);
    const bool decoupled_present =
        !options.offscreen && effective_perf.high_hz_interpolation && target_present_hz > 60u;
    if (!decoupled_present && m_sim.host.ModuleApi()) bridge.present_alpha = 1.0;
    const auto present_period =
        decoupled_present ? std::chrono::nanoseconds{std::llround(1e9 / static_cast<f64>(target_present_hz))} : period;
    FixedTimestepClock fixed_clock(m_session.tick_seconds, FrameSchedule::kCatchUpLimit);
    FrameSchedule present_schedule(Clock::now(), present_period);
    core::FrameClock frame_clock(Clock::now());
    Str line;
    u32 suppressed = 0u;
    const bool allow_bg_throttle = !options.offscreen && !options.capture_only;
    while (!bridge.request_quit && !m_present.window.ShouldClose()) {
        if (options.offscreen) {
            m_present.window.PollEvents();
            if (!StepOffscreenCommand(line)) break;
            continue;
        }
        f64 frame_dt = frame_clock.Tick(Clock::now());
        m_present.window.PollEvents(frame_dt);
        ApplyResetBindings();
        HandleRebinding();
        PollLiveInput(effective_perf.mod_live_reload, suppressed);
        const auto size = m_present.window.FramebufferSize();
        if (!size.x || !size.y) {
            // Power-efficient OS-blocking wait while minimized/occluded (zero spin-wait).
            m_present.window.WaitEventTimeoutMs(kMinimizedWaitMs);
            const auto after_wait = Clock::now();
            schedule = FrameSchedule(after_wait + period, period);
            present_schedule = FrameSchedule(after_wait + present_period, present_period);
            fixed_clock.Reset();
            frame_clock.Reset(after_wait);
            continue;
        }
        if (size != m_session.window_size) {
            m_session.window_size = size;
            SyncViewportForFrame();
        }
        StepPacedFrame(schedule, present_schedule, fixed_clock, decoupled_present, frame_dt);
        if (allow_bg_throttle && !m_present.window.HasFocus()) {
            // Throttle background presentation to 30 Hz on unfocused windows to save battery.
            m_present.window.WaitEventTimeoutMs(kUnfocusedThrottleMs);
        }
    }
}

void Client::ResetInputBindings() {
    auto& bindings = m_present.window.ActionMap();
    bindings.ResetDefaults();
    const auto* defaults = m_sim.world.Registry().ctx().find<InputDefaults>();
    if (defaults && !bindings.LoadToml(defaults->bindings)) throw std::runtime_error("invalid game controls");
}

void Client::LoadInputBindings() {
    ResetInputBindings();
    const auto path = PathFromUtf8(m_sim.options.profile) / "input.toml";
    try {
        if (fs::exists(path)) {
            const auto text = platform::ReadFile(path, 64u * 1024u);
            if (!m_present.window.ActionMap().LoadToml(text)) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "invalid input.toml, using game defaults");
            }
        }
    } catch (const std::exception& e) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, Str("failed reading input.toml: ") + e.what());
    }
    m_sim.bridge.action_binding_labels = m_present.window.ActionMap().SummaryLabels();
}

void Client::SaveInputBindings() {
    const auto path = PathFromUtf8(m_sim.options.profile) / "input.toml";
    try {
        platform::ReplaceFile(path, m_present.window.ActionMap().SerializeToml());
    } catch (const std::exception& e) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, Str("failed writing input.toml: ") + e.what());
    }
    m_sim.bridge.action_binding_labels = m_present.window.ActionMap().SummaryLabels();
}

} // namespace client
