#pragma once

#include <engine/core/audio_ramp.hpp>
#include <engine/core/format_adapters.hpp>

#include "../media.hpp"

#include <array>
#include <atomic>
#include <future>
#include <memory>
#include <utility>
#include <vector>

namespace client {

using core::AudioClip;

struct Media::Movie {
    static constexpr usize kMaxOpusPacketFrames = 5760u;

    SPSCRingBuffer<Vec2, 32768> samples;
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

    static void Mix(void* user, float* output, u32 count, u32 channels, u32);
    [[nodiscard]] bool PullInputFrame(u32 ch, Vec2& out);
    void PumpPassthrough(u32 ch);
    void PumpResampled(u32 ch, f64 step);
    void PumpAudio();
    bool Open(cstr path, SoundWorld& engine);
    bool Step(f64 dt);
};

struct Media::Playlist {
    using Open = void* (*)(cstr, usize*, u32*, char*, usize);
    using NameAt = cstr (*)(void*, usize);
    using Close = void (*)(void*);
    using Select = void* (*)(void*, u32, char*, usize);
    using TrackInfo = bool (*)(void*, u32*, u32*, const f32**, usize*, usize*, f32*, bool*);
    using TrackFrame = bool (*)(void*, usize, u32*, u32*, const u8**, usize*, u32*);
    using ReleaseTrack = void (*)(void*);

    struct MediaApi {
        Select select = nullptr;
        TrackInfo info = nullptr;
        TrackFrame frame = nullptr;
        ReleaseTrack release = nullptr;
    };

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

        void Request(Opt<u32> id);
        Track& Current();
        void Publish(Track track);
        bool Update(const Playlist& playlist, bool allow_async_decode = true);
        const Track& Acquire();
        usize Render(const Track& track, float* output, usize count, f32 music_scale);
    };

    std::unique_ptr<void, Close> library{nullptr, nullptr};
    MediaApi media_api{};
    const AudioClip* startup = nullptr;
    std::atomic<u32> active{0};
    u32 movie_id = 0;
    f64 video_position = 0;
    bool video = false;

    bool OpenCatalog(const platform::os::DynLib& adapter, cstr source, std::vector<Str>& names);
    bool LoadAudioAssets(const platform::os::DynLib& adapter, cstr source, std::vector<AudioClip>& clips,
                         std::vector<Str>* catalog, bool load_clips = true);
    bool OpenDiscIntro(const platform::os::DynLib& adapter, u32& opening_skip_mask);
    bool OpenConfiguredMovie(const platform::os::DynLib& adapter, cstr movie_path,
                             core::memory::HeapBox<Movie>& movie_out, SoundWorld& audio, u32& opening_skip_mask);
    static Track Decode(MediaApi api, void* catalog, u32 id);
    void Update(const sim::RenderFrameOutput& frame);
    void MixContinuousPcmRt(float* output, u32 count, u32 channels) noexcept;
    void MixTracksRt(float* output, u32 count, u32 channels) noexcept;
    static void Mix(void* user, float* output, u32 count, u32 channels, u32);
    bool Attach(SoundWorld& audio);

    // Pause the game score during previews so cancelling resumes at the same sample.
    Stream score, preview;
    // The device callback sees only owned samples. It never calls into a game module.
    SPSCRingBuffer<Vec2, 16384> pcm;
    u64 submitted = 0;
    u64 dropped = 0;
    std::atomic<u64> underruns{0};
    bool primed = false;
    bool continuous = false;
    bool skip_audio_decode = false;
    std::atomic<f32> music_gain{1.0f};
    core::audio::CosineRampEnvelope pcm_ramp{};
    core::audio::CosineRampEnvelope track_ramp{};
    u32 ramp_sample_rate = 0u;
    u32 last_active_id = 0u;
};

struct Media::VideoStreams {
    struct Entry {
        std::unique_ptr<core::IMovieSource> decoder;
        std::vector<core::byte> rgba;
        f64 pts_seconds = 0.0;
    };

    const io::AsyncVFS* vfs = nullptr;
    u64 next_handle = 1u;
    ankerl::unordered_dense::map<u64, Entry> active;

    static u64 CbOpen(void* ctx, contract::StrView path) noexcept;
    static bool CbReadFrame(void* ctx, u64 handle, contract::VideoFrame* out_frame) noexcept;
    static void CbClose(void* ctx, u64 handle) noexcept;
};

struct Media::Impl {
    Playlist playlist{};
    VideoStreams video_streams{};
};

void LoadVfsAudioClips(const io::AsyncVFS& vfs, u32 sample_rate, std::vector<AudioClip>& clips);

} // namespace client
