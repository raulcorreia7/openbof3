#include <engine/core/profile.hpp>

#include "client.hpp"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <stdexcept>

namespace client {

using namespace core;
using namespace sim;

namespace {

using Clock = std::chrono::steady_clock;

bool ShouldPresentFrame(bool capture_only, bool offscreen, bool last, const Str& capture) noexcept {
    if (capture_only) return last && !capture.empty();
    return last || offscreen;
}

struct EditorStepDecision {
    bool frozen = false;
    f64 step_dt = 0.0;
};

void PrepareFrameInput(Command& cmd, bool dev_mode, ModOverlay& mod_overlay, DevOverlay& dev_overlay, Media& media) {
    if (cmd.input.pressed_mask & InputKeyReload) {
        mod_overlay.Invalidate();
        if (dev_mode) dev_overlay.NoteModReload();
    }
    if (media.ShouldSkip(cmd.input)) {
        media.SkipMovie();
        cmd.input = {};
    }
}

[[nodiscard]] EditorStepDecision ResolveEditorStep(EditorWorkspace& ws, f64 base_tick_seconds) noexcept {
    if (!ws.IsOpen()) return {false, base_tick_seconds};
    const EditorPlayMode edit_mode = ws.PlayMode();
    if (edit_mode == EditorPlayMode::Edit || edit_mode == EditorPlayMode::Paused) return {true, 0.0};
    const f64 step_dt = base_tick_seconds * static_cast<f64>(ws.TimeScale());
    if (edit_mode == EditorPlayMode::Stepping) (void)ws.ConsumeStepTick();
    return {false, step_dt};
}

} // namespace

void Client::HandleHostCommands(Command& cmd) {
    auto& host = m_sim.host;
    auto& bridge = m_sim.bridge;
    const auto& options = m_sim.options;
    const auto* module = host.ModuleApi();
    const bool reloadable =
        module ? (module->flags & contract::kModuleFlagHotReloadable) != 0 : bridge.frame.reload_safe;
    if ((cmd.input.pressed_mask & InputKeyReloadGame) && reloadable) {
        ReclaimOverlays();
        m_overlays.mod_overlay.Invalidate();
        m_sim.late_input.clear();
        cmd.input = {};
        const auto reload_start = Clock::now();
        const bool ok = host.PollHotReload() || host.ReloadDynamic(options.game);
        const f64 elapsed_ms = std::chrono::duration<f64, std::milli>(Clock::now() - reload_start).count();
        constexpr usize kReloadDetailBufBytes = 64u;
        char detail_buf[kReloadDetailBufBytes]{};
        std::snprintf(detail_buf, sizeof(detail_buf), ok ? "F5 reload (%.1f ms)" : "F5 reload rejected (%.1f ms)",
                      elapsed_ms);
        if (options.dev_mode) m_overlays.dev_overlay.NoteGameReload(ok, detail_buf);
        constexpr f32 kReloadNoticeTtlSec = 3.0f;
        constexpr u8 kReloadNoticePriority = 2u;
        using core::operator""_id;
        (void)m_services.notifications.Push({ok ? NotificationSeverity::Success : NotificationSeverity::Error,
                                             "hotreload.game"_id, "Game Module", detail_buf, kReloadNoticeTtlSec,
                                             kReloadNoticePriority, true});
        if (!ok) {
            if (!host.IsLoaded()) throw std::runtime_error("game module reload failed");
            std::cerr << "Reload rejected. Continuing with the previous game module.\n";
        }
    }
    if (cmd.input.pressed_mask & InputKeyReload) {
        PerformAtomicHotSwap();
    }
    if (cmd.input.pressed_mask & InputKeyShare) {
        Report("Player diagnostic");
        ++m_session.shares;
    }
    if (cmd.input.pressed_mask & InputKeyEscape) cmd.input.pressed_mask |= InputKeyCancel;
    if (cmd.input.held_mask & InputKeyEscape) cmd.input.held_mask |= InputKeyCancel;
}

void Client::PresentFrameWithOverlay(const Command& cmd, bool extract_game, bool take_screenshot, cstr error_msg) {
    SyncViewportForFrame();
    if (extract_game && !m_present.media.PlayingMovie()) m_sim.host.RenderExtract(m_sim.bridge.present_alpha);
    if (take_screenshot) Screenshot();
    DrawOverlays();
    m_present.renderer.SetPostConfig(m_services.nextgen.EffectivePostConfig());
    m_present.renderer.DrainRetiredMeshes(m_sim.bridge);
    if (!m_present.renderer.Draw(m_sim.bridge.frame, m_session.window_size.x, m_session.window_size.y,
                                 cmd.capture.empty() ? nullptr : cmd.capture.c_str(), &m_sim.bridge))
        throw std::runtime_error(error_msg);
}

void Client::PresentSingleFrame(const Command& cmd, bool last, bool snapshot, Clock::time_point frame_start) {
    if (snapshot && last) Screenshot();
    if (m_sim.options.dev_mode) {
        const f64 ms = std::chrono::duration<f64, std::milli>(Clock::now() - frame_start).count();
        m_overlays.dev_overlay.RecordFrame(ms, 1u, m_sim.bridge.frame);
    }
    if (m_overlays.editor_workspace.IsOpen()) {
        const f64 ms = std::chrono::duration<f64, std::milli>(Clock::now() - frame_start).count();
        m_overlays.editor_workspace.RecordFrame(ms, 1u, m_sim.bridge.frame);
    }
    DrawOverlays();
    m_present.renderer.SetPostConfig(m_services.nextgen.EffectivePostConfig());
    const cstr capture_path = last && !cmd.capture.empty() ? cmd.capture.c_str() : nullptr;
    m_present.renderer.DrainRetiredMeshes(m_sim.bridge);
    if (!m_present.renderer.Draw(m_sim.bridge.frame, m_session.window_size.x, m_session.window_size.y, capture_path,
                                 &m_sim.bridge))
        throw std::runtime_error("GPU draw or capture failed");
    ENGINE_PROFILE_FRAME_MARK();
}

void Client::RunSingleFrame(Command& cmd, bool last, bool fast, bool snapshot) {
    ENGINE_PROFILE_ZONE_NAMED("client_frame");
    m_core.memory.BeginFrame();
    SyncViewportForFrame();
    const auto frame_start = Clock::now();
    const auto& options = m_sim.options;
    auto& bridge = m_sim.bridge;
    const bool take_snapshot = snapshot && last;
    const bool present = ShouldPresentFrame(options.capture_only, options.offscreen, last, cmd.capture);
    const bool extract = present || take_snapshot;
    ReclaimOverlays();
    PrepareFrameInput(cmd, options.dev_mode, m_overlays.mod_overlay, m_overlays.dev_overlay, m_present.media);
    if (!m_present.media.PresentOpening(bridge.frame, m_session.tick_seconds, bridge.width, bridge.height)) {
        const auto decision = ResolveEditorStep(m_overlays.editor_workspace, m_session.tick_seconds);
        if (decision.frozen) {
            if (present) {
                PresentFrameWithOverlay(cmd, extract, take_snapshot, "editor frame presentation failed");
                const f64 ms = std::chrono::duration<f64, std::milli>(Clock::now() - frame_start).count();
                m_overlays.editor_workspace.RecordFrame(ms, 0u, bridge.frame);
            }
            return;
        }
        TickGame(cmd.input, decision.step_dt, fast, extract);
    }
    cmd.input.pressed_mask = 0;
    cmd.input.repeated_mask = 0;
    // Offscreen scripts exercise each draw. A delayed window presents the latest tick.
    if (bridge.request_quit || !extract) return;
    if (!present) {
        if (take_snapshot) Screenshot();
        return;
    }
    PresentSingleFrame(cmd, last, snapshot, frame_start);
}

void Client::RunCommandFrames(Command& cmd, bool fast, bool snapshot) {
    for (u32 i = 0; i < cmd.frames; ++i) {
        RunSingleFrame(cmd, i + 1 == cmd.frames, fast, snapshot);
        if (m_sim.bridge.request_quit) break;
    }
}

void Client::HandleDevCommand(Command& cmd) {
    if (!m_sim.options.dev_mode) {
        std::cerr << "DEV command ignored (start with --dev-mode)\n";
        PresentFrameWithOverlay(cmd, true, false, "frame presentation failed");
        return;
    }
    const Str result = m_overlays.dev_overlay.ExecuteCommand(cmd.dev_command);
    if (!result.empty()) std::cerr << "DEV " << result << '\n';
    if (m_session.dev_mod_reload_pending) {
        m_session.dev_mod_reload_pending = false;
        cmd = {};
        cmd.input.pressed_mask = InputKeyReload;
        cmd.frames = 1u;
        RunCommandFrames(cmd, false, false);
        return;
    }
    if (m_session.pending_dev_steps > 0u) {
        const u32 count = m_session.pending_dev_steps;
        m_session.pending_dev_steps = 0u;
        cmd = {};
        cmd.frames = count;
        RunCommandFrames(cmd, false, false);
        return;
    }
    PresentFrameWithOverlay(cmd, true, false, "dev command presentation failed");
}

void Client::Step(Command cmd) {
    ReclaimOverlays();
    if (!cmd.dev_command.empty()) {
        HandleDevCommand(cmd);
        return;
    }
    if (!cmd.editor_command.empty()) {
        HandleEditorCommand(cmd);
        return;
    }
    if (m_sim.options.dev_mode) m_overlays.dev_overlay.ConsumeInput(cmd.input);
    HandleHostCommands(cmd);
    if (m_overlays.mod_overlay.Consume(cmd.input, m_sim.world.Registry().ctx().find<ModOptions>())) {
        PresentFrameWithOverlay(cmd, true, false, "mod overlay presentation failed");
        return;
    }
    if (cmd.input.pressed_mask & InputKeyPause) m_session.paused = !m_session.paused;
    const bool single = (cmd.input.pressed_mask & InputKeyFrameStep) != 0;
    if (single) m_session.paused = true;
    const bool snapshot = (cmd.input.pressed_mask & InputKeyScreenshot) != 0;
    const bool fast = !m_sim.options.vanilla && !m_session.paused && !m_present.media.PlayingMovie() &&
                      (cmd.input.held_mask & InputKeyFastForward) != 0;
    constexpr u32 kHostKeys = InputKeyPause | InputKeyFrameStep | InputKeyFastForward | InputKeyScreenshot;
    cmd.input.held_mask &= ~kHostKeys;
    cmd.input.pressed_mask &= ~kHostKeys;
    cmd.input.repeated_mask &= ~kHostKeys;
    if (m_session.paused && !single) {
        PresentFrameWithOverlay(cmd, true, snapshot, "paused frame presentation failed");
        return;
    }
    if (single) cmd.frames = 1;
    if (fast) cmd.frames *= m_sim.options.fast_forward;
    RunCommandFrames(cmd, fast, snapshot);
}

} // namespace client
