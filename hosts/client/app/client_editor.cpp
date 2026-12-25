#include "client.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <sstream>

namespace client {

using namespace core;
using namespace sim;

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

void Client::PopulateEditorDevLogs(EditorSnapshot& snap) {
    if (!m_sim.options.dev_mode) return;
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

void Client::PopulateEditorTelemetry(EditorSnapshot& snap) {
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
}

void Client::PopulateEditorGoldenDiff(EditorSnapshot& snap) {
    const auto& frame = m_sim.bridge.frame;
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
            const std::vector<byte> baseline(m_overlays.golden_rgba.size(), byte{0});
            m_overlays.golden_diff = EditorWorkspace::ComputeGoldenPixelDiff(baseline, m_overlays.golden_rgba,
                                                                             m_overlays.golden_w, m_overlays.golden_h);
            m_overlays.golden_diff.golden_path = m_sim.options.compare_golden;
        }
    }
    snap.golden_diff = m_overlays.golden_diff;
}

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
    PopulateEditorDevLogs(snap);
    snap.last_command_output = m_overlays.last_editor_output;
    snap.audio_meter = m_present.media.MeterSnapshot();
    PopulateEditorTelemetry(snap);
    PopulateEditorGoldenDiff(snap);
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

} // namespace client
