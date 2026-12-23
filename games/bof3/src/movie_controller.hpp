#pragma once

#include <bof3/types.hpp>
#include <engine/base/strings.hpp>

namespace bof3 {

using core::Str;
using core::StrView;

inline constexpr f64 kDefaultMovieFrameRateHz = 15.0;

enum class MovieState : u8 {
    Idle = 0,
    Playing,
    Skipped,
    Completed,
    Unavailable,
};

enum class MovieAdvanceResult : u8 {
    Idle = 0,
    Playing,
    Finished,
};

struct MovieRequest {
    Str movie_id;
    u32 total_frames = 0u;
    f64 frame_rate_hz = kDefaultMovieFrameRateHz;
    bool allow_skip = true;
    bool stream_mounted = false;

    [[nodiscard]] static MovieRequest Unmounted(StrView id) {
        return MovieRequest{
            .movie_id = Str(id),
            .total_frames = 0u,
            .frame_rate_hz = kDefaultMovieFrameRateHz,
            .allow_skip = true,
            .stream_mounted = false,
        };
    }
};

struct MovieSnapshot {
    MovieState state = MovieState::Idle;
    Str movie_id;
    u32 current_frame = 0u;
    u32 total_frames = 0u;
    f64 elapsed_seconds = 0.0;
    bool is_finished = false;
};

// State machine for intro and cutscene STR/FMV playback.
// Transitions Unavailable -> Completed cleanly when no disc stream is mounted.
class MovieController {
public:
    void Reset() noexcept;
    [[nodiscard]] MovieState Begin(const MovieRequest& request);
    [[nodiscard]] MovieAdvanceResult Tick(f64 dt, bool skip_pressed) noexcept;
    void Skip() noexcept;
    void AcknowledgeUnavailable() noexcept;
    void Stop() noexcept;

    [[nodiscard]] MovieState State() const noexcept { return m_state; }
    [[nodiscard]] bool IsPlaying() const noexcept { return m_state == MovieState::Playing; }
    [[nodiscard]] bool IsFinished() const noexcept;
    [[nodiscard]] u32 CurrentFrame() const noexcept { return m_current_frame; }
    [[nodiscard]] u32 TotalFrames() const noexcept { return m_total_frames; }
    [[nodiscard]] f32 Progress() const noexcept;
    [[nodiscard]] MovieSnapshot Snapshot() const noexcept;

private:
    MovieState m_state = MovieState::Idle;
    Str m_movie_id;
    u32 m_current_frame = 0u;
    u32 m_total_frames = 0u;
    f64 m_frame_rate_hz = kDefaultMovieFrameRateHz;
    f64 m_elapsed_seconds = 0.0;
    bool m_allow_skip = true;
};

} // namespace bof3
