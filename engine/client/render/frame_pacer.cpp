#include <engine/client/render/frame_pacer.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

constexpr usize kMinSamplesForVrrDetect = DisplayCadence::kHistoryCapacity;
constexpr f64 kVrrRelativeDriftThreshold = 0.03;
constexpr f64 kVrrAutocorrFloor = 0.25;
constexpr u32 kVrrHysteresisFrames = 120u;
constexpr f64 kFixedEwmaAlpha = 0.15;
constexpr f64 kVrrEwmaAlpha = 0.35;
constexpr f64 kFixedSnapToleranceRatio = 0.02;
constexpr u32 kTransientMissThreshold = 2u;
constexpr f64 kPhaseWrapEpsilonSec = 1.0e-9;

[[nodiscard]] f64 SanitizeNominalHz(f64 nominal_hz) noexcept {
    if (!std::isfinite(nominal_hz) || nominal_hz <= 0.0) {
        return DisplayCadence::kDefaultNominalHz;
    }
    return std::clamp(nominal_hz, DisplayCadence::kMinPresentHz, DisplayCadence::kMaxPresentHz);
}

[[nodiscard]] f64 ClampPresentInterval(f64 dt_sec, f64 fallback_period_sec) noexcept {
    if (!std::isfinite(dt_sec) || dt_sec <= 0.0) {
        return std::clamp(fallback_period_sec, DisplayCadence::kMinPresentPeriodSec,
                          DisplayCadence::kMaxPresentPeriodSec);
    }
    return std::clamp(dt_sec, DisplayCadence::kMinPresentPeriodSec, DisplayCadence::kMaxPresentPeriodSec);
}

struct CadenceStats {
    f64 mean = 0.0;
    f64 stddev = 0.0;
    f64 lag1_corr = 0.0;
};

[[nodiscard]] CadenceStats ComputeCadenceStats(const std::array<f64, DisplayCadence::kHistoryCapacity>& history,
                                               usize cursor, usize count) noexcept {
    if (count == 0u) return {};
    const usize start = (cursor + DisplayCadence::kHistoryCapacity - count) % DisplayCadence::kHistoryCapacity;
    f64 sum = 0.0;
    for (usize i = 0u; i < count; ++i) {
        sum += history[(start + i) % DisplayCadence::kHistoryCapacity];
    }
    const f64 mean = sum / static_cast<f64>(count);

    f64 var_sum = 0.0;
    f64 cov_sum = 0.0;
    f64 prev_diff = 0.0;
    for (usize i = 0u; i < count; ++i) {
        const f64 diff = history[(start + i) % DisplayCadence::kHistoryCapacity] - mean;
        var_sum += diff * diff;
        if (i > 0u) cov_sum += diff * prev_diff;
        prev_diff = diff;
    }
    const f64 variance = var_sum / static_cast<f64>(count);
    const f64 lag1_corr = (var_sum > 0.0 && count > 1u) ? (cov_sum / var_sum) : 0.0;
    return CadenceStats{mean, std::sqrt(variance), lag1_corr};
}

} // namespace

void DisplayCadence::Reset(f64 nominal_hz) noexcept {
    const f64 safe_hz = SanitizeNominalHz(nominal_hz);
    m_nominal_period_sec = 1.0 / safe_hz;
    m_effective_period_sec = m_nominal_period_sec;
    m_history.fill(0.0);
    m_cursor = 0u;
    m_count = 0u;
    m_vrr_hold_frames = 0u;
    m_transient_miss_count = 0u;
    m_vrr_active = false;
}

void DisplayCadence::ObservePresentInterval(f64 dt_sec, f64 nominal_hz, bool vrr_hint) noexcept {
    const f64 safe_hz = SanitizeNominalHz(nominal_hz);
    m_nominal_period_sec = 1.0 / safe_hz;
    const f64 clamped_dt = ClampPresentInterval(dt_sec, m_nominal_period_sec);

    m_history[m_cursor] = clamped_dt;
    m_cursor = (m_cursor + 1u) % kHistoryCapacity;
    if (m_count < kHistoryCapacity) ++m_count;

    bool detected_vrr = vrr_hint;
    if (!detected_vrr && m_count >= kMinSamplesForVrrDetect) {
        const CadenceStats stats = ComputeCadenceStats(m_history, m_cursor, m_count);
        const f64 mean_drift = std::abs(stats.mean - m_nominal_period_sec) / m_nominal_period_sec;
        const f64 rel_jitter = (stats.mean > 0.0) ? (stats.stddev / stats.mean) : 0.0;
        const bool sustained_shift = mean_drift >= kVrrRelativeDriftThreshold;
        const bool non_jitter_variance =
            rel_jitter >= kVrrRelativeDriftThreshold && stats.lag1_corr >= kVrrAutocorrFloor;
        detected_vrr = sustained_shift || non_jitter_variance;
    }
    if (detected_vrr) {
        m_vrr_hold_frames = kVrrHysteresisFrames;
        m_vrr_active = true;
    } else if (m_vrr_hold_frames > 0u) {
        --m_vrr_hold_frames;
        m_vrr_active = true;
    } else {
        m_vrr_active = false;
    }

    if (m_count == 1u) {
        m_effective_period_sec = m_vrr_active ? clamped_dt : m_nominal_period_sec;
        return;
    }

    if (m_vrr_active) {
        m_transient_miss_count = 0u;
        m_effective_period_sec = (kVrrEwmaAlpha * clamped_dt) + ((1.0 - kVrrEwmaAlpha) * m_effective_period_sec);
        return;
    }

    const f64 blended = (kFixedEwmaAlpha * clamped_dt) + ((1.0 - kFixedEwmaAlpha) * m_effective_period_sec);
    const f64 rel_err = std::abs(blended - m_nominal_period_sec) / m_nominal_period_sec;
    if (rel_err <= kFixedSnapToleranceRatio) {
        m_transient_miss_count = 0u;
        m_effective_period_sec = m_nominal_period_sec;
        return;
    }
    // Absorb a single bounded transient OS wake jitter spike without dropping out of nominal fixed cadence.
    ++m_transient_miss_count;
    if (m_transient_miss_count < kTransientMissThreshold) {
        m_effective_period_sec = m_nominal_period_sec;
        return;
    }
    m_effective_period_sec = blended;
}

void FramePacer::Configure(f64 sim_tick_sec, u32 max_catchup_ticks) noexcept {
    m_sim_tick_sec = (std::isfinite(sim_tick_sec) && sim_tick_sec > 0.0) ? sim_tick_sec : kDefaultSimTickSec;
    m_max_catchup_ticks = max_catchup_ticks > 0u ? max_catchup_ticks : 1u;
}

void FramePacer::Reset(f64 now_sec, f64 display_hz) noexcept {
    const f64 safe_now = std::isfinite(now_sec) ? now_sec : 0.0;
    m_cadence.Reset(display_hz);
    m_accumulator_sec = 0.0;
    m_last_now_sec = safe_now;
    m_planned_deadline_sec = safe_now;
    m_total_sim_ticks = 0u;
    m_initialized = true;
}

PacedPlan FramePacer::PlanNextFrame(f64 now_sec, f64 display_hz, bool vrr_hint) noexcept {
    const f64 safe_now = std::isfinite(now_sec) ? now_sec : m_last_now_sec;
    if (!m_initialized) {
        Reset(safe_now, display_hz);
        return PacedPlan{
            .sim_ticks = 0u,
            .motion_alpha = 0.0,
            .sampled_deadline_sec = safe_now,
            .sim_tick_sec = m_sim_tick_sec,
            .vrr_active = vrr_hint,
        };
    }

    const f64 raw_dt = std::max(0.0, safe_now - m_last_now_sec);
    m_last_now_sec = safe_now;
    if (raw_dt > 0.0) {
        m_cadence.ObservePresentInterval(raw_dt, display_hz, vrr_hint);
    }

    f64 step_dt = 0.0;
    if (m_cadence.IsVrrActive()) {
        step_dt = std::min(raw_dt, kMaxFrameDeltaSec);
        m_planned_deadline_sec = safe_now;
    } else {
        const f64 nominal_period = m_cadence.NominalPeriodSec();
        const f64 delta_from_planned = safe_now - m_planned_deadline_sec;
        if (delta_from_planned > kMaxFrameDeltaSec) {
            step_dt = kMaxFrameDeltaSec;
            m_planned_deadline_sec = safe_now;
        } else if (delta_from_planned >= 0.0) {
            const f64 early_wake_slop = DisplayCadence::PresentToleranceSec(nominal_period);
            const f64 intervals_f = std::floor((delta_from_planned + early_wake_slop) / nominal_period);
            const u32 intervals = intervals_f > 0.0 ? static_cast<u32>(intervals_f) : 0u;
            step_dt = static_cast<f64>(intervals) * nominal_period;
            m_planned_deadline_sec += step_dt;
        }
    }

    m_accumulator_sec += step_dt;
    u32 sim_ticks = 0u;
    while ((m_accumulator_sec + kPhaseWrapEpsilonSec) >= m_sim_tick_sec && sim_ticks < m_max_catchup_ticks) {
        m_accumulator_sec -= m_sim_tick_sec;
        ++sim_ticks;
    }
    if (sim_ticks == m_max_catchup_ticks && m_accumulator_sec > m_sim_tick_sec) {
        m_accumulator_sec = m_sim_tick_sec;
    }
    m_total_sim_ticks += sim_ticks;

    const f64 motion_alpha = std::clamp(m_accumulator_sec / m_sim_tick_sec, 0.0, 1.0);
    return PacedPlan{
        .sim_ticks = sim_ticks,
        .motion_alpha = motion_alpha,
        .sampled_deadline_sec = m_planned_deadline_sec,
        .sim_tick_sec = m_sim_tick_sec,
        .vrr_active = m_cadence.IsVrrActive(),
    };
}

f64 FramePacer::RefreshLiveMotionAlpha(const PacedPlan& plan, f64 now_sec) const noexcept {
    if (plan.sampled_deadline_sec > 0.0) {
        return std::clamp(plan.motion_alpha, 0.0, 1.0);
    }
    if (!m_initialized || !std::isfinite(now_sec) || !std::isfinite(plan.sim_tick_sec) || plan.sim_tick_sec <= 0.0) {
        return std::clamp(plan.motion_alpha, 0.0, 1.0);
    }
    const f64 extra_dt = std::clamp(now_sec - m_last_now_sec, 0.0, plan.sim_tick_sec);
    return std::clamp((m_accumulator_sec + extra_dt) / plan.sim_tick_sec, 0.0, 1.0);
}

FocusInputGuard::FilteredInput FocusInputGuard::Update(bool has_focus, bool minimized, u32 gamepad_gen, u32 raw_held,
                                                       u32 raw_pressed, u32 raw_repeated) noexcept {
    if (!m_initialized) {
        m_initialized = true;
        m_was_focused = has_focus;
        m_was_minimized = minimized;
        m_prev_gamepad_gen = gamepad_gen;
        if (!has_focus || minimized) {
            m_suppressed_mask |= (raw_held | raw_pressed);
            return FilteredInput{0u, 0u, 0u, true};
        }
        return FilteredInput{raw_held, raw_pressed, raw_repeated, false};
    }

    const bool focus_lost = m_was_focused && !has_focus;
    const bool focus_restored = !m_was_focused && has_focus;
    const bool minimize_changed = minimized != m_was_minimized;
    const bool gamepad_reconnected = gamepad_gen != m_prev_gamepad_gen;

    m_was_focused = has_focus;
    m_was_minimized = minimized;
    m_prev_gamepad_gen = gamepad_gen;

    if (!has_focus || minimized) {
        m_suppressed_mask |= (raw_held | raw_pressed);
        return FilteredInput{0u, 0u, 0u, true};
    }

    if (focus_lost || focus_restored || minimize_changed || gamepad_reconnected) {
        m_suppressed_mask = (m_suppressed_mask | raw_held | raw_pressed) & raw_held;
        return FilteredInput{0u, 0u, 0u, true};
    }

    m_suppressed_mask &= raw_held;
    const u32 allow_mask = ~m_suppressed_mask;
    return FilteredInput{
        .held = raw_held & allow_mask,
        .pressed = raw_pressed & allow_mask,
        .repeated = raw_repeated & allow_mask,
        .cleared = false,
    };
}

void FocusInputGuard::Reset() noexcept {
    m_suppressed_mask = 0u;
    m_prev_gamepad_gen = 0u;
    m_initialized = false;
    m_was_focused = true;
    m_was_minimized = false;
}

namespace {

[[nodiscard]] core::f32 LerpContinuity(core::f32 a, core::f32 b, core::f32 t) noexcept {
    return a + (b - a) * t;
}

} // namespace

void SceneContinuityController::BeginPhase(PresentationPhase phase, const ContinuitySnapshot& target,
                                           core::f32 blend_sec) noexcept {
    m_phase = phase;
    if (!m_initialized || !std::isfinite(blend_sec) || blend_sec <= 0.0f) {
        m_from = target;
        m_target = target;
        m_current = target;
        m_elapsed_sec = 0.0f;
        m_duration_sec = 0.0f;
        m_initialized = true;
        return;
    }
    m_from = m_current;
    m_target = target;
    m_elapsed_sec = 0.0f;
    m_duration_sec = blend_sec;
}

void SceneContinuityController::BeginSubstatePreserve(PresentationPhase phase) noexcept {
    m_phase = phase;
    if (!m_initialized) {
        m_initialized = true;
    }
    m_from = m_current;
    m_target = m_current;
    m_elapsed_sec = 0.0f;
    m_duration_sec = 0.0f;
}

void SceneContinuityController::NotifySceneWarp(PresentationPhase phase, const ContinuitySnapshot& target) noexcept {
    m_phase = phase;
    m_from = target;
    m_target = target;
    m_current = target;
    m_elapsed_sec = 0.0f;
    m_duration_sec = 0.0f;
    m_initialized = true;
}

ContinuitySnapshot SceneContinuityController::Step(core::f32 dt_sec) noexcept {
    if (!m_initialized || m_duration_sec <= 0.0f || m_elapsed_sec >= m_duration_sec) {
        m_current = m_target;
        return m_current;
    }
    if (std::isfinite(dt_sec) && dt_sec > 0.0f) {
        m_elapsed_sec = std::min(m_duration_sec, m_elapsed_sec + dt_sec);
    }
    const core::f32 u = std::clamp(m_elapsed_sec / m_duration_sec, 0.0f, 1.0f);
    const core::f32 s = u * u * (3.0f - 2.0f * u);
    m_current.exposure_ev = LerpContinuity(m_from.exposure_ev, m_target.exposure_ev, s);
    m_current.ambient_scale = LerpContinuity(m_from.ambient_scale, m_target.ambient_scale, s);
    m_current.shadow_opacity = LerpContinuity(m_from.shadow_opacity, m_target.shadow_opacity, s);
    m_current.weather_intensity = LerpContinuity(m_from.weather_intensity, m_target.weather_intensity, s);
    m_current.aspect_ratio = LerpContinuity(m_from.aspect_ratio, m_target.aspect_ratio, s);
    m_current.water_intensity = LerpContinuity(m_from.water_intensity, m_target.water_intensity, s);
    m_current.grade_strength = LerpContinuity(m_from.grade_strength, m_target.grade_strength, s);
    return m_current;
}

} // namespace client
