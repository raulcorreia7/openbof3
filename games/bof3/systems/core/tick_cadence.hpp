#pragma once

// Retail PS1 fixed-timestep GameClock ("Fix Your Timestep!"):
// 30 Hz (VSync(2)) for gameplay ticks, 60 Hz (VSync(0)) strictly for STR movies and screen fades.

#include <engine/core/scalars.hpp>

#include <algorithm>

namespace bof3::core {

using ::core::f64;
using ::core::u32;
using ::core::u64;
using ::core::u8;

inline constexpr u32 kRetailGameplayHz = 30u;
inline constexpr u32 kRetailMovieFadeHz = 60u;
inline constexpr u32 kRetailVsyncGameplay = 2u;  // PS1 VSync(2) -> 30 Hz
inline constexpr u32 kRetailVsyncMovieFade = 0u; // PS1 VSync(0) -> 60 Hz
inline constexpr f64 kRetailGameplayDt = 1.0 / static_cast<f64>(kRetailGameplayHz);
inline constexpr f64 kRetailMovieFadeDt = 1.0 / static_cast<f64>(kRetailMovieFadeHz);
inline constexpr u32 kDefaultMaxStepsPerFrame = 8u;

enum class TickMode : u8 {
    Gameplay30Hz = 0,
    MovieOrFade60Hz = 1,
};

struct TickStepBatch {
    u32 steps = 0u;
    f64 fixed_dt = kRetailGameplayDt;
    f64 alpha = 0.0;
    TickMode mode = TickMode::Gameplay30Hz;
};

class GameClock {
public:
    explicit constexpr GameClock(TickMode mode = TickMode::Gameplay30Hz,
                                 u32 max_steps_per_frame = kDefaultMaxStepsPerFrame) noexcept
        : m_mode(mode), m_max_steps(max_steps_per_frame > 0u ? max_steps_per_frame : 1u) {}

    constexpr void SetMode(TickMode mode) noexcept { m_mode = mode; }
    [[nodiscard]] constexpr TickMode Mode() const noexcept { return m_mode; }

    [[nodiscard]] constexpr u32 TargetHz() const noexcept {
        return m_mode == TickMode::MovieOrFade60Hz ? kRetailMovieFadeHz : kRetailGameplayHz;
    }

    [[nodiscard]] constexpr u32 VsyncInterval() const noexcept {
        return m_mode == TickMode::MovieOrFade60Hz ? kRetailVsyncMovieFade : kRetailVsyncGameplay;
    }

    [[nodiscard]] constexpr f64 FixedDt() const noexcept {
        return m_mode == TickMode::MovieOrFade60Hz ? kRetailMovieFadeDt : kRetailGameplayDt;
    }

    [[nodiscard]] constexpr u64 TotalTicks() const noexcept { return m_total_ticks; }
    [[nodiscard]] constexpr f64 Alpha() const noexcept { return m_alpha; }

    constexpr void Reset() noexcept {
        m_accumulator = 0.0;
        m_alpha = 0.0;
        m_total_ticks = 0u;
    }

    [[nodiscard]] constexpr TickStepBatch Accumulate(f64 frame_dt) noexcept {
        const f64 step_dt = FixedDt();
        if (frame_dt > 0.0) {
            const f64 max_window = step_dt * static_cast<f64>(m_max_steps);
            m_accumulator += std::min(frame_dt, max_window);
        }
        u32 steps = 0u;
        while (m_accumulator + 1e-12 >= step_dt && steps < m_max_steps) {
            m_accumulator -= step_dt;
            if (m_accumulator < 0.0) m_accumulator = 0.0;
            ++steps;
            ++m_total_ticks;
        }
        m_alpha = std::clamp(m_accumulator / step_dt, 0.0, 1.0);
        return TickStepBatch{
            .steps = steps,
            .fixed_dt = step_dt,
            .alpha = m_alpha,
            .mode = m_mode,
        };
    }

private:
    TickMode m_mode = TickMode::Gameplay30Hz;
    u32 m_max_steps = kDefaultMaxStepsPerFrame;
    f64 m_accumulator = 0.0;
    f64 m_alpha = 0.0;
    u64 m_total_ticks = 0u;
};

using TickCadence = GameClock;

} // namespace bof3::core
