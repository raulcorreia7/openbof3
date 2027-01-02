#include <engine/client/render/frame_pacer.hpp>
#include <engine/core/clock.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/fs/files.hpp>

#include "client.hpp"
#include "client_replay.hpp"
#include "dev_script_runner.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace client {

using namespace core;
using namespace sim;

[[nodiscard]] Expected<u64, Str> ReloadHostMountsAndMods(io::AsyncVFS& vfs, sim::GameHost& host,
                                                         const Options& options);

namespace {

using core::PathFromUtf8;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

struct LiveAnalogSample {
    Vec2 move{};
    Vec2 look{};
    f32 trigger_l = 0.0f;
    f32 trigger_r = 0.0f;
};

[[nodiscard]] LiveAnalogSample SampleLiveAnalog(const ClientWindow& window, bool blocked) noexcept {
    if (blocked) return {};
    return {window.AnalogMove(), window.LookAxes(), window.LeftTrigger(), window.RightTrigger()};
}

constexpr long kMinAutoPresentHz = 60L;
constexpr long kMaxAutoPresentHz = 360L;
constexpr i32 kMinimizedWaitMs = 100;
constexpr i32 kUnfocusedThrottleMs = 33;
constexpr f64 kDefaultDisplayHz = 60.0;

struct ActiveRunLoopState {
    Clock::time_point origin = Clock::now();
    FocusInputGuard input_guard{};
    FramePacer frame_pacer{};
    f64 now_sec = 0.0;
    f64 display_hz = kDefaultDisplayHz;
    bool vrr_hint = false;
    bool driver_paced = false;
};

thread_local ActiveRunLoopState* active_run_state = nullptr;

class ScopedRunLoopState final {
public:
    explicit ScopedRunLoopState(ActiveRunLoopState& state) noexcept : m_prev(active_run_state) {
        active_run_state = &state;
    }
    ~ScopedRunLoopState() { active_run_state = m_prev; }
    ScopedRunLoopState(const ScopedRunLoopState&) = delete;
    ScopedRunLoopState& operator=(const ScopedRunLoopState&) = delete;

private:
    ActiveRunLoopState* m_prev = nullptr;
};

[[nodiscard]] f64 ElapsedSeconds(Clock::time_point origin, Clock::time_point now) noexcept {
    return std::chrono::duration<f64>(now - origin).count();
}

[[nodiscard]] bool IsVrrHintActive(const ClientWindow& window) noexcept {
    const auto mode = window.CurrentVSyncMode();
    return mode == platform::VSyncMode::Adaptive;
}

[[nodiscard]] u32 ResolveTargetPresentHz(const core::RuntimePerfConfig& perf, const ClientWindow& window) noexcept {
    if (!perf.high_hz_interpolation) return perf.present_hz;
    if (perf.present_hz != 0u) return perf.present_hz;
    return static_cast<u32>(std::clamp(std::lround(window.DisplayRefreshHz()), kMinAutoPresentHz, kMaxAutoPresentHz));
}

} // namespace

void Client::ApplyResetBindings() {
    auto& bridge = m_sim.bridge;
    if (!bridge.reset_bindings) return;
    bridge.reset_bindings = false;
    ResetInputBindings();
    SaveInputBindings();
    bridge.last_rebind_status = "Controls reset to defaults";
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
    m_sim.late_input.clear();
}

void PublishGuardedLiveInput(ClientWindow& window, LateLatchInput& late_input, ActiveRunLoopState& run_state,
                             bool rebinding, bool minimized, u32& suppressed) noexcept {
    const auto filtered =
        run_state.input_guard.Update(window.HasFocus(), minimized, window.GamepadReconnectGeneration(),
                                     window.InputMask(), window.PressedMask(), window.RepeatedMask());
    if (filtered.cleared || rebinding) late_input.clear();
    if (rebinding) run_state.input_guard.SuppressMask(window.InputMask() | window.PressedMask());
    suppressed = run_state.input_guard.SuppressedMask();
    const bool blocked = rebinding || filtered.cleared || !window.HasFocus() || minimized;
    const LiveAnalogSample analog = SampleLiveAnalog(window, blocked);
    late_input.Publish(blocked ? 0u : filtered.held, blocked ? 0u : filtered.pressed, analog.move.x, analog.move.y,
                       blocked ? 0u : filtered.repeated, analog.look.x, analog.look.y, analog.trigger_l,
                       analog.trigger_r);
}

void Client::QueueWidgetEvent(const ui::ModWidgetEvent& event) {
    if (!m_present.mod_gui.IsEventCurrent(event)) return;
    Str value;
    AppendFloat(value, event.numeric_value);
    const auto kind =
        event.kind == ui::ModWidgetEventKind::Click ? OverlayAction::Kind::Click : OverlayAction::Kind::ValueChanged;
    m_present.widget_actions.push_back(
        {"mod_widgets", event.widget_id, std::move(value), kind, event.owner_pack, event.generation});
}

void Client::ForwardOverlayPointer() {
    using Kind = OverlayInputEvent::Kind;
    auto* host = m_present.overlay_host.get();
    const bool active = host && host->HasActiveDocument();
    if (!active && m_present.widgets.empty()) return;
    const auto mouse = m_present.window.CurrentMouseState();
    const auto& spaces = m_present.spaces;
    const auto screen = mouse.normalized_pos * Vec2{spaces.platform_res};
    const auto [pixels, point, inside] = MapOverlayPointer(screen, OverlayRect(), spaces.client_res);
    const bool pressed = (mouse.pressed_buttons & kMouseButtonLeft) != 0u;
    const bool held = (mouse.held_buttons & kMouseButtonLeft) != 0u;
    auto& gui = m_present.mod_gui;
    // Clicks in the bars still consume their mapped confirm edge, but have no UI target.
    if (pressed) m_present.pointer_edges |= InputKeyConfirm;
    if (inside && pressed) {
        const auto event = gui.HandlePointerDown(point.x, point.y);
        m_present.mod_pointer = event.has_value();
        if (event) QueueWidgetEvent(*event);
        m_present.pointer_down = true;
    } else if (m_present.mod_pointer) {
        if (const auto event = gui.HandlePointerMove(point.x, point.y)) QueueWidgetEvent(*event);
    }
    if (active && !m_present.mod_pointer) {
        if (pressed || m_present.pointer_position != pixels) {
            host->ForwardInput({Kind::Move, static_cast<i32>(pixels.x), static_cast<i32>(pixels.y)});
            m_present.pointer_position = pixels;
        }
        if (inside && pressed) host->ForwardInput({Kind::Press});
        if (!held && m_present.pointer_down) host->ForwardInput({Kind::Release});
        if (mouse.wheel_y != 0) {
            if (inside) host->ForwardInput({.kind = Kind::Scroll, .wheel = -static_cast<f32>(mouse.wheel_y)});
            m_present.pointer_edges |= mouse.wheel_y > 0 ? InputKeyUp : InputKeyDown;
        }
        if (m_present.window.TextInputEnabled()) {
            const auto text = m_present.window.TakeTextInput();
            if (!text.empty()) host->ForwardInput({.kind = Kind::Text, .text = text});
        }
    }
    if (!held) {
        gui.HandlePointerUp();
        m_present.pointer_down = false;
        m_present.mod_pointer = false;
    }
}

void Client::ForwardOverlayInput(sim::InputSnapshot& input) {
    using Kind = OverlayInputEvent::Kind;
    const auto pointer_edges = std::exchange(m_present.pointer_edges, 0u);
    // Pointer edges may arrive between simulation ticks. Publish each event for one tick.
    m_present.pending_actions.clear();
    const bool focused = m_sim.options.offscreen || m_present.window.HasFocus();
    if (focused && (input.pressed_mask & InputKeyMods) && !m_present.media.PlayingMovie() &&
        HandleHostUiAction({.action_id = m_present.settings_open ? "settings-close" : "settings.open"})) {
        input.pressed_mask &= ~InputKeyMods;
        input.held_mask &= ~InputKeyMods;
        input.repeated_mask &= ~InputKeyMods;
        return;
    }
    if ((!OverlayEnabled() && !m_present.settings_open) || !focused) {
        m_present.widget_actions.clear();
        m_present.pointer_down = false;
        m_present.mod_pointer = false;
        m_present.mod_gui.HandlePointerUp();
        if (m_present.overlay_host) (void)m_present.overlay_host->DrainActions();
        return;
    }
    auto* host = m_present.overlay_host.get();
    input.pressed_mask &= ~pointer_edges;
    const auto edges = input.pressed_mask | input.repeated_mask;
    const ui::UiInputDecision routing = m_present.ui_router.EvaluateInputRouting();
    if (host && host->HasActiveDocument()) {
        if (routing.cancel_pops_top && (edges & InputKeyCancel) != 0u) {
            if (routing.focused_screen_id == "settings_and_mods" &&
                HandleHostUiAction({.action_id = "settings-back"})) {
                input.pressed_mask &= ~InputKeyCancel;
                input.repeated_mask &= ~InputKeyCancel;
                return;
            }
            if (const auto popped = m_present.ui_router.PopTopCancelable(); popped.has_value()) {
                if (m_present.preview.Active()) ApplyPreviewAction({.action_id = "preview-discard"});
                m_present.ui_router.SyncToHost(*host);
                input.pressed_mask &= ~InputKeyCancel;
                input.repeated_mask &= ~InputKeyCancel;
                if (!sim::IsResimulating()) m_present.haptics.Trigger(HapticCueKind::UiTick);
                return;
            }
        }
        constexpr std::pair<u32, Kind> kNavigation[] = {
            {InputKeyUp, Kind::Up},           {InputKeyDown, Kind::Down},    {InputKeyLeft, Kind::Left},
            {InputKeyRight, Kind::Right},     {InputKeyNext, Kind::Next},    {InputKeyPrevious, Kind::Previous},
            {InputKeyConfirm, Kind::Confirm}, {InputKeyCancel, Kind::Cancel}};
        for (const auto& [key, kind] : kNavigation)
            if ((edges & key) != 0u) host->ForwardInput({kind});
        if (m_present.preview.Active() && (edges & InputKeyCancel) != 0u)
            ApplyPreviewAction({.action_id = "preview-discard"});
        for (auto& action : host->DrainActions()) {
            if (HandleHostUiAction(action)) continue;
            ApplyPreviewAction(action);
            m_present.pending_actions.push_back(std::move(action));
        }
        if (routing.consume_gameplay_input) {
            constexpr u32 kUiConsumedKeys = InputKeyUp | InputKeyDown | InputKeyLeft | InputKeyRight | InputKeyConfirm |
                                            InputKeyCancel | InputKeyNext | InputKeyPrevious | InputKeyMenu;
            input.held_mask &= ~kUiConsumedKeys;
            input.pressed_mask &= ~kUiConsumedKeys;
            input.repeated_mask &= ~kUiConsumedKeys;
        }
    } else if (!m_present.widgets.empty()) {
        auto& gui = m_present.mod_gui;
        if ((edges & (InputKeyNext | InputKeyPrevious)) != 0u) gui.HandleFocusNext((edges & InputKeyPrevious) != 0u);
        if ((edges & InputKeyConfirm) != 0u) {
            if (const auto event = gui.HandleConfirm()) QueueWidgetEvent(*event);
        }
    }
    for (auto& action : m_present.widget_actions)
        if (m_present.mod_gui.IsOwnerCurrent(action.owner_pack, action.generation))
            m_present.pending_actions.push_back(std::move(action));
    m_present.widget_actions.clear();
    if (!m_present.pending_actions.empty()) {
        if (!sim::IsResimulating()) m_present.haptics.Trigger(HapticCueKind::UiTick);
        input.pressed_mask &= ~InputKeyConfirm;
        input.repeated_mask &= ~InputKeyConfirm;
    }
}

void Client::PollLiveInput(u32& suppressed) {
    auto& window = m_present.window;
    const bool rebinding = m_sim.bridge.rebind_action_bit != 0u;
    const auto fb_size = window.FramebufferSize();
    const bool minimized = (fb_size.x == 0u || fb_size.y == 0u);
    if (!rebinding && !minimized && window.HasFocus() && OverlayEnabled()) ForwardOverlayPointer();
    if (active_run_state != nullptr) {
        PublishGuardedLiveInput(window, m_sim.late_input, *active_run_state, rebinding, minimized, suppressed);
        return;
    }
    if (rebinding || !window.HasFocus() || minimized) m_sim.late_input.clear();
    suppressed &= window.InputMask();
    if (rebinding) suppressed |= window.InputMask() | window.PressedMask();
    const LiveAnalogSample analog = SampleLiveAnalog(window, rebinding);
    const u32 live_held = window.InputMask() & ~suppressed;
    const u32 live_pressed = window.PressedMask() & ~suppressed;
    const u32 live_repeated = rebinding ? 0u : (window.RepeatedMask() & ~suppressed);
    m_sim.late_input.Publish(live_held, live_pressed, analog.move.x, analog.move.y, live_repeated, analog.look.x,
                             analog.look.y, analog.trigger_l, analog.trigger_r);
}

void Client::PresentDecoupledFrame(FixedTimestepClock& fixed_clock, f64 elapsed) {
    u32 sim_ticks = 0u;
    if (active_run_state != nullptr) {
        const PacedPlan plan = active_run_state->frame_pacer.PlanNextFrame(
            active_run_state->now_sec, active_run_state->display_hz, active_run_state->vrr_hint);
        sim_ticks = plan.sim_ticks;
        m_sim.bridge.present_alpha = plan.motion_alpha;
    } else {
        const auto res = fixed_clock.Advance(elapsed);
        sim_ticks = res.sim_ticks;
        m_sim.bridge.present_alpha = res.alpha;
    }
    if (sim_ticks > 0u) {
        const auto latched = m_sim.late_input.Latch(true, {});
        Step({latched, sim_ticks, {}, {}, {}});
        return;
    }
    SyncViewportForFrame();
    if (!m_present.media.PlayingMovie()) ExtractGameFrame();
    ScopedOverlayDraw overlay{m_sim.bridge.frame};
    RenderOverlay(overlay, true);
    m_present.renderer.DrainRetiredMeshes(m_sim.bridge);
    if (!m_present.renderer.Draw(m_sim.bridge.frame, m_session.window_size.x, m_session.window_size.y, nullptr,
                                 &m_sim.bridge)) {
        throw std::runtime_error("GPU draw failed");
    }
}

bool Client::StepOffscreenCommand(Str& line) {
    if (!std::getline(std::cin, line)) return false;
    Command cmd = ParseCommand(line);
    const bool single_frame_press =
        (cmd.frames == 1u) && (cmd.input.pressed_mask != 0u) && cmd.dev_command.empty() && cmd.editor_command.empty();
    const Str deferred_capture = single_frame_press ? cmd.capture : Str{};
    Step(std::move(cmd));
    // If a 1-frame button press landed on a non-stepping 60Hz sub-step of a 30Hz sim tick,
    // advance one latch follow-up sub-step so the press takes effect immediately and is never dropped.
    if (single_frame_press && !m_sim.bridge.request_quit && HasPendingClientSubstepInput(*this)) {
        Command settle{};
        settle.frames = 1u;
        settle.capture = deferred_capture;
        Step(std::move(settle));
    }
    ApplyResetBindings();
    FlushPcmCapture();
    PrintFrame();
    NotifyClientWatchdogBeat(*this);
    return true;
}

void Client::StepPacedFrame(FrameSchedule& schedule, FrameSchedule& present_schedule, FixedTimestepClock& fixed_clock,
                            bool decoupled_present, f64& elapsed) {
    if (decoupled_present) {
        const bool synced = active_run_state && active_run_state->driver_paced;
        const auto start = Clock::now();
        present_schedule.BeginPresentation(start);
        PresentDecoupledFrame(fixed_clock, elapsed);
        // A slower explicit cap still needs software pacing on a synchronized swapchain.
        if (!synced && present_schedule.Deadline() > Clock::now()) {
            core::SleepPreciseUntil(present_schedule.Deadline());
        }
        return;
    }
    const auto ticks = schedule.Advance(Clock::now());
    if (ticks) {
        const auto latched = m_sim.late_input.Latch(true, {});
        Step({latched, ticks, {}, {}, {}});
    }
    const auto after_step = Clock::now();
    if (schedule.SleepDuration(after_step).count() > 0) {
        core::SleepPreciseUntil(schedule.Deadline());
    }
}

void UpdateRunLoopCadence(ActiveRunLoopState& run_state, Clock::time_point frame_now,
                          const core::RuntimePerfConfig& effective_perf, const ClientWindow& window) noexcept {
    run_state.now_sec = ElapsedSeconds(run_state.origin, frame_now);
    const u32 live_present_hz = ResolveTargetPresentHz(effective_perf, window);
    run_state.display_hz = live_present_hz > 0u ? static_cast<f64>(live_present_hz) : kDefaultDisplayHz;
    const f64 refresh = window.DisplayRefreshHz();
    run_state.driver_paced = window.CurrentVSyncMode() == platform::VSyncMode::On && refresh > 0.0 &&
                             (effective_perf.present_hz == 0u || std::round(refresh) <= live_present_hz);
    if (run_state.driver_paced) run_state.display_hz = refresh;
    run_state.vrr_hint = IsVrrHintActive(window);
}

void Client::PollLiveHotReload() {
    if (m_sim.options.vanilla || !m_session.hot_reload_watcher.Active()) return;
    const HotReloadDispatch dispatch = m_session.hot_reload_watcher.PollEvents();
    if (!dispatch.Any()) return;

    const auto& options = m_sim.options;
    if (dispatch.reload_game_module) {
        const auto* module = m_sim.host.ModuleApi();
        const bool reloadable = module != nullptr ? (module->flags & contract::kModuleFlagHotReloadable) != 0u
                                                  : m_sim.bridge.frame.reload_safe;
        if (reloadable) {
            m_sim.late_input.clear();
            const bool ok = m_sim.host.PollHotReload() || m_sim.host.ReloadDynamic(options.game);
            if (!ok) {
                ENGINE_LOG_CH_WARN(core::LogChannel::HotReload,
                                   "live game module hot-reload rejected; keeping previous module");
            }
        }
    }
    if (dispatch.reload_mods_and_assets && options.launch_policy.allow_mods) {
        if (auto reloaded = ReloadHostMountsAndMods(m_core.vfs, m_sim.host, options); !reloaded) {
            ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "live mod/asset reload rejected: " + reloaded.error());
        } else {
            m_sim.rewind.InvalidateHistory();
            if (const auto ext_res = m_present.renderer.ReloadSpriteExtensions(m_core.vfs.Snapshot()); !ext_res) {
                ENGINE_LOG_CH_WARN(core::LogChannel::HotReload,
                                   "live sprite extensions reload warning: " + ext_res.error());
            }
            if (m_present.overlay_host && options.ui_document.empty()) {
                LoadSettingsTranslations();
                m_present.settings_ui.SyncViewModel(*m_present.overlay_host);
                LoadPackOverlayScreens();
                m_present.ui_router.SyncToHost(*m_present.overlay_host);
            }
        }
    }
    if (dispatch.reload_shaders) {
        if (!m_present.renderer.ReloadShaders()) {
            ENGINE_LOG_CH_WARN(core::LogChannel::HotReload,
                               Str{"live shader reload rejected: "} + Str{m_present.renderer.LastShaderError()});
        }
    }
}

void Client::Run() {
    auto& bridge = m_sim.bridge;
    const auto& options = m_sim.options;
    if (HasActiveClientDevRunner(*this)) {
        if (m_sim.host.ModuleApi()) bridge.present_alpha = 1.0;
        RunClientDevRunner(*this, options, m_sim.host, bridge, m_present.window);
        FlushPcmCapture();
        return;
    }
    const bool scripted_run = !options.replay_crash_dir.empty() || !options.input_script.empty();
    if (HasActiveClientReplay(*this) || scripted_run) {
        if (m_sim.host.ModuleApi()) bridge.present_alpha = 1.0;
        Command replay_cmd{};
        while (HasActiveClientReplay(*this) && !bridge.request_quit && !m_present.window.ShouldClose() &&
               !ClientReplayReachedFrameLimit(*this)) {
            m_present.window.PollEvents();
            if (!StepClientReplayCommand(*this, bridge, replay_cmd)) break;
            const bool emit_frame = !replay_cmd.dev_command.empty() || !replay_cmd.capture.empty();
            Step(std::move(replay_cmd));
            ApplyResetBindings();
            FlushPcmCapture();
            NotifyClientWatchdogBeat(*this);
            if (options.offscreen && emit_frame) PrintFrame();
            replay_cmd = {};
        }
        FinishClientRoute(*this, bridge);
        // Empty scripted runs (--replay-crash / --input) never fall through to block on stdin.
        while (!HasActiveClientReplay(*this) && options.max_frames > 0u && !bridge.request_quit &&
               !m_present.window.ShouldClose() && !ClientReplayReachedFrameLimit(*this)) {
            Command idle{};
            idle.frames = 1u;
            Step(std::move(idle));
            ApplyResetBindings();
            FlushPcmCapture();
            NotifyClientWatchdogBeat(*this);
        }
        if (options.offscreen) {
            FlushPcmCapture();
            PrintFrame();
        }
        return;
    }

    const auto run_origin = Clock::now();
    const auto period = std::chrono::nanoseconds{std::llround(1e9 * m_session.tick_seconds)};
    FrameSchedule schedule(run_origin, period);
    const auto effective_perf = bridge.perf.Effective();
    const u32 target_present_hz = ResolveTargetPresentHz(effective_perf, m_present.window);
    const bool decoupled_present =
        !options.offscreen && effective_perf.high_hz_interpolation && target_present_hz > 60u;
    if (!decoupled_present && m_sim.host.ModuleApi()) bridge.present_alpha = 1.0;
    const auto present_period =
        decoupled_present ? std::chrono::nanoseconds{std::llround(1e9 / static_cast<f64>(target_present_hz))} : period;
    FixedTimestepClock fixed_clock(m_session.tick_seconds, FrameSchedule::kCatchUpLimit);
    FrameSchedule present_schedule(run_origin, present_period);
    core::FrameClock frame_clock(run_origin);
    ActiveRunLoopState run_state{};
    run_state.origin = run_origin;
    UpdateRunLoopCadence(run_state, run_origin, effective_perf, m_present.window);
    run_state.frame_pacer.Configure(m_session.tick_seconds, FrameSchedule::kCatchUpLimit);
    run_state.frame_pacer.Reset(0.0, run_state.display_hz);
    ScopedRunLoopState run_scope(run_state);
    Str line;
    u32 suppressed = 0u;
    const bool allow_bg_throttle = !options.offscreen && !options.capture_only;
    while (!bridge.request_quit && !m_present.window.ShouldClose() && !ClientReplayReachedFrameLimit(*this)) {
        if (options.offscreen) {
            m_present.window.PollEvents();
            PollLiveHotReload();
            if (!StepOffscreenCommand(line)) {
                if (options.max_frames > 0u && !ClientReplayReachedFrameLimit(*this)) {
                    Command idle{};
                    idle.frames = 1u;
                    Step(std::move(idle));
                    ApplyResetBindings();
                    FlushPcmCapture();
                    NotifyClientWatchdogBeat(*this);
                    continue;
                }
                break;
            }
            continue;
        }
        const auto frame_now = Clock::now();
        f64 frame_dt = frame_clock.Tick(frame_now);
        UpdateRunLoopCadence(run_state, frame_now, effective_perf, m_present.window);
        m_present.window.PollEvents(frame_dt);
        PollLiveHotReload();
        ApplyResetBindings();
        HandleRebinding();
        PollLiveInput(suppressed);
        const auto size = m_present.window.FramebufferSize();
        if (!size.x || !size.y) {
            m_present.window.WaitEventTimeoutMs(kMinimizedWaitMs);
            const auto after_wait = Clock::now();
            schedule = FrameSchedule(after_wait + period, period);
            present_schedule = FrameSchedule(after_wait, present_period);
            fixed_clock.Reset();
            frame_clock.Reset(after_wait);
            run_state.frame_pacer.Reset(ElapsedSeconds(run_origin, after_wait), run_state.display_hz);
            continue;
        }
        if (size != m_session.window_size) {
            m_session.window_size = size;
            m_present.overlay_frame.InvalidateCache();
            SyncViewportForFrame();
        }
        StepPacedFrame(schedule, present_schedule, fixed_clock, decoupled_present, frame_dt);
        NotifyClientWatchdogBeat(*this);
        const bool live_audio_active = !options.mute_audio && m_present.media.IsAudioActive();
        if (allow_bg_throttle && !live_audio_active && !m_present.window.HasFocus()) {
            m_present.window.WaitEventTimeoutMs(kUnfocusedThrottleMs);
        }
    }
}

void Client::ResetInputBindings() {
    auto& bindings = m_present.window.ActionMap();
    bindings.ResetDefaults();
    const auto* defaults = m_sim.input_defaults ? &*m_sim.input_defaults : nullptr;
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
