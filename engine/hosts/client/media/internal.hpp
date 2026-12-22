#pragma once

#include <engine/base/format_adapters.hpp>

#include "../media.hpp"

#include <array>
#include <atomic>
#include <future>
#include <memory>
#include <utility>
#include <vector>

namespace client {

using audio::AudioClip;
using audio::AudioEngine;

struct Media::Movie {
    static constexpr usize kMaxOpusPacketFrames = 5760u;

    SPSCRingBuffer<Vec2, 32768> samples;
    std::unique_ptr<media::IMovieSource> decoder;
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

    static void mix(void* user, float* output, u32 count, u32 channels, u32);
    [[nodiscard]] bool pull_input_frame(u32 ch, Vec2& out);
    void pump_passthrough(u32 ch);
    void pump_resampled(u32 ch, f64 step);
    void pump_audio();
    bool open(cstr path, AudioEngine& engine);
    bool step(f64 dt);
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

        void request(Opt<u32> id);
        Track& current();
        void publish(Track track);
        bool update(const Playlist& playlist);
        const Track& acquire();
        usize render(const Track& track, float* output, usize count, f32 music_scale);
    };

    std::unique_ptr<void, Close> library{nullptr, nullptr};
    Select select = nullptr;
    const AudioClip* startup = nullptr;
    std::atomic<u32> active{0};
    u32 movie_id = 0;
    f64 video_position = 0;
    bool video = false;

    bool open(const core::DynLib& adapter, cstr source, std::vector<Str>& names);
    bool load_audio_assets(const core::DynLib& adapter, cstr source, std::vector<AudioClip>& clips,
                           std::vector<Str>* catalog);
    bool open_disc_intro(const core::DynLib& adapter, u32& opening_skip_mask);
    bool open_configured_movie(const core::DynLib& adapter, cstr movie_path, std::unique_ptr<Movie>& movie_out,
                               AudioEngine& audio, u32& opening_skip_mask);
    static Track decode(Select load, void* catalog, u32 id);
    void update(const sim::RenderFrameOutput& frame);
    static void mix(void* user, float* output, u32 count, u32 channels, u32);
    bool attach(AudioEngine& audio);

    // Pause the game score during previews so cancelling resumes at the same sample.
    Stream score, preview;
    // The device callback sees only owned samples. It never calls into a game module.
    SPSCRingBuffer<Vec2, 16384> pcm;
    u64 submitted = 0;
    u64 dropped = 0;
    std::atomic<u64> underruns{0};
    bool primed = false;
    bool continuous = false;
    std::atomic<f32> music_gain{1.0f};
};

} // namespace client
