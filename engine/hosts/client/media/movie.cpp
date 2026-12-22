#include "internal.hpp"

#include <algorithm>
#include <fstream>

namespace engine::client {

void Media::Movie::mix(void* user, float* output, u32 count, u32 channels, u32) {
    if (channels != 2) return;
    auto& self = *static_cast<Movie*>(user);
    Vec2 sample{};
    for (usize i = 0; i < count && self.samples.pop(sample); ++i) {
        output[i * 2] = sample.x;
        output[i * 2 + 1] = sample.y;
    }
}

bool Media::Movie::pull_input_frame(u32 ch, Vec2& out) {
    while (audio_scratch_pos >= audio_scratch_frames) {
        if (samples.free_space() < kMaxOpusPacketFrames) return false;
        if (!decoder->decode_next_audio_pcm(audio_scratch)) return false;
        audio_scratch_pos = 0;
        audio_scratch_frames = audio_scratch.size() / ch;
    }
    const f32 l = audio_scratch[audio_scratch_pos * ch];
    const f32 r = ch > 1u ? audio_scratch[audio_scratch_pos * ch + 1u] : l;
    ++audio_scratch_pos;
    out = Vec2{l, r};
    return true;
}

void Media::Movie::pump_passthrough(u32 ch) {
    for (;;) {
        while (audio_scratch_pos < audio_scratch_frames) {
            const f32 l = audio_scratch[audio_scratch_pos * ch];
            const f32 r = ch > 1u ? audio_scratch[audio_scratch_pos * ch + 1u] : l;
            if (!samples.push({l, r})) return;
            ++audio_scratch_pos;
        }
        if (samples.free_space() < kMaxOpusPacketFrames) return;
        if (!decoder->decode_next_audio_pcm(audio_scratch)) return;
        audio_scratch_pos = 0;
        audio_scratch_frames = audio_scratch.size() / ch;
    }
}

void Media::Movie::pump_resampled(u32 ch, f64 step) {
    if (resample_seed_state == 0u) {
        if (!pull_input_frame(ch, prev_sample)) return;
        resample_seed_state = 1u;
        resample_pos = 0.0;
    }
    if (resample_seed_state == 1u) {
        if (!pull_input_frame(ch, curr_sample)) return;
        resample_seed_state = 2u;
    }
    while (samples.free_space() > 0u) {
        while (resample_pos >= 1.0) {
            Vec2 next{};
            if (!pull_input_frame(ch, next)) return;
            prev_sample = curr_sample;
            curr_sample = next;
            resample_pos -= 1.0;
        }
        const f32 t = static_cast<f32>(resample_pos);
        const Vec2 interp{prev_sample.x + (curr_sample.x - prev_sample.x) * t,
                          prev_sample.y + (curr_sample.y - prev_sample.y) * t};
        if (!samples.push(interp)) return;
        resample_pos += step;
    }
}

void Media::Movie::pump_audio() {
    if (!decoder || decoder->audio_sample_rate() == 0u || output_rate == 0u) return;
    const u32 rate = decoder->audio_sample_rate();
    const u32 ch = std::max(1u, decoder->audio_channels());

    // Fast exact 1:1 passthrough when decoded rate matches output device rate (e.g. 48 kHz Opus).
    if (rate == output_rate) {
        pump_passthrough(ch);
        return;
    }

    // Linear-interpolation resampling (eliminates ZOH aliasing and never drops packet remainders).
    pump_resampled(ch, static_cast<f64>(rate) / static_cast<f64>(output_rate));
}

bool Media::Movie::open(cstr path, AudioEngine& engine) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const auto sz = in.tellg();
    if (sz <= 0) return false;
    std::vector<byte> raw(static_cast<usize>(sz));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()))) return false;

    auto opened = core::open_webm_av1_movie(std::move(raw));
    if (!opened) return false;
    decoder = std::move(*opened);
    output_rate = engine.sample_rate();
    audio_scratch_pos = 0;
    audio_scratch_frames = 0;
    resample_seed_state = 0u;
    resample_pos = 0.0;
    pump_audio();
    return engine.attach_synth_node({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "movie", this, mix});
}

bool Media::Movie::step(f64 dt) {
    if (!decoder || decoder->has_ended()) return false;
    pump_audio();
    const f64 fps = decoder->framerate() > 0.0 ? decoder->framerate() : 30.0;
    frame_accum += dt * fps;
    while (frame_accum >= 1.0 || frames == 0u) {
        if (frames > 0u) frame_accum -= 1.0;
        if (!decoder->decode_next_frame_rgba(image.rgba)) return false;
        image.width = decoder->width();
        image.height = decoder->height();
        ++frames;
        if (frame_accum < 1.0) break;
    }
    return !decoder->has_ended();
}

} // namespace engine::client
