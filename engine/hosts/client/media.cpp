#include "media.hpp"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <pl_mpeg.h>

namespace engine::client {

struct Media::Movie {
    SpscRingBuffer<Vec2, 32768> samples;
    std::unique_ptr<plm_t, decltype(&plm_destroy)> decoder{nullptr, &plm_destroy};
    sim::RenderImage image{};
    u64 frames = 0;
    u32 phase = 0;
    u32 output_rate = 0;

    static void video(plm_t*, plm_frame_t* frame, void* user) {
        auto& self = *static_cast<Movie*>(user);
        auto& img = self.image;
        img.width = frame->width;
        img.height = frame->height;
        // pl_mpeg only writes RGB, the destination owns the alpha channel.
        img.rgba.resize(static_cast<usize>(img.width) * img.height * 4, byte{255});
        plm_frame_to_rgba(frame, reinterpret_cast<u8*>(img.rgba.data()), static_cast<i32>(img.width * 4));
        ++self.frames;
    }

    static void audio(plm_t* decoder, plm_samples_t* decoded, void* user) {
        auto& self = *static_cast<Movie*>(user);
        const auto rate = static_cast<u32>(plm_get_samplerate(decoder));
        if (rate == 0) return;
        for (usize i = 0; i < decoded->count; ++i) {
            self.phase += self.output_rate;
            while (self.phase >= rate) {
                self.phase -= rate;
                if (!self.samples.push({decoded->interleaved[i * 2], decoded->interleaved[i * 2 + 1]})) return;
            }
        }
    }

    static void mix(void* user, float* output, u32 count, u32 channels, u32) {
        if (channels != 2) return;
        auto& self = *static_cast<Movie*>(user);
        Vec2 sample{};
        for (usize i = 0; i < count && self.samples.pop(sample); ++i) {
            output[i * 2] = sample.x;
            output[i * 2 + 1] = sample.y;
        }
    }

    bool open(cstr path, AudioEngine& engine) {
        decoder.reset(plm_create_with_filename(path));
        if (!decoder || !plm_has_headers(decoder.get()) || plm_get_width(decoder.get()) <= 0 ||
            plm_get_height(decoder.get()) <= 0 || plm_get_framerate(decoder.get()) <= 0)
            return false;
        output_rate = engine.sample_rate();
        plm_set_video_decode_callback(decoder.get(), video, this);
        plm_set_audio_decode_callback(decoder.get(), audio, this);
        plm_set_audio_lead_time(decoder.get(), 0.05);
        return engine.attach_synth_node({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "movie", this, mix});
    }
};

Media::Media() = default;
Media::~Media() = default;

bool Media::open(const core::DynLib& adapter, cstr source, cstr movie_path) {
    if (audio_.is_sdl_stream_open()) return false;
    using LoadAudio = bool (*)(cstr, std::vector<AudioClip>*, Str*);
    if (source && *source && adapter.is_loaded()) {
        const auto load = reinterpret_cast<LoadAudio>(adapter.symbol("engine_load_audio"));
        Str error;
        if (load && !load(source, &clips_, &error)) {
            std::cerr << "Audio asset decoding failed: " << error << '\n';
            return false;
        }
    }
    if (movie_path && *movie_path) {
        movie_ = std::make_unique<Movie>();
        if (!movie_->open(movie_path, audio_)) return false;
    } else if (!clips_.empty() && !audio_.play_clip(&clips_.front(), Vec3{0}, 0.55f, true)) {
        return false;
    }
    return audio_.open_sdl_stream();
}

bool Media::playing_movie() const {
    return movie_ && movie_->decoder;
}

void Media::skip_movie() {
    if (!playing_movie()) return;
    movie_->decoder.reset();
    (void)audio_.detach_synth_node();
    if (!clips_.empty()) (void)audio_.play_clip(&clips_.front(), Vec3{0}, 0.55f, true);
}

void Media::update(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    if (playing_movie()) {
        auto* decoder = movie_->decoder.get();
        plm_decode(decoder, std::clamp(dt, 0.0, 0.25));
        movie_frames_ = movie_->frames;
        if (plm_has_ended(decoder)) {
            skip_movie();
        } else {
            frame.quads.clear();
            frame.triangles.clear();
            frame.labels.clear();
            frame.images.clear();
            frame.clear_color = {0, 0, 0, 1};
            if (movie_frames_ == 0 || !width || !height) return;
            auto& image = frame.images.emplace_back(movie_->image);
            const auto scale = std::min(static_cast<f32>(width) / static_cast<f32>(image.width),
                                        static_cast<f32>(height) / static_cast<f32>(image.height));
            image.w = scale * static_cast<f32>(image.width) / static_cast<f32>(width);
            image.h = scale * static_cast<f32>(image.height) / static_cast<f32>(height);
            image.x = (1.0f - image.w) * 0.5f;
            image.y = (1.0f - image.h) * 0.5f;
            return;
        }
    }

    for (const auto& trigger : frame.audio_triggers) {
        const usize index = static_cast<usize>(trigger.sound_id) + 1;
        if (index < clips_.size()) (void)audio_.play_clip(&clips_[index], Vec3{0}, trigger.gain);
    }
}

} // namespace engine::client
