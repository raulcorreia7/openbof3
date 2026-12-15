#include "media.hpp"

#include <engine/core/format_adapters.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <future>
#include <iostream>

namespace engine::client {

struct Media::Movie {
    SpscRingBuffer<Vec2, 32768> samples;
    std::unique_ptr<core::IMovieSource> decoder;
    sim::RenderImage image{};
    u64 frames = 0;
    f64 frame_accum = 0.0;
    u32 phase = 0;
    u32 output_rate = 48000;
    std::vector<f32> audio_scratch;

    static void mix(void* user, float* output, u32 count, u32 channels, u32) {
        if (channels != 2) return;
        auto& self = *static_cast<Movie*>(user);
        Vec2 sample{};
        for (usize i = 0; i < count && self.samples.pop(sample); ++i) {
            output[i * 2] = sample.x;
            output[i * 2 + 1] = sample.y;
        }
    }

    void pump_audio() {
        if (!decoder || decoder->audio_sample_rate() == 0u) return;
        const u32 rate = decoder->audio_sample_rate();
        const u32 ch = std::max(1u, decoder->audio_channels());
        while (decoder->decode_next_audio_pcm(audio_scratch)) {
            const usize frames_decoded = audio_scratch.size() / ch;
            for (usize i = 0; i < frames_decoded; ++i) {
                const f32 l = audio_scratch[i * ch];
                const f32 r = ch > 1u ? audio_scratch[i * ch + 1u] : l;
                phase += output_rate;
                while (phase >= rate) {
                    phase -= rate;
                    if (!samples.push({l, r})) return;
                }
            }
        }
    }

    bool open(cstr path, AudioEngine& engine) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) return false;
        const auto sz = in.tellg();
        if (sz <= 0) return false;
        std::vector<byte> raw(static_cast<usize>(sz));
        in.seekg(0, std::ios::beg);
        if (!in.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()))) return false;

        auto opened = core::open_webm_av1_movie(ByteSpan{raw});
        if (!opened) return false;
        decoder = std::move(*opened);
        output_rate = engine.sample_rate();
        pump_audio();
        return engine.attach_synth_node({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "movie", this, mix});
    }

    bool step(f64 dt) {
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
        const bool active = movie_->step(elapsed);
        movie_frames_ = movie_->frames;
        if (active) {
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
