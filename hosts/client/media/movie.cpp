#include "internal.hpp"

#include <algorithm>
#include <fstream>

namespace client {

void Media::Movie::Mix(void* user, float* output, u32 count, u32 channels, u32) {
    if (channels != 2) return;
    auto& self = *static_cast<Movie*>(user);
    Vec2 sample{};
    for (usize i = 0; i < count && self.samples.Pop(sample); ++i) {
        output[i * 2] = sample.x;
        output[i * 2 + 1] = sample.y;
    }
}

bool Media::Movie::PullInputFrame(u32 ch, Vec2& out) {
    while (audio_scratch_pos >= audio_scratch_frames) {
        if (samples.FreeSpace() < kMaxOpusPacketFrames) return false;
        if (!decoder->DecodeNextAudioPcm(audio_scratch)) return false;
        audio_scratch_pos = 0;
        audio_scratch_frames = audio_scratch.size() / ch;
    }
    const f32 l = audio_scratch[audio_scratch_pos * ch];
    const f32 r = ch > 1u ? audio_scratch[audio_scratch_pos * ch + 1u] : l;
    ++audio_scratch_pos;
    out = Vec2{l, r};
    return true;
}

void Media::Movie::PumpPassthrough(u32 ch) {
    for (;;) {
        while (audio_scratch_pos < audio_scratch_frames) {
            const f32 l = audio_scratch[audio_scratch_pos * ch];
            const f32 r = ch > 1u ? audio_scratch[audio_scratch_pos * ch + 1u] : l;
            if (!samples.Push({l, r})) return;
            ++audio_scratch_pos;
        }
        if (samples.FreeSpace() < kMaxOpusPacketFrames) return;
        if (!decoder->DecodeNextAudioPcm(audio_scratch)) return;
        audio_scratch_pos = 0;
        audio_scratch_frames = audio_scratch.size() / ch;
    }
}

void Media::Movie::PumpResampled(u32 ch, f64 step) {
    if (resample_seed_state == 0u) {
        if (!PullInputFrame(ch, prev_sample)) return;
        resample_seed_state = 1u;
        resample_pos = 0.0;
    }
    if (resample_seed_state == 1u) {
        if (!PullInputFrame(ch, curr_sample)) return;
        resample_seed_state = 2u;
    }
    while (samples.FreeSpace() > 0u) {
        while (resample_pos >= 1.0) {
            Vec2 next{};
            if (!PullInputFrame(ch, next)) return;
            prev_sample = curr_sample;
            curr_sample = next;
            resample_pos -= 1.0;
        }
        const f32 t = static_cast<f32>(resample_pos);
        const Vec2 interp{prev_sample.x + (curr_sample.x - prev_sample.x) * t,
                          prev_sample.y + (curr_sample.y - prev_sample.y) * t};
        if (!samples.Push(interp)) return;
        resample_pos += step;
    }
}

void Media::Movie::PumpAudio() {
    if (!decoder || decoder->AudioSampleRate() == 0u || output_rate == 0u) return;
    const u32 rate = decoder->AudioSampleRate();
    const u32 ch = std::max(1u, decoder->AudioChannels());

    // Fast exact 1:1 passthrough when decoded rate matches output device rate (e.g. 48 kHz Opus).
    if (rate == output_rate) {
        PumpPassthrough(ch);
        return;
    }

    // Linear-interpolation resampling (eliminates ZOH aliasing and never drops packet remainders).
    PumpResampled(ch, static_cast<f64>(rate) / static_cast<f64>(output_rate));
}

bool Media::Movie::Open(cstr path, SoundWorld& engine) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const auto sz = in.tellg();
    if (sz <= 0) return false;
    std::vector<byte> raw(static_cast<usize>(sz));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()))) return false;

    auto opened = core::OpenWebmAv1Movie(std::move(raw));
    if (!opened) return false;
    decoder = std::move(*opened);
    output_rate = engine.SampleRate();
    audio_scratch_pos = 0;
    audio_scratch_frames = 0;
    resample_seed_state = 0u;
    resample_pos = 0.0;
    PumpAudio();
    return engine.AttachSynthNode({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "movie", this, Mix});
}

bool Media::Movie::Step(f64 dt) {
    if (!decoder || decoder->HasEnded()) return false;
    PumpAudio();
    const f64 fps = decoder->Framerate() > 0.0 ? decoder->Framerate() : 30.0;
    frame_accum += dt * fps;
    while (frame_accum >= 1.0 || frames == 0u) {
        if (frames > 0u) frame_accum -= 1.0;
        if (!decoder->DecodeNextFrameRgba(image.rgba)) return false;
        image.width = decoder->Width();
        image.height = decoder->Height();
        ++frames;
        if (frame_accum < 1.0) break;
    }
    return !decoder->HasEnded();
}

} // namespace client
