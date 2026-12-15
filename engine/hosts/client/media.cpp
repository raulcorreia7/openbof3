#include "media.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <future>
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

struct Media::Playlist {
    using Open = void* (*)(cstr, std::vector<Str>*, Str*, u32*);
    using Close = void (*)(void*);
    using Select = bool (*)(void*, u32, AudioClip*, std::vector<sim::RenderImage>*, f32*, bool*, Str*);

    struct Track {
        AudioClip clip;
        const AudioClip* startup = nullptr;
        std::vector<sim::RenderImage> images;
        Str error;
        u32 id = 0;
        f32 fps = 0;
        bool loop = false;
    };

    std::unique_ptr<void, Close> library{nullptr, nullptr};
    Select select = nullptr;
    const AudioClip* startup = nullptr;
    std::atomic<u32> active{0};
    u32 movie_id = 0;
    f64 video_position = 0;
    bool video = false;

    bool open(const core::DynLib& adapter, cstr source, std::vector<Str>& names) {
        const auto create = reinterpret_cast<Open>(adapter.symbol("engine_open_media"));
        const auto close = reinterpret_cast<Close>(adapter.symbol("engine_close_media"));
        select = reinterpret_cast<Select>(adapter.symbol("engine_select_media"));
        if (!create || !close || !select) return true;
        Str error;
        library = std::unique_ptr<void, Close>{create(source, &names, &error, &movie_id), close};
        if (!library) {
            std::cerr << "Media catalog failed: " << error << '\n';
            return false;
        }
        return true;
    }

    static Track decode(Select load, void* catalog, u32 id) {
        Track track;
        track.id = id;
        if (!load(catalog, id, &track.clip, &track.images, &track.fps, &track.loop, &track.error) &&
            track.error.empty())
            track.error = "media selection failed";
        return track;
    }

    // The main thread writes only to the inactive slot. The callback acknowledges
    // the switch before that slot can be reused. It never frees a clip or waits.
    struct Stream {
        std::future<Track> decoding;
        std::array<Track, 2> tracks;
        std::atomic<u32> published{0};
        std::atomic<u32> acquired{0};
        Opt<u32> requested;
        bool pending = false;
        usize cursor = 0;

        void request(Opt<u32> id) {
            requested = id;
            pending = true;
        }

        const Track& current() const { return tracks[published.load(std::memory_order_relaxed)]; }

        void publish(Track track) {
            const u32 next = published.load(std::memory_order_relaxed) ^ 1u;
            tracks[next] = std::move(track);
            published.store(next, std::memory_order_release);
        }

        bool update(const Playlist& playlist) {
            if (published.load(std::memory_order_relaxed) != acquired.load(std::memory_order_acquire)) return false;
            if (pending && !requested.value_or(0)) {
                Track track;
                if (!requested) {
                    track.startup = playlist.startup;
                    track.loop = true;
                }
                publish(std::move(track));
                pending = false;
                return true;
            }
            if (decoding.valid()) {
                if (decoding.wait_for(std::chrono::seconds{0}) != std::future_status::ready) return false;
                auto next = decoding.get();
                if (!next.error.empty()) {
                    std::cerr << "Media decode failed: " << next.error << '\n';
                } else if (!pending && requested == next.id) {
                    publish(std::move(next));
                    return true;
                }
            }
            if (pending && playlist.library) {
                pending = false;
                decoding = std::async(std::launch::async, &Playlist::decode, playlist.select, playlist.library.get(),
                                      *requested);
            }
            return false;
        }

        const Track& acquire() {
            const auto slot = published.load(std::memory_order_acquire);
            if (slot != acquired.load(std::memory_order_relaxed)) {
                cursor = 0;
                acquired.store(slot, std::memory_order_release);
            }
            return tracks[slot];
        }

        usize render(const Track& track, float* output, usize count) {
            const auto& samples = (track.startup ? *track.startup : track.clip).pcm_interleaved;
            if (samples.empty()) return 0;
            const f32 gain = track.loop ? 0.275f : 0.55f;
            for (usize i = 0; i < count; ++i) {
                if (cursor == samples.size()) {
                    if (!track.loop) return i;
                    cursor = 0;
                }
                output[i] = gain * samples[cursor++];
            }
            return count;
        }
    };

    // Pause the game score during previews so cancelling resumes at the same sample.
    Stream score, preview;

    void update(const sim::RenderFrameOutput& frame) {
        if (frame.background_music != score.requested) score.request(frame.background_music);
        score.update(*this);
        if (frame.stop_media) preview.request(0);
        if (frame.media_selection) preview.request(frame.media_selection);
        if (preview.update(*this)) {
            video_position = 0;
            video = !preview.current().images.empty();
        }
    }

    static void mix(void* user, float* output, u32 count, u32 channels, u32) {
        if (channels != 2) return;
        auto& self = *static_cast<Playlist*>(user);
        const auto& background = self.score.acquire();
        const auto& selection = self.preview.acquire();
        const auto samples = usize{count} * channels;
        // A one-shot can end partway through the device buffer. Resume the
        // paused score at its next sample without a block of silence.
        const auto played = self.preview.render(selection, output, samples);
        if (played < samples) self.score.render(background, output + played, samples - played);
        self.active.store(played ? selection.id : background.id, std::memory_order_relaxed);
    }

    bool attach(AudioEngine& audio) {
        return audio.attach_synth_node({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "playlist", this, mix});
    }
};

Media::Media() : playlist_(std::make_unique<Playlist>()) {}
Media::~Media() = default;

bool Media::open(const core::DynLib& adapter, cstr source, cstr movie_path, std::vector<Str>* catalog,
                 bool mute_audio) {
    if (audio_.is_sdl_stream_open()) return false;
    using LoadAudio = bool (*)(cstr, std::vector<AudioClip>*, Str*);
    if (source && *source && adapter.is_loaded()) {
        const auto load = reinterpret_cast<LoadAudio>(adapter.symbol("engine_load_audio"));
        Str error;
        if (load && !load(source, &clips_, &error)) {
            std::cerr << "Audio asset decoding failed: " << error << '\n';
            return false;
        }
        std::vector<Str> names;
        if (!playlist_->open(adapter, source, catalog ? *catalog : names)) return false;
    }
    if (!clips_.empty()) {
        playlist_->startup = &clips_.front();
        playlist_->score.request(std::nullopt);
        playlist_->score.update(*playlist_);
    }
    const core::StrView movie = movie_path ? movie_path : "";
    if (movie == "disc" || (movie.empty() && playlist_->movie_id)) {
        if (!playlist_->movie_id) {
            std::cerr << "The content adapter has no supported movie decoder or movie asset.\n";
            return false;
        }
        auto intro = Playlist::decode(playlist_->select, playlist_->library.get(), playlist_->movie_id);
        if (intro.images.empty()) {
            std::cerr << "Intro movie failed: " << intro.error << '\n';
            return false;
        }
        using Policy = void (*)(u32*, u32*);
        const auto policy = reinterpret_cast<Policy>(adapter.symbol("engine_opening_policy"));
        if (policy) {
            u32 limit = 0;
            policy(&limit, &opening_skip_mask_);
            if (limit && limit < intro.images.size()) intro.images.resize(limit);
        }
        playlist_->preview.publish(std::move(intro));
        playlist_->video = true;
    } else if (!movie.empty() && movie != "none") {
        movie_ = std::make_unique<Movie>();
        if (!movie_->open(movie_path, audio_)) return false;
    }
    if (!movie_ && !playlist_->attach(audio_)) return false;
    return mute_audio ? true : audio_.open_sdl_stream();
}

u32 Media::active_selection() const {
    return playlist_->active.load(std::memory_order_relaxed);
}

bool Media::playing_movie() const {
    return playlist_->video || (movie_ && movie_->decoder);
}

bool Media::should_skip(const sim::InputSnapshot& input) const {
    if (!playing_movie()) return false;
    if (opening_skip_mask_) return ((input.held_mask | input.pressed_mask) & opening_skip_mask_) != 0;
    return (input.pressed_mask & (sim::HostInputConfirm | sim::HostInputCancel)) != 0;
}

void Media::skip_movie() {
    opening_skip_mask_ = 0;
    if (playlist_->video) {
        playlist_->video = false;
        playlist_->preview.request(0);
    } else if (movie_ && movie_->decoder) {
        movie_->decoder.reset();
        (void)playlist_->attach(audio_);
    }
}

namespace {
void present(sim::RenderFrameOutput& frame, const sim::RenderImage& image, u32 width, u32 height) {
    frame.quads.clear();
    frame.triangles.clear();
    frame.labels.clear();
    frame.images.clear();
    frame.clear_color = {0, 0, 0, 1};
    if (!image.width || !image.height || !width || !height) return;
    auto& out = frame.images.emplace_back(image);
    const auto scale = std::min(static_cast<f32>(width) / static_cast<f32>(out.width),
                                static_cast<f32>(height) / static_cast<f32>(out.height));
    out.w = scale * static_cast<f32>(out.width) / static_cast<f32>(width);
    out.h = scale * static_cast<f32>(out.height) / static_cast<f32>(height);
    out.x = (1.0f - out.w) * 0.5f;
    out.y = (1.0f - out.h) * 0.5f;
}
} // namespace

void Media::update(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    const auto elapsed = std::clamp(dt, 0.0, 0.25);
    if (movie_ && movie_->decoder) {
        auto* decoder = movie_->decoder.get();
        plm_decode(decoder, elapsed);
        movie_frames_ = movie_->frames;
        if (!plm_has_ended(decoder)) {
            present(frame, movie_->image, width, height);
            return;
        }
        skip_movie();
    }
    playlist_->update(frame);
    if (playlist_->video) {
        const auto& track = playlist_->preview.current();
        const auto index = static_cast<usize>(playlist_->video_position);
        playlist_->video_position += elapsed * track.fps;
        if (index < track.images.size()) {
            movie_frames_ = index + 1;
            present(frame, track.images[index], width, height);
            return;
        }
        skip_movie();
    }
    for (const auto& trigger : frame.audio_triggers) {
        const usize index = static_cast<usize>(trigger.sound_id) + 1;
        if (index < clips_.size()) (void)audio_.play_clip(&clips_[index], Vec3{0}, trigger.gain);
    }
}

} // namespace engine::client
