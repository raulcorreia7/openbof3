#include <engine/client/audio/audio.hpp>
#include <engine/platform/sdl/audio_device.hpp>

#include <algorithm>
#include <memory>

namespace client {

namespace {

void SoundWorldPullCallback(void* userdata, f32* out_interleaved, u32 frames, u32 channels) noexcept {
    auto* self = static_cast<SoundWorld*>(userdata);
    if (self != nullptr) self->RenderAudioFrames(out_interleaved, frames, channels);
}

} // namespace

bool SoundWorld::OpenOutputStream() {
    CloseOutputStream();
    auto device = std::make_unique<platform::AudioOutputDevice>();
    platform::AudioDeviceConfig config{};
    config.sample_rate = m_sample_rate;
    config.channels = m_channels;
    config.max_block_frames =
        std::max<u32>(1u, static_cast<u32>(m_synth_scratch.size() / std::max<u32>(m_channels, 1u)));
    if (!device->Open(config, &SoundWorldPullCallback, this)) {
        return false;
    }
    m_output_device = std::move(device);
    return true;
}

void SoundWorld::CloseOutputStream() noexcept {
    if (m_output_device) {
        m_xrun_count.fetch_add(m_output_device->XrunCount(), std::memory_order_relaxed);
        m_output_device->Close();
        m_output_device.reset();
    }
}

bool SoundWorld::IsOutputStreamOpen() const noexcept {
    return m_output_device != nullptr && m_output_device->IsOpen();
}

} // namespace client
