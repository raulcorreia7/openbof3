#include "media.hpp"

#include <engine/core/format_adapters.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace engine::client {

struct Media::Movie {
    static constexpr usize kMaxOpusPacketFrames = 5760u;

    SpscRingBuffer<Vec2, 32768> samples;
    std::unique_ptr<core::IMovieSource> decoder;
    sim::RenderImage image{};
    u64 frames = 0;
    f64 frame_accum = 0.0;
    u32 output_rate = 48000;
    std::vector<f32> audio_scratch;
    usize audio_scratch_pos = 0;
    usize audio_scratch_frames = 0;
    Vec2 prev_sample{0.0f, 0.0f};
    Vec2 curr_sample{0.0f, 0.0f};
    u8 resample_seed_state = 0; // 0 = empty, 1 = prev loaded, 2 = prev+curr loaded
    f64 resample_pos = 0.0;

    static void mix(void* user, float* output, u32 count, u32 channels, u32) {
        if (channels != 2) return;
        auto& self = *static_cast<Movie*>(user);
        Vec2 sample{};
        for (usize i = 0; i < count && self.samples.pop(sample); ++i) {
            output[i * 2] = sample.x;
            output[i * 2 + 1] = sample.y;
        }
    }

    [[nodiscard]] bool pull_input_frame(u32 ch, Vec2& out) {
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

    void pump_audio() {
        if (!decoder || decoder->audio_sample_rate() == 0u || output_rate == 0u) return;
        const u32 rate = decoder->audio_sample_rate();
        const u32 ch = std::max(1u, decoder->audio_channels());

        // Fast exact 1:1 passthrough when decoded rate matches output device rate (e.g. 48 kHz Opus).
        if (rate == output_rate) {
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

        // Linear-interpolation resampling (eliminates ZOH aliasing and never drops packet remainders).
        const f64 step = static_cast<f64>(rate) / static_cast<f64>(output_rate);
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

    bool open(cstr path, AudioEngine& engine) {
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

        Track& current() { return tracks[published.load(std::memory_order_relaxed)]; }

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

        usize render(const Track& track, float* output, usize count, f32 music_scale) {
            const auto& samples = (track.startup ? *track.startup : track.clip).pcm_interleaved;
            if (samples.empty()) return 0;
            const f32 gain = (track.loop ? 0.275f : 0.55f) * music_scale;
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
    // The device callback sees only owned samples. It never calls into a game module.
    SpscRingBuffer<Vec2, 16384> pcm;
    u64 submitted = 0;
    u64 dropped = 0;
    std::atomic<u64> underruns{0};
    bool primed = false;
    bool continuous = false;
    std::atomic<f32> music_gain{1.0f};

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
        if (self.continuous) {
            // Accumulate a short lead on startup and after a missed callback.
            if (!self.primed && self.pcm.size() < 2048) return;
            self.primed = true;
            Vec2 value{};
            for (usize i = 0; i < count; ++i) {
                if (!self.pcm.pop(value)) {
                    self.underruns.fetch_add(1, std::memory_order_relaxed);
                    self.primed = false;
                    break;
                }
                output[2 * i] = value.x;
                output[2 * i + 1] = value.y;
            }
            return;
        }
        const auto& background = self.score.acquire();
        const auto& selection = self.preview.acquire();
        const auto samples = usize{count} * channels;
        const f32 music_scale = self.music_gain.load(std::memory_order_relaxed);
        // A one-shot can end partway through the device buffer. Resume the
        // paused score at its next sample without a block of silence.
        const auto played = self.preview.render(selection, output, samples, music_scale);
        if (played < samples) self.score.render(background, output + played, samples - played, music_scale);
        self.active.store(played ? selection.id : background.id, std::memory_order_relaxed);
    }

    bool attach(AudioEngine& audio) {
        return audio.attach_synth_node({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "playlist", this, mix});
    }
};

Media::Media() : playlist_(std::make_unique<Playlist>()) {}
Media::~Media() = default;

bool Media::open(const core::DynLib& adapter, cstr source, cstr movie_path, std::vector<Str>* catalog, bool mute_audio,
                 u32 stream_rate) {
    if (audio_ && audio_->is_sdl_stream_open()) return false;
    playlist_->continuous = stream_rate != 0;
    audio_ = std::make_unique<AudioEngine>(stream_rate ? stream_rate : 48000u);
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
        if (!movie_->open(movie_path, *audio_)) return false;
    }
    if (!movie_ && !playlist_->attach(*audio_)) return false;
    opening_ = playing_movie();
    return mute_audio ? true : audio_->open_sdl_stream();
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
    opening_ = false;
    opening_skip_mask_ = 0;
    if (playlist_->video) {
        // Only the main thread uses images. Release them now even if a muted device
        // never acknowledges the audio slot change.
        playlist_->preview.current().images.clear();
        playlist_->video = false;
        playlist_->preview.request(0);
    } else if (movie_ && movie_->decoder) {
        movie_->decoder.reset();
        (void)playlist_->attach(*audio_);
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

void Media::submit(Span<const i16> stereo, sim::RenderFrameOutput& frame, Playback mode) {
    if (!playlist_->continuous || !audio_->is_sdl_stream_open() || (movie_ && movie_->decoder)) return;
    auto& sink = *playlist_;
    sink.submitted += stereo.size() / 2u;
    for (usize i = 0; i + 1 < stereo.size(); i += 2) {
        const Vec2 sample{static_cast<f32>(stereo[i]) / 32768.0f, static_cast<f32>(stereo[i + 1]) / 32768.0f};
        if (sink.pcm.push(sample)) continue;
        if (mode == Playback::Live) {
            sink.dropped += (stereo.size() - i) / 2u;
            break;
        }
        // An unpaced script can generate seconds of audio before the device
        // consumes its first buffer. Only the script producer may wait.
        using namespace std::chrono_literals;
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!sink.pcm.push(sample)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw std::runtime_error("audio device stopped draining offscreen playback");
            }
            std::this_thread::sleep_for(4ms);
        }
    }
    frame.counters.emplace_back("pcm", sink.submitted);
    frame.counters.emplace_back("dropped_pcm", sink.dropped);
    frame.counters.emplace_back("pcm_underruns", sink.underruns.load(std::memory_order_relaxed));
}

bool Media::present_opening(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    return opening_ && present_video(frame, dt, width, height);
}

bool Media::present_video(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    const auto elapsed = std::clamp(dt, 0.0, 0.25);
    if (movie_ && movie_->decoder) {
        const bool active = movie_->step(elapsed);
        movie_frames_ = movie_->frames;
        if (active) {
            present(frame, movie_->image, width, height);
            return true;
        }
        skip_movie();
    }
    if (playlist_->video) {
        const auto& track = playlist_->preview.current();
        const auto index = static_cast<usize>(playlist_->video_position);
        playlist_->video_position += elapsed * track.fps;
        if (index < track.images.size()) {
            movie_frames_ = index + 1;
            present(frame, track.images[index], width, height);
            return true;
        }
        skip_movie();
    }
    return false;
}

void Media::update(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    audio_->set_bus_mix(frame.audio_mix.master, frame.audio_mix.sfx, frame.audio_mix.mono);
    playlist_->music_gain.store(std::clamp(frame.audio_mix.music, 0.0f, 2.0f), std::memory_order_relaxed);
    (void)audio_->set_listener(frame.audio_mix.listener_pos, frame.audio_mix.listener_right);
    playlist_->update(frame);
    if (present_video(frame, dt, width, height)) return;
    for (const auto& trigger : frame.audio_triggers) {
        const usize index = static_cast<usize>(trigger.sound_id) + 1;
        const Vec3 pos = trigger.spatial ? trigger.world_pos : frame.audio_mix.listener_pos;
        if (index < clips_.size()) (void)audio_->play_clip(&clips_[index], pos, trigger.gain);
    }
}

} // namespace engine::client
