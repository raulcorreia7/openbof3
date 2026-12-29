#include <engine/client/render/visual_fx.hpp>
#include <engine/core/hash.hpp>

#include "client.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace client {

using namespace core;
using namespace sim;

namespace {

void SubmitFramePcm(sim::RenderFrameOutput& frame, Media& media, bool offscreen, bool fast) {
    if (!fast) {
        const auto mode = offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
        media.Submit(frame.pcm_buffer, frame, mode);
    }
    frame.pcm_buffer.clear();
}

void SyncValue(IOverlayHost& host, const UIBindingUpdate& update) {
    using Kind = UIBindingUpdate::Kind;
    switch (update.kind) {
    case Kind::Bool:
        host.SyncBinding(update.key, update.flag ? "1" : "0");
        break;
    case Kind::Int:
        host.SyncBinding(update.key, IntToStr(update.integer));
        break;
    case Kind::Float: {
        Str value;
        AppendFloat(value, update.number);
        host.SyncBinding(update.key, value);
        break;
    }
    case Kind::Text:
        host.SyncBinding(update.key, update.text);
        break;
    }
}

void SyncNotifications(IOverlayHost& host, ui::NotificationQueue& queue, std::vector<UINotification>& incoming,
                       f32 dt) {
    if (queue.Tick(dt) == 0u && incoming.empty()) return;
    for (auto& notice : incoming) {
        queue.PushNotification({.severity = static_cast<ui::NotificationSeverity>(notice.severity),
                                .locale_key = std::move(notice.title),
                                .args = {{"body", std::move(notice.body)}},
                                .ttl_seconds = notice.ttl_sec});
    }
    usize index = 0u;
    for (const auto& notice : queue.Items()) {
        const Str prefix = "notifications[" + IntToStr(index++) + "].";
        host.SyncBinding(prefix + "severity", IntToStr(std::to_underlying(notice.severity)));
        host.SyncBinding(prefix + "title", notice.locale_key);
        for (const auto& arg : notice.args) host.SyncBinding(prefix + arg.key, arg.value);
    }
    host.SyncBinding("notifications.size", IntToStr(queue.Size()));
}

} // namespace

void Client::SyncOverlayCommands(f32 dt) {
    auto& commands = m_sim.bridge.frame.ui_commands;
    if (auto* host = m_present.overlay_host.get(); host && host->IsInitialized()) {
        for (const auto& binding : commands.bindings) SyncValue(*host, binding);
        SyncNotifications(*host, m_present.notifications, commands.notifications, dt);
        for (const auto& screen : commands.hide_screens) host->SetScreenVisible(screen, false);
        for (const auto& screen : commands.show_screens) host->SetScreenVisible(screen, true);
        if (m_present.preview.Active() && !host->HasActiveDocument()) {
            ApplyPreviewAction({.action_id = "preview-discard"});
        }
    }
    commands.hide_screens.clear();
    commands.show_screens.clear();
    commands.bindings.clear();
    commands.notifications.clear();
}

void Client::ApplyPreviewAction(const OverlayAction& action) {
    auto& preview = m_present.preview;
    auto& compare = m_present.compare;
    const auto& id = action.action_id;
    if (id == "tab-display" && !preview.Active()) {
        preview.Begin(m_present.settings, m_present.spaces.platform_res);
        compare = {};
    }
    if (!preview.Active()) return;
    if (id == "preview-scale") {
        i32 scale = 0;
        const auto end = action.value.data() + action.value.size();
        const auto parsed = std::from_chars(action.value.data(), end, scale);
        if (parsed.ec != std::errc{} || parsed.ptr != end) return;
        preview.Draft().ui.ui_scale_percent =
            std::clamp(scale, settings::kMinUiScalePercent, settings::kMaxUiScalePercent);
    } else if (id == "preview-compare") {
        compare.SetMode(ui::StudioCompareMode::Blink);
        compare.ToggleBlink();
        preview.SetCompareHeld(compare.BlinkShowingB());
    } else if (id == "preview-apply") {
        (void)preview.ConfirmApply(m_present.settings);
    } else if (id == "preview-discard" || id == "cancel") {
        auto window = m_present.spaces.platform_res;
        preview.DiscardChanges(m_present.settings, window);
    }
    if (!preview.Active()) compare.SetMode(ui::StudioCompareMode::Off);
    m_present.renderer.SetCompareSplit(compare.Mode() == ui::StudioCompareMode::Wipe ? compare.WipeRatio() : 0.0f);
    m_present.overlay_host->SyncBinding("preview.pending", preview.HasUnappliedChanges() ? "1" : "0");
    m_present.overlay_host->SyncBinding("preview.original", preview.CompareHeld() ? "1" : "0");
    SyncViewportForFrame();
}

std::vector<OverlayAction> Client::DrainOverlayActions() {
    return std::exchange(m_present.pending_actions, {});
}

void Client::UpdateHaptics(f32 dt) {
    constexpr f32 kMsPerSecond = 1000.0f;
    constexpr f32 kMotorRange = std::numeric_limits<u16>::max();
    const auto& options = m_sim.options;
    const auto& feedback = m_present.settings.gameplay;
    const FeedbackGatePolicy gate{.vanilla = options.vanilla || m_sim.bridge.perf.vanilla_mode,
                                  .focused = !options.offscreen && m_present.window.HasFocus(),
                                  .combat_vib = feedback.vibration_combat,
                                  .ui_vib = feedback.vibration_ui};
    const auto pulse = std::exchange(m_sim.bridge.frame.rumble, {});
    auto output = FilterRumbleOutput(gate, FeedbackCategory::Combat, pulse.low_frequency, pulse.high_frequency,
                                     pulse.duration_ms);
    const auto motors = m_present.haptics.Step(dt * kMsPerSecond);
    if (!output.active && motors.active) {
        auto ui_gate = gate;
        ui_gate.vibration_strength = static_cast<f32>(feedback.vibration_strength) / settings::kMaxVibrationStrength;
        output = FilterRumbleOutput(ui_gate, FeedbackCategory::Ui, motors.low_u16 / kMotorRange,
                                    motors.high_u16 / kMotorRange, static_cast<u32>(std::ceil(kHapticQuantumMs)));
    }
    if (output.active) m_present.window.Rumble(output.low_frequency, output.high_frequency, output.duration_ms);
}

void Client::ProcessPlaybackStream(bool fast) {
    auto* stream = m_sim.playback_stream ? &*m_sim.playback_stream : nullptr;
    if (!stream) return;
    if (stream->stereo.size() % 2 != 0) throw std::runtime_error("incomplete stereo frame");
    if (IsPcmCaptureOpen()) {
        WritePcmCapture(stream->stereo);
        m_sim.bridge.frame.counters.emplace_back("sample_rate", stream->sample_rate);
    }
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
    if (!options.offscreen) {
        bridge.input.input_glyph_family = static_cast<u8>(m_present.window.ActiveInputGlyphFamily());
    }
    ForwardOverlayInput(bridge.input);
    for (const OverlayAction& action : DrainOverlayActions()) {
        i64 parsed_value = 0;
        if (!action.value.empty()) {
            const char* end = action.value.data() + action.value.size();
            const auto res = std::from_chars(action.value.data(), end, parsed_value);
            if (res.ec != std::errc{} || res.ptr != end) parsed_value = 0;
        }
        bridge.frame.ui_action_queue.push_back(UiActionEvent{
            .action_type = static_cast<u32>(action.kind),
            .screen_id = OverlayScreenMask(action.screen_id),
            .element_hash = core::Fnv1a64Str(action.action_id),
            .value_i64 = parsed_value,
        });
    }
    m_sim.runtime.BeginFrame(dt);
    m_sim.host.Tick(dt);
    if (!options.vanilla) {
        m_present.renderer.StepVisualFx(static_cast<f32>(dt));
    }
    const bool update_media = !options.standalone || !options.packs.empty() || m_sim.playback_stream.has_value();
    ProcessPlaybackStream(fast);
    SyncOverlayCommands(static_cast<f32>(dt));
    bridge.frame.ui_replaced_screens_mask = ActiveReplacedUiScreensMask();
    if (extract && !m_present.media.PlayingMovie()) m_sim.host.RenderExtract(bridge.present_alpha);
    if (!bridge.frame.pcm_buffer.empty() && bridge.frame.pcm_sample_rate != 0u) {
        WritePcmCapture(bridge.frame.pcm_buffer);
        SubmitFramePcm(bridge.frame, m_present.media, options.offscreen, fast);
    }
    m_present.media.ApplyFrameAudio(bridge.frame);
    if (update_media) {
        m_present.media.Update(bridge.frame, dt, bridge.width, bridge.height);
    } else {
        bridge.frame.audio_triggers.clear();
    }
    UpdateHaptics(static_cast<f32>(dt));
    m_sim.runtime.EndFrame();
}

} // namespace client
