#include <engine/client/render/visual_fx.hpp>

#include "client.hpp"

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

} // namespace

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
    m_sim.runtime.BeginFrame(dt);
    m_sim.host.Tick(dt);
    if (!options.vanilla) {
        m_present.renderer.StepVisualFx(static_cast<f32>(dt));
    }
    const bool update_media = !options.standalone || !options.packs.empty() || m_sim.playback_stream.has_value();
    ProcessPlaybackStream(fast);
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
    if (bridge.frame.rumble.duration_ms > 0u) {
        const FeedbackGatePolicy gate{
            .vanilla = options.vanilla,
            .focused = !options.offscreen && m_present.window.HasFocus(),
        };
        const FilteredRumble filtered =
            FilterRumbleOutput(gate, FeedbackCategory::Combat, bridge.frame.rumble.low_frequency,
                               bridge.frame.rumble.high_frequency, bridge.frame.rumble.duration_ms);
        if (filtered.active) {
            m_present.window.Rumble(filtered.low_frequency, filtered.high_frequency, filtered.duration_ms);
        }
        bridge.frame.rumble = {};
    }
    bridge.frame.ui_commands = {};
    m_sim.runtime.EndFrame();
}

} // namespace client
