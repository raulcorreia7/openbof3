#pragma once

// Zero-judder frame pacing, VRR display cadence tracking, and focus/reconnect input suppression.

#include <engine/core/scalars.hpp>

#include <array>

namespace client {

using core::f64;
using core::u32;
using core::u64;
using core::usize;

// Tracks measured display present intervals with outlier clamping and fixed-vs-VRR cadence detection
// without rigid harmonic locking.
class DisplayCadence final {
public:
    static constexpr f64 kMinPresentHz = 20.0;
    static constexpr f64 kMaxPresentHz = 360.0;
    static constexpr f64 kDefaultNominalHz = 60.0;
    static constexpr f64 kMinPresentPeriodSec = 1.0 / kMaxPresentHz;
    static constexpr f64 kMaxPresentPeriodSec = 1.0 / kMinPresentHz;
    static constexpr f64 kMaxPresentToleranceSec = 0.0015;
    static constexpr f64 kPresentToleranceDivisor = 6.0;
    static constexpr usize kHistoryCapacity = 32u;

    DisplayCadence() noexcept = default;

    void Reset(f64 nominal_hz = kDefaultNominalHz) noexcept;
    void ObservePresentInterval(f64 dt_sec, f64 nominal_hz, bool vrr_hint) noexcept;

    [[nodiscard]] static constexpr f64 PresentToleranceSec(f64 period_sec) noexcept {
        if (period_sec <= 0.0) return 0.0;
        const f64 scaled = period_sec / kPresentToleranceDivisor;
        return scaled < kMaxPresentToleranceSec ? scaled : kMaxPresentToleranceSec;
    }

    [[nodiscard]] bool ShouldSkipIdlePresent(f64 remaining_until_vblank_sec) const noexcept {
        return remaining_until_vblank_sec >= 0.0 &&
               remaining_until_vblank_sec <= PresentToleranceSec(m_effective_period_sec);
    }

    [[nodiscard]] f64 EffectivePeriodSec() const noexcept { return m_effective_period_sec; }
    [[nodiscard]] f64 NominalPeriodSec() const noexcept { return m_nominal_period_sec; }
    [[nodiscard]] bool IsVrrActive() const noexcept { return m_vrr_active; }

private:
    std::array<f64, kHistoryCapacity> m_history{};
    usize m_cursor = 0u;
    usize m_count = 0u;
    f64 m_nominal_period_sec = 1.0 / kDefaultNominalHz;
    f64 m_effective_period_sec = 1.0 / kDefaultNominalHz;
    u32 m_vrr_hold_frames = 0u;
    u32 m_transient_miss_count = 0u;
    bool m_vrr_active = false;
};

struct PacedPlan {
    static constexpr f64 kDefaultSimTickSec = 1.0 / 60.0;

    u32 sim_ticks = 0u;
    f64 motion_alpha = 1.0;
    f64 sampled_deadline_sec = 0.0;
    f64 sim_tick_sec = kDefaultSimTickSec;
    bool vrr_active = false;
};

// Advances fixed-step simulation strictly along planned sample intervals or VRR cadence
// and anchors interpolation alpha to the planned display sample timestamp.
class FramePacer final {
public:
    static constexpr f64 kDefaultSimTickSec = PacedPlan::kDefaultSimTickSec;
    static constexpr u32 kDefaultMaxCatchupTicks = 4u;
    static constexpr f64 kMaxFrameDeltaSec = 0.25;

    FramePacer() noexcept = default;

    void Configure(f64 sim_tick_sec, u32 max_catchup_ticks = kDefaultMaxCatchupTicks) noexcept;
    void Reset(f64 now_sec, f64 display_hz) noexcept;

    [[nodiscard]] PacedPlan PlanNextFrame(f64 now_sec, f64 display_hz, bool vrr_hint) noexcept;
    [[nodiscard]] f64 RefreshLiveMotionAlpha(const PacedPlan& plan, f64 now_sec) const noexcept;

    [[nodiscard]] const DisplayCadence& Cadence() const noexcept { return m_cadence; }
    [[nodiscard]] f64 AccumulatorSec() const noexcept { return m_accumulator_sec; }
    [[nodiscard]] u64 TotalSimTicks() const noexcept { return m_total_sim_ticks; }

private:
    DisplayCadence m_cadence{};
    f64 m_sim_tick_sec = kDefaultSimTickSec;
    u32 m_max_catchup_ticks = kDefaultMaxCatchupTicks;
    f64 m_accumulator_sec = 0.0;
    f64 m_last_now_sec = 0.0;
    f64 m_planned_deadline_sec = 0.0;
    u64 m_total_sim_ticks = 0u;
    bool m_initialized = false;
};

// Suppresses held, pressed, and repeated buttons across focus loss, focus restore, minimize/background
// transitions, and gamepad reconnects until each latched button is physically released.
class FocusInputGuard final {
public:
    struct FilteredInput {
        u32 held = 0u;
        u32 pressed = 0u;
        u32 repeated = 0u;
        bool cleared = false;
    };

    FocusInputGuard() noexcept = default;

    [[nodiscard]] FilteredInput Update(bool has_focus, bool minimized, u32 gamepad_gen, u32 raw_held, u32 raw_pressed,
                                       u32 raw_repeated) noexcept;

    void SuppressMask(u32 mask) noexcept { m_suppressed_mask |= mask; }
    [[nodiscard]] u32 SuppressedMask() const noexcept { return m_suppressed_mask; }
    void Reset() noexcept;

private:
    u32 m_suppressed_mask = 0u;
    u32 m_prev_gamepad_gen = 0u;
    bool m_initialized = false;
    bool m_was_focused = true;
    bool m_was_minimized = false;
};

enum class PresentationPhase : core::u8 {
    Overworld = 0,
    Field = 1,
    Battle = 2,
    Casting = 3,
    Camp = 4,
    Menu = 5,
    Cutscene = 6,
    Shop = 7,
    Fishing = 8,
    DualPageMenu = 9,
    Substate = 10,
};

struct ContinuitySnapshot {
    core::f32 exposure_ev = 0.0f;
    core::f32 ambient_scale = 1.0f;
    core::f32 shadow_opacity = 1.0f;
    core::f32 weather_intensity = 0.0f;
    core::f32 aspect_ratio = 4.0f / 3.0f;
    core::f32 water_intensity = 0.0f;
    core::f32 grade_strength = 1.0f;
};

// Preserves lighting, exposure, aspect, shadow, water, weather, and grading continuity across
// every game-mode, substate, menu, battle, camp, shop, fishing, world-map, and dual-page
// transition without mid-phase resets; snaps cleanly only on explicit room/scene warps.
class SceneContinuityController final {
public:
    static constexpr core::f32 kDefaultBlendSec = 0.25f;

    void BeginPhase(PresentationPhase phase, const ContinuitySnapshot& target,
                    core::f32 blend_sec = kDefaultBlendSec) noexcept;
    void BeginSubstatePreserve(PresentationPhase phase) noexcept;
    void NotifySceneWarp(PresentationPhase phase, const ContinuitySnapshot& target) noexcept;
    [[nodiscard]] ContinuitySnapshot Step(core::f32 dt_sec) noexcept;

    [[nodiscard]] PresentationPhase ActivePhase() const noexcept { return m_phase; }
    [[nodiscard]] bool IsBlending() const noexcept { return m_elapsed_sec < m_duration_sec; }
    [[nodiscard]] const ContinuitySnapshot& Current() const noexcept { return m_current; }

private:
    PresentationPhase m_phase = PresentationPhase::Field;
    ContinuitySnapshot m_from{};
    ContinuitySnapshot m_target{};
    ContinuitySnapshot m_current{};
    core::f32 m_elapsed_sec = 0.0f;
    core::f32 m_duration_sec = 0.0f;
    bool m_initialized = false;
};

} // namespace client
