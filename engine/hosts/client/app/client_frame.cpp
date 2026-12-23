#include <engine/base/profile.hpp>

#include "client.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace client {

using namespace core;
using namespace sim;

namespace {

using Clock = std::chrono::steady_clock;

bool ShouldPresentFrame(bool capture_only, bool offscreen, bool has_retro, bool last, const Str& capture) noexcept {
    if (capture_only) return last && !capture.empty();
    return last || (offscreen && !has_retro);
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
        const bool ok = host.ReloadDynamic(options.game);
        if (options.dev_mode) m_overlays.dev_overlay.NoteGameReload(ok, ok ? "F5 reload" : "reload rejected");
        constexpr f32 kReloadNoticeTtlSec = 3.0f;
        constexpr u8 kReloadNoticePriority = 2u;
        using core::operator""_id;
        (void)m_services.notifications.Push({ok ? NotificationSeverity::Success : NotificationSeverity::Error,
                                             "hotreload.game"_id, "Game Module", ok ? "Reloaded" : "Reload rejected",
                                             kReloadNoticeTtlSec, kReloadNoticePriority, true});
        if (!ok) {
            if (!host.IsLoaded()) throw std::runtime_error("game module reload failed");
            std::cerr << "Reload rejected. Continuing with the previous game module.\n";
        }
    }
    if (cmd.input.pressed_mask & InputKeyShare) {
        Report("Player diagnostic");
        ++m_session.shares;
    }
    if (cmd.input.pressed_mask & InputKeyEscape) cmd.input.pressed_mask |= InputKeyCancel;
    if (cmd.input.held_mask & InputKeyEscape) cmd.input.held_mask |= InputKeyCancel;
}

void Client::PresentFrameWithOverlay(const Command& cmd, bool extract_game, bool take_screenshot, cstr error_msg) {
    if (extract_game && !m_present.retro && !m_present.media.PlayingMovie())
        m_sim.host.RenderExtract(m_sim.bridge.present_alpha);
    if (take_screenshot) Screenshot();
    DrawOverlays();
    if (!m_present.renderer.Draw(m_sim.bridge.frame, m_sim.bridge.width, m_sim.bridge.height,
                                 cmd.capture.empty() ? nullptr : cmd.capture.c_str()))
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
    const cstr capture_path = last && !cmd.capture.empty() ? cmd.capture.c_str() : nullptr;
    if (!m_present.renderer.Draw(m_sim.bridge.frame, m_sim.bridge.width, m_sim.bridge.height, capture_path))
        throw std::runtime_error("GPU draw or capture failed");
    ENGINE_PROFILE_FRAME_MARK();
}

void Client::RunSingleFrame(Command& cmd, bool last, bool fast, bool snapshot) {
    ENGINE_PROFILE_ZONE_NAMED("client_frame");
    const auto frame_start = Clock::now();
    const auto& options = m_sim.options;
    auto& bridge = m_sim.bridge;
    const bool present =
        ShouldPresentFrame(options.capture_only, options.offscreen, m_present.retro.has_value(), last, cmd.capture);
    const bool extract = present || (snapshot && last);
    ReclaimOverlays();
    if (cmd.input.pressed_mask & InputKeyReload) {
        m_overlays.mod_overlay.Invalidate();
        if (options.dev_mode) m_overlays.dev_overlay.NoteModReload();
    }
    if (m_present.media.ShouldSkip(cmd.input)) {
        m_present.media.SkipMovie();
        cmd.input = {};
    }
    if (!m_present.media.PresentOpening(bridge.frame, m_session.tick_seconds, bridge.width, bridge.height)) {
        const bool editor_open = m_overlays.editor_workspace.IsOpen();
        const EditorPlayMode edit_mode = m_overlays.editor_workspace.PlayMode();
        if (editor_open && (edit_mode == EditorPlayMode::Edit || edit_mode == EditorPlayMode::Paused)) {
            if (present) {
                PresentFrameWithOverlay(cmd, extract, snapshot && last, "editor frame presentation failed");
                const f64 ms = std::chrono::duration<f64, std::milli>(Clock::now() - frame_start).count();
                m_overlays.editor_workspace.RecordFrame(ms, 0u, bridge.frame);
            }
            return;
        }
        const f64 step_dt = editor_open
                                ? (m_session.tick_seconds * static_cast<f64>(m_overlays.editor_workspace.TimeScale()))
                                : m_session.tick_seconds;
        if (editor_open && edit_mode == EditorPlayMode::Stepping) {
            (void)m_overlays.editor_workspace.ConsumeStepTick();
        }
        TickGame(cmd.input, step_dt, fast, extract);
    }
    cmd.input.pressed_mask = 0;
    // Offscreen scripts exercise each draw. A delayed window presents the latest tick.
    if (bridge.request_quit || !extract) return;
    if (!present) {
        if (snapshot && last) Screenshot();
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

namespace {

[[nodiscard]] bool ParseEditorFloat(StrView text, f32& out) noexcept {
    if (text.empty()) return false;
    const Str owned{text};
    char* end = nullptr;
    const f32 val = std::strtof(owned.c_str(), &end);
    if (end == owned.c_str() || *end != '\0' || !std::isfinite(val)) return false;
    out = val;
    return true;
}

[[nodiscard]] bool ParseEditorU32(StrView text, u32& out) noexcept {
    if (text.empty()) return false;
    constexpr u64 kDecimalRadix = 10u;
    u64 value = 0u;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
        value = value * kDecimalRadix + static_cast<u64>(ch - '0');
        if (value > std::numeric_limits<u32>::max()) return false;
    }
    out = static_cast<u32>(value);
    return true;
}

Str ApplyEditorFreecamSubcmd(EditorWorkspace& ws, const sim::RenderFrameOutput& frame, std::istringstream& in) {
    Str sub;
    if (!(in >> sub)) return "usage: editor freecam <on|off|yaw|pitch|dist>";
    if (sub == "on") {
        ws.SetFreeCamEnabled(true, &frame);
        return "freecam on";
    }
    if (sub == "off") {
        ws.SetFreeCamEnabled(false);
        return "freecam off";
    }
    Str val_str;
    f32 val = 0.0f;
    if (!(in >> val_str) || !ParseEditorFloat(val_str, val)) return "usage: editor freecam <yaw|pitch|dist> <val>";
    constexpr f32 kDegToRad = math::kPi / 180.0f;
    ws.SetFreeCamEnabled(true, &frame);
    if (sub == "yaw")
        ws.FreeCam().yaw = val * kDegToRad;
    else if (sub == "pitch")
        ws.FreeCam().pitch = val * kDegToRad;
    else if (sub == "dist")
        ws.FreeCam().distance = val;
    else
        return "usage: editor freecam <on|off|yaw|pitch|dist>";
    return "freecam " + sub + "=" + val_str;
}

Str ApplyEditorOptionSubcmd(EditorWorkspace& ws, const sim::RenderFrameOutput& frame, StrView verb,
                            std::istringstream& in, const std::function<Str(StrView)>& exec_dev) {
    if (verb == "tab") {
        Str tab_name;
        if (!(in >> tab_name)) return "usage: editor tab <console|project|profiler>";
        const auto parsed = ParseEditorBottomTab(tab_name);
        if (!parsed) return "usage: editor tab <console|project|profiler>";
        ws.SetBottomTab(*parsed);
        return "editor tab=" + Str{EditorBottomTabName(*parsed)};
    }
    if (verb == "select") {
        Str idx_str;
        u32 idx = 0u;
        if (!(in >> idx_str) || !ParseEditorU32(idx_str, idx)) return "usage: editor select <idx>";
        ws.SetSelectedEntity(idx);
        return "editor select=" + std::to_string(idx);
    }
    if (verb == "gizmos") {
        Str mode;
        if (!(in >> mode) || (mode != "on" && mode != "off")) return "usage: editor gizmos <on|off>";
        ws.SetAllGizmos(mode == "on");
        return "editor gizmos=" + mode;
    }
    if (verb == "freecam") return ApplyEditorFreecamSubcmd(ws, frame, in);
    if (verb == "timescale") {
        Str val_str;
        f32 val = 1.0f;
        if (!(in >> val_str) || !ParseEditorFloat(val_str, val)) return "usage: editor timescale <val>";
        ws.SetTimeScale(val);
        return "editor timescale=" + val_str;
    }
    if (verb == "exec") {
        Str rest;
        std::getline(in >> std::ws, rest);
        return exec_dev ? exec_dev(rest) : Str{"dev mode not active"};
    }
    return "unknown editor command: " + Str{verb};
}

Str DispatchEditorTextCommand(EditorWorkspace& ws, sim::SimWorld& world, sim::GameHost& host,
                              const sim::RenderFrameOutput& frame, StrView command_line,
                              const std::function<Str(StrView)>& exec_dev, bool& run_single_step) {
    std::istringstream in{Str{command_line}};
    Str verb;
    if (!(in >> verb)) {
        return "usage: editor <open|close|toggle|play|pause|stop|step|tab|select|gizmos|freecam|timescale|exec>";
    }
    if (verb == "open") {
        ws.SetOpen(true);
        return "editor open";
    }
    if (verb == "close") {
        ws.SetOpen(false);
        return "editor closed";
    }
    if (verb == "toggle") {
        ws.Toggle();
        return ws.IsOpen() ? "editor open" : "editor closed";
    }
    if (verb == "play") {
        (void)ws.Play(world, &host);
        return "editor play";
    }
    if (verb == "pause") {
        (void)ws.Pause();
        return "editor pause";
    }
    if (verb == "stop") {
        (void)ws.Stop(world, &host);
        return "editor stop";
    }
    if (verb == "step") {
        (void)ws.Step(world, &host);
        run_single_step = true;
        return "editor step";
    }
    return ApplyEditorOptionSubcmd(ws, frame, verb, in, exec_dev);
}

} // namespace

EditorSnapshot Client::BuildEditorSnapshot() {
    EditorSnapshot snap{};
    snap.world = &m_sim.world;
    snap.host = &m_sim.host;
    snap.assets = &m_core.assets;
    snap.game_path = !m_sim.host.SourcePath().empty() ? StrView{m_sim.host.SourcePath()} : StrView{m_sim.options.game};
    snap.game_generation = m_sim.host.ReloadGeneration();
    snap.asset_dirs = m_sim.options.asset_dirs;
    snap.mod_dirs = m_sim.options.mods;
    snap.shader_dir = m_sim.options.shader_dir;
    snap.last_shader_error = m_present.renderer.LastShaderError();
    if (m_sim.options.dev_mode) {
        snap.game_reloads = m_overlays.dev_overlay.GameReloads();
        snap.mod_reloads = m_overlays.dev_overlay.ModReloads();
        snap.asset_reloads = m_overlays.dev_overlay.AssetReloads();
        snap.shader_reloads = m_overlays.dev_overlay.ShaderReloads();
        constexpr usize kMaxCachedLogs = 8u;
        const auto logs = m_overlays.dev_overlay.Console().SnapshotLogs(kMaxCachedLogs);
        m_overlays.editor_log_cache.clear();
        m_overlays.editor_log_cache.reserve(logs.size());
        for (const auto& entry : logs) {
            m_overlays.editor_log_cache.push_back("[" + entry.channel + "] " + entry.message);
        }
        snap.log_lines = m_overlays.editor_log_cache;
        snap.console_input = m_overlays.dev_overlay.Console().InputLine();
    }
    snap.last_command_output = m_overlays.last_editor_output;
    return snap;
}

EditorActions Client::BuildEditorActions() {
    EditorActions actions{};
    actions.reload_game = [this] {
        if (m_sim.options.dev_mode) {
            (void)m_overlays.dev_overlay.ReloadGame();
        } else {
            ReclaimOverlays();
            (void)m_sim.host.ReloadDynamic(m_sim.options.game);
        }
    };
    actions.reload_mods = [this] {
        if (m_sim.options.dev_mode) {
            m_overlays.dev_overlay.ReloadMods();
        } else {
            m_overlays.mod_overlay.Invalidate();
        }
    };
    actions.reload_assets = [this] {
        if (m_sim.options.dev_mode) {
            (void)m_overlays.dev_overlay.ReloadAssets();
        } else {
            (void)m_core.assets.InvalidateAll();
        }
    };
    actions.reload_shaders = [this] {
        if (m_sim.options.dev_mode) {
            (void)m_overlays.dev_overlay.ReloadShaders();
        } else {
            const cstr dir = m_sim.options.shader_dir.empty() ? nullptr : m_sim.options.shader_dir.c_str();
            (void)m_present.renderer.ReloadShaders(dir);
        }
    };
    actions.exec_command = [this](StrView line) {
        return m_sim.options.dev_mode ? m_overlays.dev_overlay.ExecuteCommand(line) : Str{"dev mode not active"};
    };
    return actions;
}

void Client::HandleEditorCommand(Command& cmd) {
    bool run_single_step = false;
    const auto exec_dev = [this](StrView line) {
        return m_sim.options.dev_mode ? m_overlays.dev_overlay.ExecuteCommand(line) : Str{"dev mode not active"};
    };
    const Str result = DispatchEditorTextCommand(m_overlays.editor_workspace, m_sim.world, m_sim.host,
                                                 m_sim.bridge.frame, cmd.editor_command, exec_dev, run_single_step);
    m_overlays.last_editor_output = result;
    if (!result.empty()) std::cerr << "EDITOR " << result << '\n';
    if (run_single_step) {
        cmd = {};
        cmd.frames = 1u;
        RunCommandFrames(cmd, false, false);
        return;
    }
    PresentFrameWithOverlay(cmd, true, false, "editor command presentation failed");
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
    const bool fast = !m_sim.options.vanilla && !m_session.paused && !m_present.retro &&
                      !m_present.media.PlayingMovie() && (cmd.input.held_mask & InputKeyFastForward) != 0;
    constexpr u32 kHostKeys = InputKeyPause | InputKeyFrameStep | InputKeyFastForward | InputKeyScreenshot;
    cmd.input.held_mask &= ~kHostKeys;
    cmd.input.pressed_mask &= ~kHostKeys;
    if (m_session.paused && !single) {
        PresentFrameWithOverlay(cmd, true, snapshot, "paused frame presentation failed");
        return;
    }
    if (single) cmd.frames = 1;
    if (fast) cmd.frames *= m_sim.options.fast_forward;
    RunCommandFrames(cmd, fast, snapshot);
}

void Client::ProcessPlaybackStream(bool fast) {
    auto* stream = m_sim.world.Registry().ctx().find<PlaybackStream>();
    if (!stream) return;
    if (stream->stereo.size() % 2 != 0) throw std::runtime_error("incomplete stereo frame");
    if (m_session.pcm.is_open()) {
        const auto samples = stream->stereo;
        if (!samples.empty())
            m_session.pcm.write(reinterpret_cast<const char*>(samples.data()),
                                static_cast<std::streamsize>(samples.size_bytes()));
        if (!m_session.pcm) throw std::runtime_error("PCM capture write failed");
        m_sim.bridge.frame.counters.emplace_back("sample_rate", stream->sample_rate);
    }
    // Record every source sample above. Do not queue accelerated PCM at normal device speed.
    if (!fast) {
        const auto mode = m_sim.options.offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
        m_present.media.Submit(stream->stereo, m_sim.bridge.frame, mode);
    }
    stream->stereo = {};
}

void Client::TickGame(const InputSnapshot& input, f64 dt, bool fast, bool extract) {
    auto& bridge = m_sim.bridge;
    const auto& options = m_sim.options;
    bridge.input = !options.standalone && m_present.media.PlayingMovie() ? InputSnapshot{} : input;
    m_sim.world.BeginFrame(dt);
    if (m_present.retro) {
        m_present.retro->Tick(bridge);
    } else {
        m_sim.host.Tick(dt);
        const bool update_media = !options.standalone || m_sim.world.Registry().ctx().find<PlaybackStream>() != nullptr;
        ProcessPlaybackStream(fast);
        // End the audio borrow before another game callback. Movies own the display while playing.
        if (extract && !m_present.media.PlayingMovie()) m_sim.host.RenderExtract(bridge.present_alpha);
        if (!bridge.frame.pcm_buffer.empty() && bridge.frame.pcm_sample_rate != 0u) {
            if (m_session.pcm.is_open()) {
                const Span<const i16> samples{bridge.frame.pcm_buffer};
                m_session.pcm.write(reinterpret_cast<const char*>(samples.data()),
                                    static_cast<std::streamsize>(samples.size_bytes()));
                if (!m_session.pcm) throw std::runtime_error("PCM capture write failed");
            }
            if (!fast) {
                const auto mode = m_sim.options.offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
                m_present.media.Submit(bridge.frame.pcm_buffer, bridge.frame, mode);
            }
            bridge.frame.pcm_buffer.clear();
        }
        if (!bridge.frame.audio_commands.empty()) {
            for (const auto& cmd : bridge.frame.audio_commands) {
                switch (cmd.kind) {
                case AudioCommand::Kind::PlayMusic:
                    bridge.frame.background_music = static_cast<u32>(cmd.id);
                    bridge.frame.stop_media = false;
                    break;
                case AudioCommand::Kind::StopMusic:
                    bridge.frame.background_music = 0u;
                    bridge.frame.stop_media = true;
                    break;
                case AudioCommand::Kind::PlaySound:
                    bridge.frame.audio_triggers.push_back(
                        {static_cast<u32>(cmd.id), cmd.gain, cmd.position, cmd.spatial});
                    break;
                case AudioCommand::Kind::PlayVoice:
                case AudioCommand::Kind::SetReverb:
                    break;
                }
            }
            bridge.frame.audio_commands.clear();
        }
        bridge.frame.audio_banks.clear();
        if (update_media) m_present.media.Update(bridge.frame, dt, bridge.width, bridge.height);
        if (bridge.frame.rumble.duration_ms > 0u) {
            m_present.window.Rumble(bridge.frame.rumble.low_frequency, bridge.frame.rumble.high_frequency,
                                    bridge.frame.rumble.duration_ms);
            bridge.frame.rumble = {};
        }
        if (m_services.ui_backend) {
            for (const auto& screen : bridge.frame.ui_commands.show_screens) {
                m_services.ui_backend->BindModel("screen." + screen + ".visible", true);
            }
            for (const auto& screen : bridge.frame.ui_commands.hide_screens) {
                m_services.ui_backend->BindModel("screen." + screen + ".visible", false);
            }
            for (const auto& upd : bridge.frame.ui_commands.bindings) {
                switch (upd.kind) {
                case UIBindingUpdate::Kind::Bool:
                    m_services.ui_backend->BindModel(upd.key, upd.flag);
                    break;
                case UIBindingUpdate::Kind::Int:
                    m_services.ui_backend->BindModel(upd.key, upd.integer);
                    break;
                case UIBindingUpdate::Kind::Float:
                    m_services.ui_backend->BindModel(upd.key, upd.number);
                    break;
                case UIBindingUpdate::Kind::Text:
                    m_services.ui_backend->BindModel(upd.key, upd.text);
                    break;
                }
            }
        }
        using core::operator""_id;
        for (const auto& note : bridge.frame.ui_commands.notifications) {
            const auto sev = static_cast<NotificationSeverity>(std::min<u8>(note.severity, 5u));
            (void)m_services.notifications.Push({sev, "game.notify"_id, note.title, note.body, note.ttl_sec, 1u, true});
        }
        bridge.frame.ui_commands = {};
    }
    const f32 dt_f = static_cast<f32>(dt);
    NextGenFrameInputs ng_inputs{};
    ng_inputs.dt_sec = dt_f;
    ng_inputs.focus_world_pos = bridge.frame.position;
    ng_inputs.update_feedback = true;
    m_services.nextgen.StepFrame(ng_inputs);
    (void)m_services.notifications.Update(dt_f);
    if (m_services.ui_backend) m_services.ui_backend->Update(dt_f);
    m_sim.world.EndFrame();
}

void Client::ReclaimOverlays() noexcept {
    m_overlays.dev_overlay.Reclaim(m_sim.bridge.frame);
    m_overlays.editor_workspace.Reclaim(m_sim.bridge.frame);
    m_overlays.mod_overlay.Reclaim(m_sim.bridge.frame);
}

void Client::DrawOverlays() {
    auto& bridge = m_sim.bridge;
    if (m_overlays.mod_overlay.IsOpen()) {
        auto* mod_options = m_sim.world.Registry().ctx().find<ModOptions>();
        if (!mod_options) {
            m_overlays.mod_overlay.Sync(nullptr);
        } else {
            m_overlays.mod_overlay.Draw(bridge.frame, *mod_options, bridge.width, bridge.height);
        }
    }
    if (m_overlays.editor_workspace.IsOpen()) {
        m_overlays.editor_workspace.Draw(bridge.frame, BuildEditorSnapshot(), bridge.width, bridge.height);
    }
    if (m_sim.options.dev_mode) {
        m_overlays.dev_overlay.Draw(bridge.frame, bridge.width, bridge.height);
    }
}

} // namespace client
