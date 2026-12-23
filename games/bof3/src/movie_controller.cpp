#include "movie_controller.hpp"

#include <algorithm>
#include <cmath>

namespace bof3 {
namespace {

constexpr f64 kMinFrameRateHz = 1e-6;

} // namespace

void MovieController::Reset() noexcept {
    m_state = MovieState::Idle;
    m_movie_id.clear();
    m_current_frame = 0u;
    m_total_frames = 0u;
    m_frame_rate_hz = kDefaultMovieFrameRateHz;
    m_elapsed_seconds = 0.0;
    m_allow_skip = true;
}

MovieState MovieController::Begin(const MovieRequest& request) {
    m_movie_id = request.movie_id;
    m_current_frame = 0u;
    m_total_frames = request.total_frames;
    m_frame_rate_hz = request.frame_rate_hz > kMinFrameRateHz ? request.frame_rate_hz : kDefaultMovieFrameRateHz;
    m_elapsed_seconds = 0.0;
    m_allow_skip = request.allow_skip;

    if (!request.stream_mounted || m_movie_id.empty() || m_total_frames == 0u) {
        m_state = MovieState::Unavailable;
        return m_state;
    }

    m_state = MovieState::Playing;
    return m_state;
}

MovieAdvanceResult MovieController::Tick(f64 dt, bool skip_pressed) noexcept {
    switch (m_state) {
    case MovieState::Idle:
        return MovieAdvanceResult::Idle;
    case MovieState::Unavailable:
        m_state = MovieState::Completed;
        return MovieAdvanceResult::Finished;
    case MovieState::Skipped:
    case MovieState::Completed:
        return MovieAdvanceResult::Finished;
    case MovieState::Playing:
        break;
    }

    if (skip_pressed && m_allow_skip) {
        m_state = MovieState::Skipped;
        return MovieAdvanceResult::Finished;
    }

    if (dt > 0.0 && std::isfinite(dt)) {
        m_elapsed_seconds += dt;
    }

    const f64 frame_pos = m_elapsed_seconds * m_frame_rate_hz;
    const u32 next_frame =
        frame_pos >= static_cast<f64>(m_total_frames) ? m_total_frames : static_cast<u32>(std::floor(frame_pos));
    m_current_frame = std::min(next_frame, m_total_frames);

    if (m_current_frame >= m_total_frames) {
        m_state = MovieState::Completed;
        return MovieAdvanceResult::Finished;
    }
    return MovieAdvanceResult::Playing;
}

void MovieController::Skip() noexcept {
    if (m_state == MovieState::Playing && m_allow_skip) {
        m_state = MovieState::Skipped;
    }
}

void MovieController::AcknowledgeUnavailable() noexcept {
    if (m_state == MovieState::Unavailable) {
        m_state = MovieState::Completed;
    }
}

void MovieController::Stop() noexcept {
    Reset();
}

bool MovieController::IsFinished() const noexcept {
    return m_state == MovieState::Skipped || m_state == MovieState::Completed;
}

f32 MovieController::Progress() const noexcept {
    if (m_state == MovieState::Completed || m_state == MovieState::Skipped) return 1.0f;
    if (m_total_frames == 0u) return 0.0f;
    return std::clamp(static_cast<f32>(m_current_frame) / static_cast<f32>(m_total_frames), 0.0f, 1.0f);
}

MovieSnapshot MovieController::Snapshot() const noexcept {
    return MovieSnapshot{
        .state = m_state,
        .movie_id = m_movie_id,
        .current_frame = m_current_frame,
        .total_frames = m_total_frames,
        .elapsed_seconds = m_elapsed_seconds,
        .is_finished = IsFinished(),
    };
}

} // namespace bof3
