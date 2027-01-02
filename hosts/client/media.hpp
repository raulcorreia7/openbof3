#pragma once

#include <engine/client/audio/audio.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/platform/dynlib.hpp>
#include <engine/sim/host_bridge.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace client {

using core::cstr;
using core::f64;
using core::i16;
using core::Span;
using core::Str;
using core::u32;
using core::u64;
using core::Vec3;
using platform::os::DynLib;

enum class MoviePlaybackState : core::u8 {
    Idle = 0,
    Opening,
    InGameStream,
    Stopping,
};

class Media {
public:
    Media();
    ~Media();
    Media(const Media&) = delete;
    Media& operator=(const Media&) = delete;

    [[nodiscard]] bool Open(const platform::os::DynLib& adapter, cstr source, cstr movie_path = nullptr,
                            std::vector<Str>* catalog = nullptr, bool mute_audio = false, u32 stream_rate = 0,
                            const io::AsyncVFS* vfs = nullptr, bool capture_pcm = false,
                            bool expect_continuous_pcm = false);
    // A host-owned opening precedes the first game tick. Catalog previews run in the game.
    [[nodiscard]] bool PresentOpening(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height);
    enum class Playback { Live, Offscreen };
    void Submit(Span<const i16> stereo, sim::RenderFrameOutput& frame, Playback mode, u32 source_sample_rate = 0u);
    void ApplyFrameAudio(sim::RenderFrameOutput& frame);
    void SetAudioMastering(bool studio_mastering, bool audio_ducking) noexcept;
    [[nodiscard]] bool IsAudioActive() const noexcept;
    void BindVideoProvider(sim::HostBridge& bridge, const io::AsyncVFS* vfs) noexcept;
    void Update(sim::RenderFrameOutput& frame, f64 dt, u32 width = 1280, u32 height = 720, f32 volume = 1.0f);
    [[nodiscard]] AudioMeterSnapshot MeterSnapshot() const noexcept {
        return m_audio ? m_audio->MeterSnapshot() : AudioMeterSnapshot{};
    }
    [[nodiscard]] u64 RenderedFrames() const { return m_audio ? m_audio->RenderedFrames() : 0u; }
    [[nodiscard]] u64 AudibleFrames() const { return m_audio ? m_audio->AudibleFrames() : 0u; }
    [[nodiscard]] u64 XrunCount() const { return m_audio ? m_audio->XrunCount() : 0u; }
    [[nodiscard]] u64 MovieFrames() const { return m_movie_frames; }
    [[nodiscard]] core::usize LastTriggerCount() const noexcept { return m_last_trigger_count; }
    [[nodiscard]] core::usize LoadedClipCount() const noexcept { return m_clips.size(); }
    [[nodiscard]] u32 RequestedScore() const noexcept;
    [[nodiscard]] u32 ActiveSelection() const;
    [[nodiscard]] bool PlayingMovie() const;
    [[nodiscard]] MoviePlaybackState MovieState() const noexcept { return m_movie_state; }
    [[nodiscard]] bool ShouldSkip(const sim::InputSnapshot& input) const;
    void SkipMovie();
    void Shutdown() noexcept;

private:
    void SyncFrameAudioAssets(sim::RenderFrameOutput& frame);
    void PlayVoiceCommand(const sim::AudioCommand& cmd, const Vec3& listener_pos);
    void ApplyVoiceParams(const sim::AudioCommand& cmd);
    void ApplyAudioCommand(const sim::AudioCommand& cmd, sim::RenderFrameOutput& frame);
    bool PresentVideo(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height);
    MoviePlaybackState m_movie_state = MoviePlaybackState::Idle;
    struct Playlist;
    struct Movie;
    struct VideoStreams;
    struct Impl;
    core::memory::HeapBox<Impl> m_impl;
    core::memory::HeapBox<Movie> m_movie;
    u64 m_movie_frames = 0;
    core::usize m_last_trigger_count = 0u;
    u32 m_opening_skip_mask = 0;
    std::vector<core::AudioClip> m_clips;
    ankerl::unordered_dense::map<u64, core::AudioClip> m_bank_clips;
    ankerl::unordered_dense::map<u64, VoiceHandle> m_voice_handles;
    Str m_attached_synth_name;
    // Close the callback stream before freeing the immutable clips and movie queue.
    core::memory::HeapBox<client::SoundWorld> m_audio;
};

} // namespace client
