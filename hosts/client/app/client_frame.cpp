#include <engine/client/render/vfx_validator.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/qa_attestation.hpp>

#include "client.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace client {

using namespace core;
using namespace sim;

[[nodiscard]] Expected<u64, Str> ReloadHostMountsAndMods(io::AsyncVFS& vfs, sim::GameHost& host,
                                                         const Options& options);

namespace {

using Clock = std::chrono::steady_clock;

[[nodiscard]] Opt<u32> ParseTrailingAreaDigits(StrView location) noexcept {
    if (location.empty()) return std::nullopt;
    usize end = location.size();
    while (end > 0u && (location[end - 1u] < '0' || location[end - 1u] > '9')) --end;
    if (end == 0u) return std::nullopt;
    usize start = end;
    while (start > 0u && location[start - 1u] >= '0' && location[start - 1u] <= '9') --start;
    u32 value = 0u;
    const auto parsed = std::from_chars(location.data() + start, location.data() + end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != location.data() + end) return std::nullopt;
    return value;
}

[[nodiscard]] const char* PieModeName(sim::studio::PieMode mode) noexcept {
    switch (mode) {
    case sim::studio::PieMode::Edit:
        return "edit";
    case sim::studio::PieMode::Play:
        return "play";
    case sim::studio::PieMode::Simulate:
        return "simulate";
    case sim::studio::PieMode::Paused:
        return "paused";
    }
    return "edit";
}

struct LiveVfxSweepSummary {
    usize total_motifs = 0u;
    usize passed_motifs = 0u;
    usize total_anomalies = 0u;
    u32 peak_particles = 0u;
};

[[nodiscard]] LiveVfxSweepSummary RunLiveVfxValidationSweep(const WorldLightingState& active_lighting, UVec2 viewport) {
    LiveVfxSweepSummary summary{};
    const UVec2 safe_vp{std::max(1u, viewport.x), std::max(1u, viewport.y)};
    summary.total_motifs = kCombatMotifCount;
    for (usize i = 0u; i < kCombatMotifCount; ++i) {
        const auto motif = static_cast<CombatMotifId>(i);
        const VfxCatalogEntry entry{
            .id = static_cast<u32>(i + 1u),
            .name = Str{"motif_"} + IntToStr(i),
            .category = "combat",
            .motif = motif,
        };
        const VfxValidationReport report = ValidateVfxEffectRun(entry, active_lighting, safe_vp);
        if (report.passed) ++summary.passed_motifs;
        summary.total_anomalies += report.anomalies.size();
        summary.peak_particles = std::max(summary.peak_particles, report.peak_particles);
    }
    return summary;
}

bool ShouldPresentFrame(bool capture_only, bool offscreen, bool last, const Str& capture) noexcept {
    if (capture_only) return last && !capture.empty();
    return last || offscreen;
}

void PrepareFrameInput(Command& cmd, Media& media) {
    if (media.ShouldSkip(cmd.input)) {
        media.SkipMovie();
        cmd.input = {};
    }
}

// Single host-owned fast-forward speed gate; always locked to 1x during multiplayer sessions.
[[nodiscard]] u32 ResolveFastForwardMultiplier(const Options& options, bool paused, bool playing_movie, bool fast_held,
                                               bool multiplayer_active) noexcept {
    if (options.vanilla || paused || playing_movie || multiplayer_active || !fast_held) return 1u;
    return std::max(1u, options.fast_forward);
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
        m_sim.late_input.clear();
        cmd.input = {};
        const bool ok = host.PollHotReload() || host.ReloadDynamic(options.game);
        if (!ok) {
            if (!host.IsLoaded()) throw std::runtime_error("game module reload failed");
            std::cerr << "Reload rejected. Continuing with the previous game module.\n";
        }
    }
    if ((cmd.input.pressed_mask & InputKeyReload) != 0u && !options.vanilla && options.launch_policy.allow_mods) {
        m_sim.late_input.clear();
        cmd.input.pressed_mask &= ~InputKeyReload;
        cmd.input.repeated_mask &= ~InputKeyReload;
        if (auto reloaded = ReloadHostMountsAndMods(m_core.vfs, m_sim.host, options); !reloaded) {
            std::cerr << "Mod reload rejected: " << reloaded.error() << '\n';
        } else {
            m_sim.rewind.InvalidateHistory();
            if (!options.vanilla) {
                if (const auto ext_res = m_present.renderer.ReloadSpriteExtensions(m_core.vfs.Snapshot()); !ext_res) {
                    std::cerr << "Sprite extensions reload warning: " << ext_res.error() << '\n';
                }
            }
            if (!options.vanilla && m_present.overlay_host && options.ui_document.empty()) {
                LoadPackOverlayScreens();
                m_present.ui_router.SyncToHost(*m_present.overlay_host);
            }
        }
        if (!options.vanilla && !m_present.renderer.ReloadShaders()) {
            std::cerr << "Shader reload rejected: " << m_present.renderer.LastShaderError() << '\n';
        }
    }
    if (cmd.input.pressed_mask & InputKeyShare) {
        Report("Player diagnostic");
        ++m_session.shares;
    }
    if ((cmd.input.pressed_mask & InputKeyRewind) != 0u && !options.vanilla && m_sim.rewind.Capacity() > 0u &&
        !m_sim.rewind.Empty()) {
        sim::studio::ScopedResimulation resim_guard{m_sim.pie};
        if (m_sim.rewind.StepBack(m_sim.host)) {
            m_sim.rewind_tick = m_sim.rewind.LatestTick().value_or(0u);
            m_sim.bridge.frame.audio_triggers.clear();
            m_sim.bridge.frame.audio_commands.clear();
            m_sim.bridge.frame.vfx_cues.clear();
            m_sim.bridge.frame.ui_commands.notifications.clear();
            m_sim.bridge.frame.rumble = {};
            m_sim.late_input.clear();
            cmd.input.pressed_mask = 0u;
            cmd.input.repeated_mask = 0u;
            cmd.frames = 0u;
            return;
        }
    }
    if (cmd.input.pressed_mask & InputKeyEscape) cmd.input.pressed_mask |= InputKeyCancel;
    if (cmd.input.held_mask & InputKeyEscape) cmd.input.held_mask |= InputKeyCancel;
}

bool Client::OverlayEnabled() const noexcept {
    const auto* host = m_present.overlay_host.get();
    const bool widgets = !m_present.widgets.empty();
    const bool native = m_sim.options.vanilla || m_sim.bridge.perf.vanilla_mode || m_sim.options.preset == "classic";
    const bool doc_allowed = m_present.document_ui_enabled || m_present.settings_open;
    return ShouldRenderOverlayHost(widgets || (doc_allowed && host && host->IsInitialized()),
                                   widgets || (doc_allowed && host && host->HasActiveDocument()),
                                   m_present.media.PlayingMovie(), native);
}

u32 Client::ActiveReplacedUiScreensMask() const noexcept {
    if (!OverlayEnabled()) return 0u;
    u32 mask = m_present.overlay_host ? m_present.overlay_host->ReplacedScreensMask() : 0u;
    if (!m_present.widgets.empty()) mask |= std::to_underlying(UiScreenBit::ModWidgets);
    return mask;
}

void Client::ProjectModGuiTree(const sim::ModGuiTree& tree) {
    auto& widgets = m_present.widgets;
    widgets.clear();
    widgets.reserve(tree.NodeCount());
    auto& pending = m_present.widget_nodes;
    pending.clear();
    pending.reserve(tree.NodeCount());
    for (const auto anchor :
         {ModGuiAnchor::Top, ModGuiAnchor::Left, ModGuiAnchor::Center, ModGuiAnchor::Right, ModGuiAnchor::Screen}) {
        if (const auto* root = tree.Find(ModGuiTree::RootId(anchor))) pending.append_range(root->children);
    }
    for (usize index = 0; index < pending.size(); ++index) {
        const auto* node = tree.Find(pending[index]);
        if (!node || !node->visible) continue;
        pending.append_range(node->children);
        widgets.push_back({.id = IntToStr(node->id),
                           .parent_id = ModGuiTree::IsRootId(node->parent_id) ? Str{} : IntToStr(node->parent_id),
                           .owner_pack = node->owner_mod,
                           .generation = node->reload_generation,
                           .kind = static_cast<ui::ModWidgetKind>(node->type),
                           .caption = node->caption,
                           .value = node->value,
                           .min_value = node->min_value,
                           .max_value = node->max_value,
                           .enabled = node->enabled});
    }
    if (widgets.empty()) m_present.mod_gui.Clear(&m_present.overlays);
}

void Client::RenderModWidgets() {
    if (m_present.widgets.empty()) return;
    if (m_present.overlay_host &&
        (m_present.overlay_host->ReplacedScreensMask() & std::to_underlying(UiScreenBit::ModWidgets)) != 0u) {
        m_present.mod_gui.Clear(&m_present.overlays);
        return;
    }
    const auto& spaces = m_present.spaces;
    const auto size = spaces.client_res;
    ArenaScope scope{m_core.memory.FrameBuffers().Current()};
    ArenaUIDrawList list{scope.Arena(), std::numeric_limits<usize>::max()};
    m_present.mod_gui.LayoutAndRender(m_present.widgets, size.x, size.y, m_present.overlays, list);
    auto& frame = m_sim.bridge.frame;
    for (const auto& q : list.Quads()) {
        frame.quads.push_back({.x = q.rect.x / size.x,
                               .y = q.rect.y / size.y,
                               .w = q.rect.w / size.x,
                               .h = q.rect.h / size.y,
                               .rgba = q.rgba,
                               .layer = q.layer});
    }
    for (const auto& label : list.Labels()) {
        const f32 height = label.font_scale * spaces.body_font_px / spaces.dp_ratio;
        frame.labels.push_back({label.rect.x / size.x, (label.rect.y + (label.rect.h - height) * 0.5f) / size.y,
                                height / size.y, Str{label.text}, label.rgba, label.layer});
    }
}

void Client::RenderOverlay(bool interpolated) {
    if (!OverlayEnabled()) return;
    RenderModWidgets();
    auto* host = m_present.overlay_host.get();
    if (!host || !host->HasActiveDocument()) return;
    const auto platform = m_present.spaces.platform_res;
    if (!interpolated) {
        host->AdvanceClock(m_session.tick_seconds);
        m_present.overlay_frame.InvalidateCache();
    }
    (void)EmitOverlayFrame(*host, m_present.overlay_frame, static_cast<i32>(platform.x), static_cast<i32>(platform.y),
                           m_present.window.HasFocus(), kDefaultOverlayLayer, m_sim.bridge.frame);
}

void Client::SyncRendererActiveArea() noexcept {
    if (const auto area_id = ParseTrailingAreaDigits(m_sim.bridge.frame.location); area_id.has_value()) {
        m_present.renderer.SetActiveAreaId(*area_id);
    }
}

void Client::PresentFrame(const Command& cmd, bool extract_game, bool take_screenshot, cstr error_msg) {
    SyncViewportForFrame();
    if (extract_game && !m_present.media.PlayingMovie()) m_sim.host.RenderExtract(m_sim.bridge.present_alpha);
    SyncRendererActiveArea();
    RenderOverlay();
    if (take_screenshot) Screenshot();
    m_present.renderer.SetPostConfig(m_services.post_config);
    m_present.renderer.DrainRetiredMeshes(m_sim.bridge);
    if (!m_present.renderer.Draw(m_sim.bridge.frame, m_session.window_size.x, m_session.window_size.y,
                                 cmd.capture.empty() ? nullptr : cmd.capture.c_str(), &m_sim.bridge))
        throw std::runtime_error(error_msg);
}

void Client::PresentSingleFrame(const Command& cmd, bool last, bool snapshot, Clock::time_point frame_start) {
    SyncRendererActiveArea();
    RenderOverlay();
    if (snapshot && last) Screenshot();
    m_present.renderer.SetPostConfig(m_services.post_config);
    const cstr capture_path = last && !cmd.capture.empty() ? cmd.capture.c_str() : nullptr;
    m_present.renderer.DrainRetiredMeshes(m_sim.bridge);
    if (!m_present.renderer.Draw(m_sim.bridge.frame, m_session.window_size.x, m_session.window_size.y, capture_path,
                                 &m_sim.bridge))
        throw std::runtime_error("GPU draw or capture failed");
    RecordFrameTime(frame_start);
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
    PrepareFrameInput(cmd, m_present.media);
    const sim::studio::PieMode pie_mode = m_sim.pie.Mode();
    if (pie_mode == sim::studio::PieMode::Paused) {
        if (extract) {
            if (!present) {
                if (take_snapshot) Screenshot();
            } else {
                PresentFrame(cmd, true, take_snapshot, "paused PIE frame presentation failed");
            }
        }
        cmd.input.pressed_mask = 0;
        cmd.input.repeated_mask = 0;
        return;
    }
    if (m_sim.pie.IsActive()) {
        (void)m_sim.pie.ApplyPreSimPatches();
        (void)m_sim.pie.StepFrame(m_session.tick_seconds);
    }
    const InputSnapshot effective_input = (pie_mode == sim::studio::PieMode::Simulate) ? InputSnapshot{} : cmd.input;
    if (!m_present.media.PresentOpening(bridge.frame, m_session.tick_seconds, bridge.width, bridge.height)) {
        TickGame(effective_input, m_session.tick_seconds, fast, extract);
        if (!options.vanilla && !sim::IsResimulating() && m_sim.rewind.Capacity() > 0u) {
            constexpr f64 kClockPhaseScale = 65536.0;
            const auto& svc = m_sim.host.Services();
            HostRewindMetadata meta{};
            meta.frame_index = svc.frame_index != nullptr ? svc.frame_index(svc.host) : (m_sim.rewind_tick + 1u);
            const f64 clamped_alpha = std::clamp(bridge.present_alpha, 0.0, 1.0);
            meta.clock_phase = static_cast<u64>(clamped_alpha * kClockPhaseScale);
            meta.prev_buttons = effective_input.held_mask;
            meta.pending_edges = effective_input.pressed_mask;
            meta.host_rng_state = EncodeHostRngState(m_core.rng);
            meta.identity = m_sim.rewind.Identity();
            if (m_sim.rewind.Push(m_sim.rewind_tick + 1u, m_sim.host, meta)) {
                ++m_sim.rewind_tick;
            }
        }
    }
    cmd.input.pressed_mask = 0;
    cmd.input.repeated_mask = 0;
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

void Client::HandleEditorCommand(StrView editor_cmd) {
    constexpr StrView kPiePrefix = "pie ";
    StrView verb = editor_cmd;
    if (verb.starts_with(kPiePrefix)) verb.remove_prefix(kPiePrefix.size());

    bool ok = false;
    if (verb == "toggle" || verb == "pie") {
        if (m_sim.pie.IsActive()) {
            (void)m_sim.pie.Stop();
            ok = true;
        } else {
            ok = m_sim.pie.StartPlay(m_sim.studio_doc);
        }
    } else if (verb == "play") {
        ok = m_sim.pie.StartPlay(m_sim.studio_doc);
    } else if (verb == "simulate") {
        ok = m_sim.pie.StartSimulate(m_sim.studio_doc);
    } else if (verb == "eject") {
        ok = m_sim.pie.Eject();
    } else if (verb == "possess") {
        ok = m_sim.pie.Possess();
    } else if (verb == "pause") {
        ok = m_sim.pie.Pause();
    } else if (verb == "resume") {
        ok = m_sim.pie.Resume();
    } else if (verb == "keep") {
        ok = m_sim.pie.KeepSimulationChanges(m_sim.studio_doc);
    } else if (verb == "stop") {
        (void)m_sim.pie.Stop();
        ok = true;
    } else if (verb == "status") {
        ok = true;
    }
    std::cerr << "EDITOR pie ok=" << (ok ? 1 : 0) << " mode=" << PieModeName(m_sim.pie.Mode())
              << " active=" << (m_sim.pie.IsActive() ? 1 : 0)
              << " studio_cam=" << (m_sim.pie.IsStudioCameraActive() ? 1 : 0) << " ticks=" << m_sim.pie.TotalSimTicks()
              << " patches=" << m_sim.pie.PendingPatchCount() << '\n';
}

void Client::HandleDevCommand(const Command& cmd) {
    constexpr StrView kRewindPrefix = "rewind ";
    constexpr StrView kGamePrefix = "game ";
    constexpr StrView kReloadShadersPrefix = "reload_shaders ";
    if (cmd.dev_command == "rewind" || cmd.dev_command.starts_with(kRewindPrefix)) {
        sim::studio::ScopedResimulation resim_guard{m_sim.pie};
        usize steps = 1u;
        if (cmd.dev_command.size() > kRewindPrefix.size()) {
            const long parsed = std::strtol(cmd.dev_command.c_str() + kRewindPrefix.size(), nullptr, 10);
            if (parsed > 0) steps = static_cast<usize>(parsed);
        }
        steps = std::min(steps, m_sim.rewind.Size());
        bool stepped = false;
        for (usize i = 0u; i < steps; ++i) {
            if (!m_sim.rewind.StepBack(m_sim.host)) break;
            stepped = true;
        }
        if (stepped) {
            m_sim.rewind_tick = m_sim.rewind.LatestTick().value_or(0u);
            m_sim.bridge.frame.audio_triggers.clear();
            m_sim.bridge.frame.audio_commands.clear();
            m_sim.bridge.frame.vfx_cues.clear();
            m_sim.bridge.frame.ui_commands.notifications.clear();
            m_sim.bridge.frame.rumble = {};
            m_sim.late_input.clear();
        }
    } else if (m_sim.options.dev_mode &&
               (cmd.dev_command == "reload_shaders" || cmd.dev_command.starts_with(kReloadShadersPrefix))) {
        const Str dir = cmd.dev_command.size() > kReloadShadersPrefix.size()
                            ? cmd.dev_command.substr(kReloadShadersPrefix.size())
                            : Str{};
        const bool ok = m_present.renderer.ReloadShaders(dir.empty() ? nullptr : dir.c_str());
        std::cerr << "DEV reload_shaders ok=" << (ok ? 1 : 0) << " count=" << m_present.renderer.ShaderReloadCount()
                  << " err=" << (ok ? "none" : Str{m_present.renderer.LastShaderError()}) << '\n';
    } else if (m_sim.options.dev_mode && cmd.dev_command == "cook_inspect") {
        std::cerr << "DEV cook_inspect warm=" << (m_session.last_cook_summary.warm_boot_fast_path ? 1 : 0)
                  << " assets=" << m_session.last_cook_summary.total_assets
                  << " cooked=" << m_session.last_cook_summary.cooked_count
                  << " hits=" << m_session.last_cook_summary.cache_hit_count
                  << " elapsed_ms=" << m_session.last_cook_summary.elapsed_ms
                  << " catalog=" << m_session.cooker.InspectCatalogJson() << '\n';
    } else if (m_sim.options.dev_mode && cmd.dev_command == "vfx_validate") {
        const auto sweep = RunLiveVfxValidationSweep(m_present.renderer.ActiveWorldLighting(), m_session.window_size);
        const bool all_passed = sweep.passed_motifs == sweep.total_motifs && sweep.total_anomalies == 0u;
        std::cerr << "DEV vfx_validate passed=" << (all_passed ? 1 : 0) << " motifs=" << sweep.passed_motifs << '/'
                  << sweep.total_motifs << " anomalies=" << sweep.total_anomalies
                  << " peak_particles=" << sweep.peak_particles << '\n';
    } else if (m_sim.options.dev_mode && cmd.dev_command == "qa_attest") {
        const auto sweep = RunLiveVfxValidationSweep(m_present.renderer.ActiveWorldLighting(), m_session.window_size);
        const bool vfx_ok = sweep.passed_motifs == sweep.total_motifs && sweep.total_anomalies == 0u;
        const u64 xruns = m_present.media.XrunCount();
        const bool audio_ok = xruns == 0u;
        const bool cook_ok =
            m_sim.options.vanilla || (m_session.cooker_initialized && m_session.last_cook_summary.total_assets > 0u);
        const bool ui_ok = m_sim.options.ui_backend != "document" ||
                           (m_present.overlay_host && m_present.overlay_host->IsInitialized());
        const bool device_ok = m_present.renderer.DriverName() != "unavailable";

        core::qa::AttestationReport report{};
        report.builder_id = "engine.client";
        report.audio_vanilla_zero_lsb = m_sim.options.vanilla;
        report.gates.push_back({.gate_id = "vfx_lighting",
                                .tier = "T1",
                                .passed = vfx_ok,
                                .metric_summary = IntToStr(sweep.passed_motifs) + "/" + IntToStr(sweep.total_motifs) +
                                                  " anomalies=" + IntToStr(sweep.total_anomalies)});
        report.gates.push_back({.gate_id = "audio_xruns",
                                .tier = "T1",
                                .passed = audio_ok,
                                .metric_summary = Str{"xruns="} + IntToStr(xruns)});
        report.gates.push_back(
            {.gate_id = "asset_cooker",
             .tier = "T1",
             .passed = cook_ok,
             .duration_ms = m_session.last_cook_summary.elapsed_ms,
             .metric_summary = Str{"assets="} + IntToStr(m_session.last_cook_summary.total_assets) +
                               " warm=" + (m_session.last_cook_summary.warm_boot_fast_path ? "1" : "0")});
        report.gates.push_back({.gate_id = "overlay_ui",
                                .tier = "T1",
                                .passed = ui_ok,
                                .metric_summary = Str{"mask="} + IntToStr(ActiveReplacedUiScreensMask())});
        report.gates.push_back(
            {.gate_id = "renderer_device",
             .tier = "T1",
             .passed = device_ok,
             .metric_summary = Str{"driver="} + Str{m_present.renderer.DriverName()} +
                               " ext_packs=" + IntToStr(m_present.renderer.SpriteExtensions().PackCount())});
        usize gates_passed = 0u;
        for (const auto& g : report.gates) {
            if (g.passed) ++gates_passed;
        }
        const Str json = core::qa::BuildAttestationStatementJson(report);
        const bool verified = core::qa::VerifyAttestationStatementJson(json);
        std::cerr << "DEV qa_attest verified=" << (verified ? 1 : 0) << " gates=" << gates_passed << '/'
                  << report.gates.size() << " all_passed=" << (gates_passed == report.gates.size() ? 1 : 0) << '\n';
    } else if (m_sim.options.dev_mode && cmd.dev_command.starts_with(kGamePrefix)) {
        Str reply;
        if (m_sim.host.ExecDevCommand(StrView{cmd.dev_command}.substr(kGamePrefix.size()), reply) && !reply.empty()) {
            std::cerr << "DEV " << reply << '\n';
        }
    }
}

void Client::Step(Command cmd) {
    if (!cmd.editor_command.empty()) {
        HandleEditorCommand(cmd.editor_command);
        PresentFrame(cmd, true, false, "editor command presentation failed");
        return;
    }
    if (!cmd.dev_command.empty()) {
        HandleDevCommand(cmd);
        PresentFrame(cmd, true, false, "dev command presentation failed");
        return;
    }
    const bool snapshot_requested = (cmd.input.pressed_mask & InputKeyScreenshot) != 0u;
    const bool had_frames = cmd.frames > 0u;
    HandleHostCommands(cmd);
    if (had_frames && cmd.frames == 0u) {
        PresentFrame(cmd, true, snapshot_requested, "rewind frame presentation failed");
        return;
    }
    if (cmd.input.pressed_mask & InputKeyPause) m_session.paused = !m_session.paused;
    const bool single = (cmd.input.pressed_mask & InputKeyFrameStep) != 0;
    if (single) m_session.paused = true;
    const bool snapshot = (cmd.input.pressed_mask & InputKeyScreenshot) != 0;
    const bool fast_held = (cmd.input.held_mask & InputKeyFastForward) != 0;
    constexpr bool kMultiplayerActive = false; // Wire live net session state here to lock fast-forward at 1x.
    const u32 ff_mult = ResolveFastForwardMultiplier(m_sim.options, m_session.paused, m_present.media.PlayingMovie(),
                                                     fast_held, kMultiplayerActive);
    const bool fast = ff_mult > 1u;
    constexpr u32 kHostKeys =
        InputKeyPause | InputKeyFrameStep | InputKeyFastForward | InputKeyScreenshot | InputKeyRewind;
    cmd.input.held_mask &= ~kHostKeys;
    cmd.input.pressed_mask &= ~kHostKeys;
    cmd.input.repeated_mask &= ~kHostKeys;
    if (m_session.paused && !single) {
        PresentFrame(cmd, true, snapshot, "paused frame presentation failed");
        return;
    }
    if (single) cmd.frames = 1;
    cmd.frames *= ff_mult;
    RunCommandFrames(cmd, fast, snapshot);
}

} // namespace client
