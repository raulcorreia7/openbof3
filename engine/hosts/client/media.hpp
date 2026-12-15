#pragma once

#include <engine/client/audio.hpp>
#include <engine/core/dynlib.hpp>
#include <engine/sim/host_bridge.hpp>

namespace engine::client {

class Media {
public:
    Media();
    ~Media();
    Media(const Media&) = delete;
    Media& operator=(const Media&) = delete;

    [[nodiscard]] bool open(const core::DynLib& adapter, cstr source, cstr movie_path = nullptr);
    void update(sim::RenderFrameOutput& frame, f64 dt, u32 width = 1280, u32 height = 720);
    [[nodiscard]] u64 rendered_frames() const { return audio_.rendered_frames(); }
    [[nodiscard]] u64 audible_frames() const { return audio_.audible_frames(); }
    [[nodiscard]] u64 xrun_count() const { return audio_.xrun_count(); }
    [[nodiscard]] u64 movie_frames() const { return movie_frames_; }
    [[nodiscard]] bool playing_movie() const;
    void skip_movie();

private:
    struct Movie;
    std::unique_ptr<Movie> movie_;
    u64 movie_frames_ = 0;
    std::vector<AudioClip> clips_;
    // Close the callback stream before freeing the immutable clips and movie queue.
    AudioEngine audio_;
};

} // namespace engine::client
