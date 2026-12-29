#include <engine/client/render/vfx_validator.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/qa_attestation.hpp>

#include "client.hpp"

#include <algorithm>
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
            if (!options.vanilla) (void)m_present.renderer.ReloadSpriteExtensions(m_core.vfs.Snapshot());
        }
    }
    if (cmd.input.pressed_mask & InputKeyShare) {
        Report("Player diagnostic");
        ++m_session.shares;
    }
    if ((cmd.input.pressed_mask & InputKeyRewind) != 0u && !options.vanilla && m_sim.rewind.Capacity() > 0u &&
        !m_sim.rewind.Empty()) {
        if (m_sim.rewind.StepBack(m_sim.host)) {
            m_sim.rewind_tick = m_sim.rewind.LatestTick().value_or(0u);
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
    return ShouldRenderOverlayHost(widgets || (host && host->IsInitialized()),
                                   widgets || (host && host->HasActiveDocument()), m_present.media.PlayingMovie(),
                                   native);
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

void Client::PresentFrame(const Command& cmd, bool extract_game, bool take_screenshot, cstr error_msg) {
    SyncViewportForFrame();
    if (extract_game && !m_present.media.PlayingMovie()) m_sim.host.RenderExtract(m_sim.bridge.present_alpha);
    RenderOverlay();
    if (take_screenshot) Screenshot();
    m_present.renderer.SetPostConfig(m_services.post_config);
    m_present.renderer.DrainRetiredMeshes(m_sim.bridge);
    if (!m_present.renderer.Draw(m_sim.bridge.frame, m_session.window_size.x, m_session.window_size.y,
                                 cmd.capture.empty() ? nullptr : cmd.capture.c_str(), &m_sim.bridge))
        throw std::runtime_error(error_msg);
}

void Client::PresentSingleFrame(const Command& cmd, bool last, bool snapshot, Clock::time_point frame_start) {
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
    if (!m_present.media.PresentOpening(bridge.frame, m_session.tick_seconds, bridge.width, bridge.height)) {
        TickGame(cmd.input, m_session.tick_seconds, fast, extract);
        if (!options.vanilla && m_sim.rewind.Capacity() > 0u) {
            constexpr f64 kClockPhaseScale = 65536.0;
            const auto& svc = m_sim.host.Services();
            HostRewindMetadata meta{};
            meta.frame_index = svc.frame_index != nullptr ? svc.frame_index(svc.host) : (m_sim.rewind_tick + 1u);
            const f64 clamped_alpha = std::clamp(bridge.present_alpha, 0.0, 1.0);
            meta.clock_phase = static_cast<u64>(clamped_alpha * kClockPhaseScale);
            meta.prev_buttons = cmd.input.held_mask;
            meta.pending_edges = cmd.input.pressed_mask;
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

void Client::Step(Command cmd) {
    if (!cmd.dev_command.empty()) {
        constexpr StrView kRewindPrefix = "rewind ";
        constexpr StrView kGamePrefix = "game ";
        if (cmd.dev_command == "rewind" || cmd.dev_command.starts_with(kRewindPrefix)) {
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
                m_sim.late_input.clear();
            }
        } else if (m_sim.options.dev_mode && cmd.dev_command == "vfx_validate") {
            const VfxCatalogEntry probe{.id = 1u, .name = "slash_probe", .category = "combat"};
            const VfxValidationReport report = ValidateVfxEffectRun(probe, WorldLightingState{});
            std::cerr << "DEV vfx_validate passed=" << (report.passed ? 1 : 0)
                      << " anomalies=" << report.anomalies.size() << '\n';
        } else if (m_sim.options.dev_mode && cmd.dev_command == "qa_attest") {
            core::qa::AttestationReport report{};
            report.builder_id = "engine.client";
            report.gates.push_back({.gate_id = "runtime", .tier = "T1", .passed = true, .metric_summary = "ok"});
            const Str json = core::qa::BuildAttestationStatementJson(report);
            std::cerr << "DEV qa_attest verified=" << (core::qa::VerifyAttestationStatementJson(json) ? 1 : 0) << '\n';
        } else if (m_sim.options.dev_mode && cmd.dev_command.starts_with(kGamePrefix)) {
            Str reply;
            if (m_sim.host.ExecDevCommand(StrView{cmd.dev_command}.substr(kGamePrefix.size()), reply) &&
                !reply.empty()) {
                std::cerr << "DEV " << reply << '\n';
            }
        }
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
