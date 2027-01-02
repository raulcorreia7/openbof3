#include <engine/client/render/vfx_validator.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/qa_attestation.hpp>
#include <engine/sim/dev_command_registry.hpp>

#include "client.hpp"
#include "client_replay.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <format>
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

// Drops one-shot edges once a frame (or rewind step) has consumed them; held state persists.
void ClearInputEdges(InputSnapshot& input) noexcept {
    input.pressed_mask = 0u;
    input.repeated_mask = 0u;
}

void PrepareFrameInput(Command& cmd, Media& media) {
    if (media.ShouldSkip(cmd.input)) {
        media.SkipMovie();
        cmd.input = {};
    }
}

// Single host-owned fast-forward speed gate; always locked to 1x during multiplayer sessions.
[[nodiscard]] u32 ResolveFastForwardMultiplier(u32 speed, bool paused, bool playing_movie, bool fast_held,
                                               bool multiplayer_active) noexcept {
    if (paused || playing_movie || multiplayer_active || !fast_held) return 1u;
    return std::max(1u, speed);
}

[[nodiscard]] bool DevCommandWantsJson(StrView rest) noexcept {
    while (!rest.empty()) {
        if (sim::NextDevArg(rest) == "--json") return true;
    }
    return false;
}

[[nodiscard]] sim::DevCommandResult MakeRewindDevResult(usize applied, usize remaining) {
    core::json::Writer w{};
    w.BeginObject()
        .Key("steps")
        .value(static_cast<u64>(applied))
        .Key("stepped")
        .value(applied > 0u)
        .Key("rewind_frames")
        .value(static_cast<u64>(remaining))
        .EndObject();
    return sim::DevCommandResult::Ok({}, w.Take());
}

[[nodiscard]] sim::DevCommandResult MakeReloadShadersDevResult(bool ok, usize count, StrView err_view) {
    const Str err = ok ? Str{"none"} : Str{err_view};
    const Str msg = Str{"DEV reload_shaders ok="} + (ok ? "1" : "0") + " count=" + IntToStr(count) + " err=" + err;
    core::json::Writer w{};
    w.BeginObject()
        .Key("ok")
        .value(ok)
        .Key("count")
        .value(static_cast<u64>(count))
        .Key("err")
        .value(StrView{err})
        .EndObject();
    return sim::DevCommandResult{.ok = ok, .message = msg, .data_json = w.Take(), .error = ok ? Str{} : err};
}

[[nodiscard]] sim::DevCommandResult MakeCookInspectDevResult(const core::cook::CookRunSummary& summary,
                                                             const Str& catalog) {
    const Str msg = Str{"DEV cook_inspect warm="} + (summary.warm_boot_fast_path ? "1" : "0") +
                    " assets=" + IntToStr(summary.total_assets) + " cooked=" + IntToStr(summary.cooked_count) +
                    " hits=" + IntToStr(summary.cache_hit_count) +
                    " elapsed_ms=" + std::format("{}", summary.elapsed_ms) + " catalog=" + catalog;
    core::json::Writer w{};
    w.BeginObject()
        .Key("warm")
        .value(summary.warm_boot_fast_path)
        .Key("assets")
        .value(static_cast<u64>(summary.total_assets))
        .Key("cooked")
        .value(static_cast<u64>(summary.cooked_count))
        .Key("hits")
        .value(static_cast<u64>(summary.cache_hit_count))
        .Key("elapsed_ms")
        .value(summary.elapsed_ms)
        .Key("catalog")
        .RawJson(catalog.empty() ? StrView{"{}"} : StrView{catalog})
        .EndObject();
    return sim::DevCommandResult::Ok(msg, w.Take());
}

[[nodiscard]] sim::DevCommandResult MakeVfxValidateDevResult(const LiveVfxSweepSummary& sweep) {
    const bool all_passed = sweep.passed_motifs == sweep.total_motifs && sweep.total_anomalies == 0u;
    const Str msg = Str{"DEV vfx_validate passed="} + (all_passed ? "1" : "0") +
                    " motifs=" + IntToStr(sweep.passed_motifs) + "/" + IntToStr(sweep.total_motifs) +
                    " anomalies=" + IntToStr(sweep.total_anomalies) +
                    " peak_particles=" + IntToStr(sweep.peak_particles);
    core::json::Writer w{};
    w.BeginObject()
        .Key("passed")
        .value(all_passed)
        .Key("passed_motifs")
        .value(static_cast<u64>(sweep.passed_motifs))
        .Key("total_motifs")
        .value(static_cast<u64>(sweep.total_motifs))
        .Key("anomalies")
        .value(static_cast<u64>(sweep.total_anomalies))
        .Key("peak_particles")
        .value(static_cast<u64>(sweep.peak_particles))
        .EndObject();
    return sim::DevCommandResult{
        .ok = all_passed,
        .message = msg,
        .data_json = w.Take(),
        .error = all_passed ? Str{} : Str{"vfx anomalies detected"},
    };
}

struct QaAttestInputs {
    LiveVfxSweepSummary sweep{};
    u64 xruns = 0u;
    bool vanilla = false;
    bool cooker_initialized = false;
    core::cook::CookRunSummary cook_summary{};
    bool ui_ok = false;
    u32 replaced_ui_mask = 0u;
    StrView driver_name{};
    usize ext_pack_count = 0u;
};

[[nodiscard]] sim::DevCommandResult MakeQaAttestDevResult(const QaAttestInputs& in) {
    const bool vfx_ok = in.sweep.passed_motifs == in.sweep.total_motifs && in.sweep.total_anomalies == 0u;
    const bool cook_ok = in.vanilla || (in.cooker_initialized && in.cook_summary.total_assets > 0u);
    core::qa::AttestationReport report{};
    report.builder_id = "engine.client";
    report.audio_vanilla_zero_lsb = in.vanilla;
    report.gates.push_back({.gate_id = "vfx_lighting",
                            .tier = "T1",
                            .passed = vfx_ok,
                            .metric_summary = IntToStr(in.sweep.passed_motifs) + "/" + IntToStr(in.sweep.total_motifs) +
                                              " anomalies=" + IntToStr(in.sweep.total_anomalies)});
    report.gates.push_back({.gate_id = "audio_xruns",
                            .tier = "T1",
                            .passed = in.xruns == 0u,
                            .metric_summary = Str{"xruns="} + IntToStr(in.xruns)});
    report.gates.push_back({.gate_id = "asset_cooker",
                            .tier = "T1",
                            .passed = cook_ok,
                            .duration_ms = in.cook_summary.elapsed_ms,
                            .metric_summary = Str{"assets="} + IntToStr(in.cook_summary.total_assets) +
                                              " warm=" + (in.cook_summary.warm_boot_fast_path ? "1" : "0")});
    report.gates.push_back({.gate_id = "overlay_ui",
                            .tier = "T1",
                            .passed = in.ui_ok,
                            .metric_summary = Str{"mask="} + IntToStr(in.replaced_ui_mask)});
    report.gates.push_back(
        {.gate_id = "renderer_device",
         .tier = "T1",
         .passed = in.driver_name != "unavailable",
         .metric_summary = Str{"driver="} + Str{in.driver_name} + " ext_packs=" + IntToStr(in.ext_pack_count)});
    const auto passed = static_cast<usize>(std::ranges::count_if(report.gates, [](const auto& g) { return g.passed; }));
    const Str json = core::qa::BuildAttestationStatementJson(report);
    const bool verified = core::qa::VerifyAttestationStatementJson(json);
    const bool all_passed = passed == report.gates.size();
    const Str msg = Str{"DEV qa_attest verified="} + (verified ? "1" : "0") + " gates=" + IntToStr(passed) + "/" +
                    IntToStr(report.gates.size()) + " all_passed=" + (all_passed ? "1" : "0");
    core::json::Writer w{};
    w.BeginObject()
        .Key("verified")
        .value(verified)
        .Key("gates_passed")
        .value(static_cast<u64>(passed))
        .Key("gates_total")
        .value(static_cast<u64>(report.gates.size()))
        .Key("all_passed")
        .value(all_passed)
        .Key("attestation")
        .RawJson(json.empty() ? StrView{"{}"} : StrView{json})
        .EndObject();
    return sim::DevCommandResult{
        .ok = verified && all_passed,
        .message = msg,
        .data_json = w.Take(),
        .error = (verified && all_passed) ? Str{} : Str{"qa attestation gate failed"},
    };
}

[[nodiscard]] sim::DevCommandResult ForwardGameDevCommand(sim::GameHost& host, const sim::DevCommandContext& ctx) {
    Str forward{ctx.args};
    if (ctx.json) {
        if (!forward.empty()) forward.push_back(' ');
        forward.append("--json");
    }
    Str reply;
    const bool ok = host.ExecDevCommand(forward, reply);
    if (ctx.json) {
        if (const auto env = sim::ParseDevEnvelope(reply); env.has_value()) return *env;
        const auto parsed = core::json::ParseText(reply);
        if (parsed && parsed->IsObject()) {
            return ok ? sim::DevCommandResult::Ok({}, reply) : sim::DevCommandResult::Err(reply);
        }
    }
    if (!ok) return sim::DevCommandResult::Err(reply.empty() ? StrView{"game command failed"} : StrView{reply});
    auto result = sim::DevCommandResult::FromText(std::move(reply));
    if (!result.message.empty()) result.message.insert(0u, "DEV ");
    return result;
}

} // namespace

void Client::HandleHostCommands(Command& cmd) {
    auto& host = m_sim.host;
    const auto& options = m_sim.options;
    const auto* module = host.ModuleApi();
    const bool reloadable =
        module ? (module->flags & contract::kModuleFlagHotReloadable) != 0 : m_sim.bridge.frame.reload_safe;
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
        ReloadModsAndShaders();
    }
    if (cmd.input.pressed_mask & InputKeyShare) {
        Report("Player diagnostic");
        ++m_session.shares;
    }
    if ((cmd.input.pressed_mask & InputKeyRewind) != 0u && !options.vanilla && m_sim.rewind.Capacity() > 0u &&
        !m_sim.rewind.Empty()) {
        sim::studio::ScopedResimulation resim_guard{m_sim.pie};
        if (m_sim.rewind.StepBack(m_sim.host)) {
            ResetFrameAfterRewind();
            ClearInputEdges(cmd.input);
            cmd.frames = 0u;
            return;
        }
    }
}

// Caller guarantees mods are allowed and the session is not vanilla.
void Client::ReloadModsAndShaders() {
    const auto& options = m_sim.options;
    if (auto reloaded = ReloadHostMountsAndMods(m_core.vfs, m_sim.host, options); !reloaded) {
        std::cerr << "Mod reload rejected: " << reloaded.error() << '\n';
    } else {
        m_sim.rewind.InvalidateHistory();
        if (const auto ext_res = m_present.renderer.ReloadSpriteExtensions(m_core.vfs.Snapshot()); !ext_res) {
            std::cerr << "Sprite extensions reload warning: " << ext_res.error() << '\n';
        }
        if (m_present.overlay_host && options.ui_document.empty()) {
            LoadPackOverlayScreens();
            m_present.ui_router.SyncToHost(*m_present.overlay_host);
        }
    }
    if (!m_present.renderer.ReloadShaders()) {
        std::cerr << "Shader reload rejected: " << m_present.renderer.LastShaderError() << '\n';
    }
}

// Re-syncs the rewind tick and drops presentation side effects queued by the frames just undone.
void Client::ResetFrameAfterRewind() {
    m_sim.rewind_tick = m_sim.rewind.LatestTick().value_or(0u);
    m_present.renderer.SeekVisualFx(static_cast<f32>(static_cast<f64>(m_sim.rewind_tick) * m_session.tick_seconds));
    m_sim.bridge.frame.audio_triggers.clear();
    m_sim.bridge.frame.audio_commands.clear();
    m_sim.bridge.frame.vfx_cues.clear();
    m_sim.bridge.frame.ui_commands.notifications.clear();
    m_sim.bridge.frame.rumble = {};
    m_sim.late_input.clear();
}

void Client::RecordRewindFrame(const InputSnapshot& input) {
    if (m_sim.options.vanilla || sim::IsResimulating() || m_sim.rewind.Capacity() == 0u) return;
    constexpr f64 kClockPhaseScale = 65536.0;
    const auto& svc = m_sim.host.Services();
    HostRewindMetadata meta{};
    meta.frame_index = svc.frame_index != nullptr ? svc.frame_index(svc.host) : (m_sim.rewind_tick + 1u);
    const f64 clamped_alpha = std::clamp(m_sim.bridge.present_alpha, 0.0, 1.0);
    meta.clock_phase = static_cast<u64>(clamped_alpha * kClockPhaseScale);
    meta.prev_buttons = input.held_mask;
    meta.pending_edges = input.pressed_mask;
    meta.host_rng_state = EncodeHostRngState(m_core.rng);
    meta.identity = m_sim.rewind.Identity();
    if (m_sim.rewind.Push(m_sim.rewind_tick + 1u, m_sim.host, meta)) {
        ++m_sim.rewind_tick;
    }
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
        if (const auto* root = tree.Find(ModGuiTree::RootId(anchor))) {
            pending.insert(pending.end(), root->children.begin(), root->children.end());
        }
    }
    for (usize index = 0; index < pending.size(); ++index) {
        const auto* node = tree.Find(pending[index]);
        if (!node || !node->visible) continue;
        pending.insert(pending.end(), node->children.begin(), node->children.end());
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

void Client::ExtractGameFrame() {
    auto& bridge = m_sim.bridge;
    const bool paused = m_session.paused || m_sim.pie.Mode() == sim::studio::PieMode::Paused;
    m_sim.host.RenderExtract(paused ? 1.0 : bridge.present_alpha, m_services.post_config.precise_geometry);
    const auto& ui = bridge.frame.ui_commands;
    if (ui.bindings.empty() && ui.show_screens.empty() && ui.hide_screens.empty() && ui.notifications.empty()) return;
    // Modules may submit UI during extraction. The tick already advanced notification time.
    SyncOverlayCommands(0.0f);
    bridge.frame.ui_replaced_screens_mask = ActiveReplacedUiScreensMask();
}

void Client::RenderOverlay(ScopedOverlayDraw& draw, bool interpolated) {
    if (!OverlayEnabled()) return;
    RenderModWidgets();
    auto* host = m_present.overlay_host.get();
    if (!host || !host->HasActiveDocument()) return;
    const auto rect = OverlayRect();
    if (rect.IsEmpty()) return;
    const UVec2 viewport{rect.w, rect.h};
    if (m_present.overlay_viewport != viewport) {
        m_present.overlay_viewport = viewport;
        host->Resize(rect.w, rect.h);
        m_present.overlay_frame.InvalidateCache();
    }
    if (!interpolated) {
        host->AdvanceClock(m_session.tick_seconds);
    }
    draw.Emit(*host, m_present.overlay_frame, viewport, m_present.window.HasFocus(), kDefaultOverlayLayer);
}

void Client::SyncRendererActiveArea() noexcept {
    if (const auto area_id = ParseTrailingAreaDigits(m_sim.bridge.frame.location); area_id.has_value()) {
        m_present.renderer.SetActiveAreaId(*area_id);
    }
}

void Client::PresentFrame(const Command& cmd, bool extract_game, bool take_screenshot, cstr error_msg) {
    SyncViewportForFrame();
    if (extract_game && !m_present.media.PlayingMovie()) ExtractGameFrame();
    SyncRendererActiveArea();
    ScopedOverlayDraw overlay{m_sim.bridge.frame};
    RenderOverlay(overlay);
    if (take_screenshot) Screenshot();
    m_present.renderer.SetPostConfig(m_services.post_config);
    m_present.renderer.DrainRetiredMeshes(m_sim.bridge);
    if (!m_present.renderer.Draw(m_sim.bridge.frame, m_session.window_size.x, m_session.window_size.y,
                                 cmd.capture.empty() ? nullptr : cmd.capture.c_str(), &m_sim.bridge))
        throw std::runtime_error(error_msg);
}

void Client::PresentSingleFrame(const Command& cmd, bool last, bool snapshot, Clock::time_point frame_start) {
    SyncRendererActiveArea();
    ScopedOverlayDraw overlay{m_sim.bridge.frame};
    RenderOverlay(overlay);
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
        if (present) {
            PresentFrame(cmd, true, take_snapshot, "paused PIE frame presentation failed");
        } else if (take_snapshot) {
            Screenshot();
        }
        ClearInputEdges(cmd.input);
        return;
    }
    if (m_sim.pie.IsActive()) {
        (void)m_sim.pie.ApplyPreSimPatches();
        (void)m_sim.pie.StepFrame(m_session.tick_seconds);
    }
    const InputSnapshot effective_input = (pie_mode == sim::studio::PieMode::Simulate) ? InputSnapshot{} : cmd.input;
    if (!m_present.media.PresentOpening(bridge.frame, m_session.tick_seconds, bridge.width, bridge.height)) {
        TickGame(effective_input, m_session.tick_seconds, fast, extract);
        RecordRewindFrame(effective_input);
    }
    ClearInputEdges(cmd.input);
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
    std::cerr << "EDITOR pie ok=" << (ok ? 1 : 0) << " mode=" << sim::studio::PieModeName(m_sim.pie.Mode())
              << " active=" << (m_sim.pie.IsActive() ? 1 : 0)
              << " studio_cam=" << (m_sim.pie.IsStudioCameraActive() ? 1 : 0) << " ticks=" << m_sim.pie.TotalSimTicks()
              << " patches=" << m_sim.pie.PendingPatchCount() << '\n';
}

void Client::RegisterDevCommands(sim::DevCommandRegistry& registry) {
    (void)registry.RegisterCommand({.name = "rewind",
                                    .category = "session",
                                    .usage = "rewind [steps] [--json]",
                                    .summary = "step simulation backwards by N rewind frames",
                                    .mutates_state = true},
                                   [this](const sim::DevCommandContext& ctx) {
                                       sim::studio::ScopedResimulation resim_guard{m_sim.pie};
                                       const Str arg_copy{ctx.args};
                                       const long parsed =
                                           ctx.args.empty() ? 1L : std::strtol(arg_copy.c_str(), nullptr, 10);
                                       const usize steps =
                                           std::min(parsed > 0 ? static_cast<usize>(parsed) : 1u, m_sim.rewind.Size());
                                       usize applied = 0u;
                                       while (applied < steps && m_sim.rewind.StepBack(m_sim.host)) ++applied;
                                       if (applied > 0u) ResetFrameAfterRewind();
                                       return MakeRewindDevResult(applied, m_sim.rewind.Size());
                                   });

    if (m_sim.options.dev_mode) {
        (void)registry.RegisterCommand({.name = "reload_shaders",
                                        .category = "render",
                                        .usage = "reload_shaders [dir] [--json]",
                                        .summary = "reload runtime shaders from optional directory",
                                        .mutates_state = true},
                                       [this](const sim::DevCommandContext& ctx) {
                                           const Str dir{ctx.args};
                                           const bool ok =
                                               m_present.renderer.ReloadShaders(dir.empty() ? nullptr : dir.c_str());
                                           return MakeReloadShadersDevResult(ok, m_present.renderer.ShaderReloadCount(),
                                                                             m_present.renderer.LastShaderError());
                                       });
        (void)registry.RegisterCommand({.name = "cook_inspect",
                                        .category = "assets",
                                        .usage = "cook_inspect [--json]",
                                        .summary = "inspect startup asset cooker summary and catalog"},
                                       [this](const sim::DevCommandContext&) {
                                           return MakeCookInspectDevResult(m_session.last_cook_summary,
                                                                           m_session.cooker.InspectCatalogJson());
                                       });
        (void)registry.RegisterCommand({.name = "vfx_validate",
                                        .category = "qa",
                                        .usage = "vfx_validate [--json]",
                                        .summary = "run live VFX motif validation sweep"},
                                       [this](const sim::DevCommandContext&) {
                                           return MakeVfxValidateDevResult(RunLiveVfxValidationSweep(
                                               m_present.renderer.ActiveWorldLighting(), m_session.window_size));
                                       });
        (void)registry.RegisterCommand(
            {.name = "qa_attest",
             .category = "qa",
             .usage = "qa_attest [--json]",
             .summary = "run runtime QA gates and verify attestation statement"},
            [this](const sim::DevCommandContext&) {
                return MakeQaAttestDevResult(QaAttestInputs{
                    .sweep = RunLiveVfxValidationSweep(m_present.renderer.ActiveWorldLighting(), m_session.window_size),
                    .xruns = m_present.media.XrunCount(),
                    .vanilla = m_sim.options.vanilla,
                    .cooker_initialized = m_session.cooker_initialized,
                    .cook_summary = m_session.last_cook_summary,
                    .ui_ok = !m_present.document_ui_enabled ||
                             (m_present.overlay_host && m_present.overlay_host->IsInitialized()),
                    .replaced_ui_mask = ActiveReplacedUiScreensMask(),
                    .driver_name = m_present.renderer.DriverName(),
                    .ext_pack_count = m_present.renderer.SpriteExtensions().PackCount(),
                });
            });
        (void)registry.RegisterCommand(
            {.name = "game",
             .category = "game",
             .usage = "game <subcommand> [args...] [--json]",
             .summary = "forward a dev command to the active game module",
             .mutates_state = true},
            [this](const sim::DevCommandContext& ctx) { return ForwardGameDevCommand(m_sim.host, ctx); });
    }
}

void Client::HandleDevCommand(const Command& cmd) {
    StrView rest = TrimAscii(StrView{cmd.dev_command});
    const StrView verb = sim::NextDevArg(rest);
    if (verb.empty()) return;
    if (!m_sim.options.dev_mode && verb != "rewind") {
        FailClientReplay(*this, "dev command requires --dev-mode");
        return;
    }

    sim::DevCommandRegistry registry{};
    RegisterDevCommands(registry);
    const auto result = registry.Dispatch(cmd.dev_command);
    if (DevCommandWantsJson(rest)) {
        std::cerr << sim::FormatDevEnvelope(verb, result) << '\n';
    } else if (!result.message.empty()) {
        std::cerr << result.message << '\n';
    }
    if (!result.ok) FailClientReplay(*this, result.error.empty() ? cmd.dev_command : result.error);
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
    const u32 speed = m_sim.options.vanilla ? 1u : m_present.settings.gameplay.fast_forward_speed;
    const u32 ff_mult = ResolveFastForwardMultiplier(speed, m_session.paused, m_present.media.PlayingMovie(), fast_held,
                                                     kMultiplayerActive);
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
