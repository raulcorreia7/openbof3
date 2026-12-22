#pragma once

#include <engine/base/dynlib.hpp>
#include <engine/client/audio.hpp>
#include <engine/sim/host_bridge.hpp>

namespace client {

using namespace core;

class Media {
public:
    Media();
    ~Media();
    Media(const Media&) = delete;
    Media& operator=(const Media&) = delete;

    [[nodiscard]] bool open(const core::DynLib& adapter, cstr source, cstr movie_path = nullptr,
                            std::vector<Str>* catalog = nullptr, bool mute_audio = false, u32 stream_rate = 0);
    // A host-owned opening precedes the first game tick. Catalog previews run in the game.
    [[nodiscard]] bool present_opening(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height);
    enum class Playback { Live, Offscreen };
    void submit(Span<const i16> stereo, sim::RenderFrameOutput& frame, Playback mode);
    void update(sim::RenderFrameOutput& frame, f64 dt, u32 width = 1280, u32 height = 720);
    [[nodiscard]] u64 rendered_frames() const { return audio_ ? audio_->rendered_frames() : 0u; }
    [[nodiscard]] u64 audible_frames() const { return audio_ ? audio_->audible_frames() : 0u; }
    [[nodiscard]] u64 xrun_count() const { return audio_ ? audio_->xrun_count() : 0u; }
    [[nodiscard]] u64 movie_frames() const { return movie_frames_; }
    [[nodiscard]] u32 active_selection() const;
    [[nodiscard]] bool playing_movie() const;
    [[nodiscard]] bool should_skip(const sim::InputSnapshot& input) const;
    void skip_movie();

private:
    bool present_video(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height);
    bool opening_ = false;
    struct Playlist;
    std::unique_ptr<Playlist> playlist_;
    struct Movie;
    std::unique_ptr<Movie> movie_;
    u64 movie_frames_ = 0;
    u32 opening_skip_mask_ = 0;
    std::vector<audio::AudioClip> clips_;
    // Close the callback stream before freeing the immutable clips and movie queue.
    std::unique_ptr<audio::AudioEngine> audio_;
};

} // namespace client
