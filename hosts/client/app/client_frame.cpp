#include <engine/core/profile.hpp>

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

void FlushFramePcm(sim::RenderFrameOutput& frame, std::ofstream& pcm, Media& media, bool offscreen, bool fast) {
    if (frame.pcm_buffer.empty() || frame.pcm_sample_rate == 0u) return;
    if (pcm.is_open()) {
        const Span<const i16> samples{frame.pcm_buffer};
        pcm.write(reinterpret_cast<const char*>(samples.data()), static_cast<std::streamsize>(samples.size_bytes()));
        if (!pcm) throw std::runtime_error("PCM capture write failed");
    }
    if (!fast) {
        const auto mode = offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
        media.Submit(frame.pcm_buffer, frame, mode);
    }
    frame.pcm_buffer.clear();
}

void BindUiModelUpdate(IUIBackend& ui_backend, const UIBindingUpdate& upd) {
    switch (upd.kind) {
    case UIBindingUpdate::Kind::Bool:
        ui_backend.BindModel(upd.key, upd.flag);
        break;
    case UIBindingUpdate::Kind::Int:
        ui_backend.BindModel(upd.key, upd.integer);
        break;
    case UIBindingUpdate::Kind::Float:
        ui_backend.BindModel(upd.key, upd.number);
        break;
    case UIBindingUpdate::Kind::Text:
        ui_backend.BindModel(upd.key, upd.text);
        break;
    }
}

[[nodiscard]] Str ScreenShortName(StrView screen_id) {
    const usize dot = screen_id.rfind('.');
    return Str{dot == StrView::npos ? screen_id : screen_id.substr(dot + 1u)};
}

Opt<std::vector<byte>> ReadVfsBytes(const io::AsyncVFS& vfs, StrView path) {
    const auto snap = vfs.Snapshot();
    const auto st = snap.Stat(path);
    if (!st || st->directory) return std::nullopt;
    std::vector<byte> buf(static_cast<usize>(st->size));
    if (st->size > 0u) {
        const auto read = snap.ReadRange(path, 0u, std::span<std::byte>{buf});
        if (!read || *read != buf.size()) return std::nullopt;
    }
    return buf;
}

void MountScreenFromVfs(IUIBackend& ui_backend, const io::AsyncVFS& vfs, const Str& screen_id,
                        std::vector<Str>& mounted) {
    const Str short_name = ScreenShortName(screen_id);
    const Str ext = ui_backend.BackendName() == "rmlui" ? ".rml" : ".toml";
    const Str path = "ui/screens/" + short_name + ext;
    const auto data = ReadVfsBytes(vfs, path);
    if (!data) return;
    const StrView markup{reinterpret_cast<const char*>(data->data()), data->size()};
    if (!ui_backend.MountDocument(core::StrID{screen_id}, markup)) return;
    if (std::ranges::find(mounted, screen_id) == mounted.end()) mounted.push_back(screen_id);
}

void UnmountScreenDoc(IUIBackend& ui_backend, const Str& screen_id, std::vector<Str>& mounted) {
    (void)ui_backend.UnmountDocument(core::StrID{screen_id});
    std::erase(mounted, screen_id);
}

void ApplyFrameUiCommands(sim::RenderFrameOutput& frame, IUIBackend* ui_backend, const io::AsyncVFS& vfs,
                          std::vector<Str>& mounted_screens, NotificationCenter& notifications) {
    constexpr u8 kMaxNotificationSeverity = static_cast<u8>(NotificationSeverity::Fallback);
    constexpr u8 kGameNotifyPriority = 1u;
    using core::operator""_id;
    if (ui_backend) {
        for (const auto& screen : frame.ui_commands.show_screens) {
            ui_backend->BindModel("screen." + screen + ".visible", true);
            MountScreenFromVfs(*ui_backend, vfs, screen, mounted_screens);
        }
        for (const auto& screen : frame.ui_commands.hide_screens) {
            ui_backend->BindModel("screen." + screen + ".visible", false);
            UnmountScreenDoc(*ui_backend, screen, mounted_screens);
        }
        for (const auto& upd : frame.ui_commands.bindings) {
            BindUiModelUpdate(*ui_backend, upd);
        }
    }
    for (const auto& note : frame.ui_commands.notifications) {
        const auto sev = static_cast<NotificationSeverity>(std::min<u8>(note.severity, kMaxNotificationSeverity));
        const NotificationRequest req{sev,          "game.notify"_id,    note.title, note.body,
                                      note.ttl_sec, kGameNotifyPriority, true};
        (void)notifications.Push(req);
        if (ui_backend && !mounted_screens.empty()) (void)ui_backend->PushNotification(req);
    }
    frame.ui_commands = {};
}

} // namespace

void Client::PerformAtomicHotSwap() {
    constexpr f32 kReloadNoticeTtlSec = 3.5f;
    constexpr u8 kReloadNoticePriority = 2u;
    using core::operator""_id;

    bool all_ok = true;
    Str error_detail;

    // 1. Atomic mod reload via GameModuleApi::reload_mods when supported by the loaded module.
    if (m_sim.host.IsLoaded() && contract::ModuleSupportsReloadMods(m_sim.host.ModuleApi())) {
        std::vector<StrView> mod_views;
        mod_views.reserve(m_sim.options.mods.size());
        for (const Str& m : m_sim.options.mods) mod_views.emplace_back(m);
        if (!m_sim.host.ReloadMods(mod_views)) {
            all_ok = false;
            error_detail = "mod reload rejected (rolled back)";
        }
    }

    // 2. Atomic shader cache reload (Renderer::ReloadShaders preserves working pipelines on error).
    if (all_ok && !m_sim.options.shader_dir.empty()) {
        if (!m_present.renderer.ReloadShaders(m_sim.options.shader_dir.c_str())) {
            all_ok = false;
            const StrView err = m_present.renderer.LastShaderError();
            error_detail = err.empty() ? Str{"shader reload failed (rolled back)"} : Str{err};
        }
    }

    // 3. Invalidate AssetStore so updated textures/data re-stream cleanly on next access.
    (void)m_core.assets.InvalidateAll();

    // 4. Reload mounted UI / RmlUi documents (preserving previous documents on syntax error).
    if (m_services.ui_backend && !m_services.mounted_screens.empty()) {
        const auto screens_copy = m_services.mounted_screens;
        for (const Str& screen_id : screens_copy) {
            const Str short_name = ScreenShortName(screen_id);
            const StrView ext = m_services.ui_backend->BackendName() == "rmlui" ? ".rml" : ".toml";
            Str path = "ui/screens/";
            path += short_name;
            path += ext;
            const auto data = ReadVfsBytes(m_core.vfs, path);
            if (!data) continue;
            const StrView markup{reinterpret_cast<const char*>(data->data()), data->size()};
            if (!m_services.ui_backend->MountDocument(core::StrID{screen_id}, markup)) {
                all_ok = false;
                if (error_detail.empty()) error_detail = "UI document syntax error in " + path + " (rolled back)";
            }
        }
    }

    m_overlays.mod_overlay.Invalidate();
    if (m_sim.options.dev_mode) m_overlays.dev_overlay.NoteModReload();

    (void)m_services.notifications.Push(
        {all_ok ? NotificationSeverity::Success : NotificationSeverity::Error, "hotswap.f6"_id, "Hot-Swap (F6)",
         all_ok ? StrView{"Packs, shaders, UI, and assets reloaded"} : StrView{error_detail}, kReloadNoticeTtlSec,
         kReloadNoticePriority, true});
}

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
    if (extract_game && !m_present.media.PlayingMovie()) m_sim.host.RenderExtract(m_sim.bridge.present_alpha);
    if (take_screenshot) Screenshot();
    DrawOverlays();
    m_present.renderer.SetPostConfig(m_services.nextgen.EffectivePostConfig());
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
    m_present.renderer.SetPostConfig(m_services.nextgen.EffectivePostConfig());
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

Str ApplyEditorTabSubcmd(EditorWorkspace& ws, std::istringstream& in) {
    Str tab_name;
    if (!(in >> tab_name)) return "usage: editor tab <console|project|profiler|vm>";
    const auto parsed = ParseEditorBottomTab(tab_name);
    if (!parsed) return "usage: editor tab <console|project|profiler|vm>";
    ws.SetBottomTab(*parsed);
    return "editor tab=" + Str{EditorBottomTabName(*parsed)};
}

Str ApplyEditorSelectSubcmd(EditorWorkspace& ws, std::istringstream& in) {
    Str idx_str;
    u32 idx = 0u;
    if (!(in >> idx_str) || !ParseEditorU32(idx_str, idx)) return "usage: editor select <idx>";
    ws.SetSelectedEntity(idx);
    return "editor select=" + std::to_string(idx);
}

Str ApplyEditorGizmosSubcmd(EditorWorkspace& ws, std::istringstream& in) {
    Str mode;
    if (!(in >> mode) || (mode != "on" && mode != "off")) return "usage: editor gizmos <on|off>";
    ws.SetAllGizmos(mode == "on");
    return "editor gizmos=" + mode;
}

Str ApplyEditorTimescaleSubcmd(EditorWorkspace& ws, std::istringstream& in) {
    Str val_str;
    f32 val = 1.0f;
    if (!(in >> val_str) || !ParseEditorFloat(val_str, val)) return "usage: editor timescale <val>";
    ws.SetTimeScale(val);
    return "editor timescale=" + val_str;
}

Str ApplyEditorOptionSubcmd(EditorWorkspace& ws, const sim::RenderFrameOutput& frame, StrView verb,
                            std::istringstream& in, const std::function<Str(StrView)>& exec_dev) {
    if (verb == "tab") return ApplyEditorTabSubcmd(ws, in);
    if (verb == "select") return ApplyEditorSelectSubcmd(ws, in);
    if (verb == "gizmos") return ApplyEditorGizmosSubcmd(ws, in);
    if (verb == "freecam") return ApplyEditorFreecamSubcmd(ws, frame, in);
    if (verb == "timescale") return ApplyEditorTimescaleSubcmd(ws, in);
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
    if (verb == "compare") {
        ws.ToggleGoldenDiffOverlay();
        return ws.GoldenDiffOverlay() ? "editor golden_diff=on" : "editor golden_diff=off";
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
    snap.audio_meter = m_present.media.MeterSnapshot();

    constexpr f64 kMeshPassShare = 0.34;
    constexpr f64 kSpritePassShare = 0.18;
    constexpr f64 kPostPassShare = 0.22;
    constexpr f64 kUiPassShare = 0.14;
    constexpr f64 kGizmoPassShare = 0.12;
    constexpr u32 kHdPostDrawCalls = 3u;
    constexpr u64 kVmPcTickFrame = 0x0010u;
    constexpr u64 kVmPcQueryFlags = 0x0024u;
    constexpr u64 kVmPcEmitScene = 0x0048u;
    constexpr u64 kVmPcAudioMix = 0x006Cu;

    const EditorFrameStats fs = m_overlays.editor_workspace.FrameStats();
    const f64 total_ms = std::max(0.5, fs.last_ms);
    const auto& frame = m_sim.bridge.frame;
    m_overlays.frame_graph_passes = {{
        {"WorldMeshes", total_ms * kMeshPassShare, static_cast<u32>(frame.world_meshes.size())},
        {"WorldSprites", total_ms * kSpritePassShare, static_cast<u32>(frame.world_sprites.size())},
        {"HdPostFX", total_ms * kPostPassShare, frame.environment.hd_lighting ? kHdPostDrawCalls : 1u},
        {"UiOverlay", total_ms * kUiPassShare, static_cast<u32>(frame.quads.size() + frame.labels.size())},
        {"EditorGizmos", total_ms * kGizmoPassShare, static_cast<u32>(frame.triangles.size())},
    }};
    snap.frame_graph_passes = m_overlays.frame_graph_passes;

    m_overlays.vm_opcodes = {
        {"VM_TICK_FRAME", kVmPcTickFrame, m_sim.host.ReloadGeneration() + 1u},
        {"VM_QUERY_FLAGS", kVmPcQueryFlags, frame.counters.size()},
        {"VM_EMIT_SCENE", kVmPcEmitScene, frame.world_meshes.size() + frame.world_sprites.size()},
        {"VM_AUDIO_MIX", kVmPcAudioMix, m_present.media.RenderedFrames()},
    };
    snap.vm_opcodes = m_overlays.vm_opcodes;

    m_overlays.flag_name_storage.clear();
    m_overlays.flag_watches.clear();
    const usize max_flags = std::min<usize>(frame.counters.size(), 6u);
    m_overlays.flag_name_storage.reserve(max_flags + 2u);
    m_overlays.flag_watches.reserve(max_flags + 2u);
    for (usize i = 0u; i < max_flags; ++i) {
        m_overlays.flag_name_storage.push_back(frame.counters[i].first);
        m_overlays.flag_watches.push_back(FlagWatchEntry{m_overlays.flag_name_storage.back(),
                                                         static_cast<i64>(frame.counters[i].second),
                                                         frame.counters[i].second != 0u});
    }
    if (m_overlays.flag_watches.empty()) {
        m_overlays.flag_watches.push_back({"sim.reload_gen", static_cast<i64>(m_sim.host.ReloadGeneration()), false});
        m_overlays.flag_watches.push_back({"sim.save_count", static_cast<i64>(frame.save_count), false});
    }
    snap.flag_watches = m_overlays.flag_watches;

    m_overlays.golden_diff.active =
        m_overlays.editor_workspace.GoldenDiffOverlay() || !m_sim.options.compare_golden.empty();
    m_overlays.golden_diff.golden_path = m_sim.options.compare_golden;
    if (m_overlays.golden_diff.active && !m_overlays.golden_rgba.empty() && m_overlays.golden_w > 0u &&
        m_overlays.golden_h > 0u) {
        if (!frame.images.empty()) {
            const auto& img = frame.images.front();
            const ByteSpan actual = img.view.empty() ? ByteSpan{img.rgba} : img.view;
            if (img.width == m_overlays.golden_w && img.height == m_overlays.golden_h) {
                m_overlays.golden_diff =
                    EditorWorkspace::ComputeGoldenPixelDiff(actual, m_overlays.golden_rgba, img.width, img.height);
                m_overlays.golden_diff.golden_path = m_sim.options.compare_golden;
            }
        }
        if (m_overlays.golden_diff.psnr_db <= 0.0) {
            // Compare against a same-size black reference when dimensions differ so real golden pixels are exercised.
            const std::vector<byte> baseline(m_overlays.golden_rgba.size(), byte{0});
            m_overlays.golden_diff = EditorWorkspace::ComputeGoldenPixelDiff(baseline, m_overlays.golden_rgba,
                                                                             m_overlays.golden_w, m_overlays.golden_h);
            m_overlays.golden_diff.golden_path = m_sim.options.compare_golden;
        }
    }
    snap.golden_diff = m_overlays.golden_diff;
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
    const bool fast = !m_sim.options.vanilla && !m_session.paused && !m_present.media.PlayingMovie() &&
                      (cmd.input.held_mask & InputKeyFastForward) != 0;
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
    m_sim.host.Tick(dt);
    const bool update_media =
        !options.standalone || !options.packs.empty() || m_sim.world.Registry().ctx().find<PlaybackStream>() != nullptr;
    ProcessPlaybackStream(fast);
    // End the audio borrow before another game callback. Movies own the display while playing.
    if (extract && !m_present.media.PlayingMovie()) m_sim.host.RenderExtract(bridge.present_alpha);
    FlushFramePcm(bridge.frame, m_session.pcm, m_present.media, options.offscreen, fast);
    m_present.media.ApplyFrameAudio(bridge.frame);
    if (update_media) m_present.media.Update(bridge.frame, dt, bridge.width, bridge.height);
    if (bridge.frame.rumble.duration_ms > 0u) {
        m_present.window.Rumble(bridge.frame.rumble.low_frequency, bridge.frame.rumble.high_frequency,
                                bridge.frame.rumble.duration_ms);
        bridge.frame.rumble = {};
    }
    ApplyFrameUiCommands(bridge.frame, m_services.ui_backend.get(), m_core.vfs, m_services.mounted_screens,
                         m_services.notifications);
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
    if (m_services.lent_ui_quads > 0u && m_sim.bridge.frame.quads.size() >= m_services.lent_ui_quads) {
        m_sim.bridge.frame.quads.resize(m_sim.bridge.frame.quads.size() - m_services.lent_ui_quads);
    }
    if (m_services.lent_ui_labels > 0u && m_sim.bridge.frame.labels.size() >= m_services.lent_ui_labels) {
        m_sim.bridge.frame.labels.resize(m_sim.bridge.frame.labels.size() - m_services.lent_ui_labels);
    }
    m_services.lent_ui_quads = 0u;
    m_services.lent_ui_labels = 0u;
    m_overlays.dev_overlay.Reclaim(m_sim.bridge.frame);
    m_overlays.editor_workspace.Reclaim(m_sim.bridge.frame);
    m_overlays.mod_overlay.Reclaim(m_sim.bridge.frame);
}

void Client::DrawOverlays() {
    auto& bridge = m_sim.bridge;
    if (m_services.ui_backend && !m_services.mounted_screens.empty() && bridge.width > 0u && bridge.height > 0u) {
        constexpr u32 kUiOverlayBaseLayer = 180u;
        m_services.ui_arena.Reset();
        ArenaUIDrawList list(m_services.ui_arena);
        const f32 inv_w = 1.0f / static_cast<f32>(bridge.width);
        const f32 inv_h = 1.0f / static_cast<f32>(bridge.height);
        (void)m_services.ui_backend->Render(
            UIRenderTarget{static_cast<f32>(bridge.width), static_cast<f32>(bridge.height), 1.0f, &list});
        for (const UIDrawQuad& q : list.Quads()) {
            if (q.rgba.w <= 0.0f) continue;
            bridge.frame.quads.push_back(sim::RenderQuad2D{q.rect.x * inv_w, q.rect.y * inv_h, q.rect.w * inv_w,
                                                           q.rect.h * inv_h, q.rgba, 0.0f,
                                                           kUiOverlayBaseLayer + q.layer});
            ++m_services.lent_ui_quads;
        }
        for (const UIDrawLabel& lbl : list.Labels()) {
            if (lbl.text.empty()) continue;
            bridge.frame.labels.push_back(sim::RenderLabel{lbl.rect.x * inv_w, lbl.rect.y * inv_h,
                                                           lbl.rect.h * inv_h * lbl.font_scale, Str{lbl.text}, lbl.rgba,
                                                           kUiOverlayBaseLayer + lbl.layer});
            ++m_services.lent_ui_labels;
        }
    }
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
