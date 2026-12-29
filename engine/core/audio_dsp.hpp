#pragma once

// Zero-allocation real-time audio mastering and dynamic DSP primitives.

#include <engine/core/scalars.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>

namespace core::dsp {

namespace dsp_internal {

inline constexpr u32 kFloatExpMask = 0x7F800000u;
inline constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
inline constexpr f32 kMsToSec = 0.001f;
inline constexpr f32 kMinSampleRateHz = 1.0f;
inline constexpr f32 kMaxCutoffRatio = 0.49f;
inline constexpr f32 kMinCeilingLinear = 1e-4f;

[[nodiscard]] inline f32 FlushDenormal(f32 x) noexcept {
    return (std::bit_cast<u32>(x) & kFloatExpMask) == 0u ? 0.0f : x;
}

[[nodiscard]] inline f32 ComputeExpCoeff(f32 time_ms, f32 sample_rate_hz) noexcept {
    const f32 sr = std::max(sample_rate_hz, kMinSampleRateHz);
    const f32 samples = sr * (time_ms * kMsToSec);
    if (samples <= 1e-3f) return 0.0f;
    return std::exp(-1.0f / samples);
}

} // namespace dsp_internal

// Exact first-order RC high-pass filter (y[n] = alpha * (y[n-1] + x[n] - x[n-1])).
class FirstOrderHighPass {
public:
    FirstOrderHighPass() noexcept = default;

    void Configure(f32 cutoff_hz, f32 sample_rate_hz) noexcept {
        const f32 sr = std::max(sample_rate_hz, dsp_internal::kMinSampleRateHz);
        const f32 fc = std::clamp(cutoff_hz, 0.0f, sr * dsp_internal::kMaxCutoffRatio);
        if (fc <= 0.0f) {
            m_alpha = 1.0f;
            return;
        }
        const f32 rc = 1.0f / (dsp_internal::kTwoPi * fc);
        const f32 dt = 1.0f / sr;
        m_alpha = rc / (rc + dt);
    }

    [[nodiscard]] f32 Process(f32 x) noexcept {
        const f32 y = dsp_internal::FlushDenormal(m_alpha * (m_prev_y + x - m_prev_x));
        m_prev_x = x;
        m_prev_y = y;
        return y;
    }

    void Reset() noexcept {
        m_prev_x = 0.0f;
        m_prev_y = 0.0f;
    }

private:
    f32 m_alpha = 1.0f;
    f32 m_prev_x = 0.0f;
    f32 m_prev_y = 0.0f;
};

// Stereo-linked 8x oversampled Catmull-Rom/Hermite true-peak soft-knee lookahead limiter.
class StereoLookaheadLimiter {
public:
    static constexpr f32 kDefaultCeilingLinear = 0.859705f; // -1.313 dBTP
    static constexpr usize kLookaheadFrames = 64u;
    static constexpr u32 kOversampleFactor = 8u;
    static constexpr f32 kDefaultReleaseMs = 60.0f;
    static constexpr f32 kSoftKneeHalfWidthRatio = 0.10f;
    static constexpr f32 kAttackTimeConstants = 4.0f;

    StereoLookaheadLimiter() noexcept { Configure(44100.0f, kDefaultCeilingLinear); }

    void Configure(f32 sample_rate_hz, f32 ceiling_linear = kDefaultCeilingLinear) noexcept {
        m_ceiling = std::max(ceiling_linear, dsp_internal::kMinCeilingLinear);
        m_attack_coeff = std::exp(-kAttackTimeConstants / static_cast<f32>(kLookaheadFrames));
        m_release_coeff = dsp_internal::ComputeExpCoeff(kDefaultReleaseMs, sample_rate_hz);
    }

    void Reset() noexcept {
        m_ring_l.fill(0.0f);
        m_ring_r.fill(0.0f);
        m_peak_ring.fill(0.0f);
        m_hist_l.fill(0.0f);
        m_hist_r.fill(0.0f);
        m_write_pos = 0u;
        m_gain = 1.0f;
    }

    // 8-sub-sample Catmull-Rom/Hermite inter-sample true-peak estimate over [s1, s2] plus endpoints.
    [[nodiscard]] static f32 EstimateTruePeak4(f32 s0, f32 s1, f32 s2, f32 s3) noexcept {
        const f32 a = (-0.5f * s0) + (1.5f * s1) - (1.5f * s2) + (0.5f * s3);
        const f32 b = s0 - (2.5f * s1) + (2.0f * s2) - (0.5f * s3);
        const f32 c = (-0.5f * s0) + (0.5f * s2);
        const f32 d = s1;

        f32 peak = std::max({std::abs(s1), std::abs(s2), std::abs(s3)});
        constexpr f32 kStep = 1.0f / static_cast<f32>(kOversampleFactor);
        for (u32 k = 1u; k < kOversampleFactor; ++k) {
            const f32 t = static_cast<f32>(k) * kStep;
            const f32 v = ((a * t + b) * t + c) * t + d;
            peak = std::max(peak, std::abs(v));
        }
        return peak;
    }

    void ProcessFrame(f32& l, f32& r) noexcept {
        ShiftHistory(m_hist_l, l);
        ShiftHistory(m_hist_r, r);

        const f32 tp_l = EstimateTruePeak4(m_hist_l[0], m_hist_l[1], m_hist_l[2], m_hist_l[3]);
        const f32 tp_r = EstimateTruePeak4(m_hist_r[0], m_hist_r[1], m_hist_r[2], m_hist_r[3]);
        const f32 frame_peak = std::max(tp_l, tp_r);

        const f32 out_l = m_ring_l[m_write_pos];
        const f32 out_r = m_ring_r[m_write_pos];
        const f32 exit_peak = m_peak_ring[m_write_pos];
        const f32 exit_peak_1 = m_peak_ring[(m_write_pos + 1u) % kLookaheadFrames];
        const f32 exit_peak_2 = m_peak_ring[(m_write_pos + 2u) % kLookaheadFrames];

        m_ring_l[m_write_pos] = l;
        m_ring_r[m_write_pos] = r;
        m_peak_ring[m_write_pos] = frame_peak;
        m_write_pos = (m_write_pos + 1u) % kLookaheadFrames;

        f32 window_peak = exit_peak;
        for (const f32 p : m_peak_ring) window_peak = std::max(window_peak, p);

        const f32 target_gain = ComputeSoftKneeGain(window_peak, m_ceiling);
        const f32 coeff = (target_gain < m_gain) ? m_attack_coeff : m_release_coeff;
        m_gain = dsp_internal::FlushDenormal(target_gain + (m_gain - target_gain) * coeff);

        const f32 hard_peak = std::max({exit_peak, exit_peak_1, exit_peak_2, std::abs(out_l), std::abs(out_r)});
        if (hard_peak > m_ceiling) {
            m_gain = std::min(m_gain, m_ceiling / hard_peak);
        }

        l = out_l * m_gain;
        r = out_r * m_gain;
    }

private:
    static void ShiftHistory(std::array<f32, 4>& hist, f32 sample) noexcept {
        hist[0] = hist[1];
        hist[1] = hist[2];
        hist[2] = hist[3];
        hist[3] = sample;
    }

    [[nodiscard]] static f32 ComputeSoftKneeGain(f32 peak, f32 ceiling) noexcept {
        const f32 knee_lo = ceiling * (1.0f - kSoftKneeHalfWidthRatio);
        const f32 knee_hi = ceiling * (1.0f + kSoftKneeHalfWidthRatio);
        if (peak <= knee_lo) return 1.0f;
        if (peak >= knee_hi) return ceiling / peak;
        const f32 width = knee_hi - knee_lo;
        const f32 t = (peak - knee_lo) / width;
        const f32 out_level = peak - (0.5f * width * t * t);
        return out_level / peak;
    }

    std::array<f32, kLookaheadFrames> m_ring_l{};
    std::array<f32, kLookaheadFrames> m_ring_r{};
    std::array<f32, kLookaheadFrames> m_peak_ring{};
    std::array<f32, 4> m_hist_l{};
    std::array<f32, 4> m_hist_r{};
    usize m_write_pos = 0u;
    f32 m_ceiling = kDefaultCeilingLinear;
    f32 m_attack_coeff = 0.0f;
    f32 m_release_coeff = 0.0f;
    f32 m_gain = 1.0f;
};

// SFX-triggered music/stream dynamic ducker with attack, onset hold, release, and hysteresis.
class ImpactDucker {
public:
    static constexpr f32 kAttackMs = 22.0f;
    static constexpr f32 kHoldMs = 100.0f;
    static constexpr f32 kReleaseMs = 460.0f;
    static constexpr f32 kEngageThresh = 0.28f;
    static constexpr f32 kRearmThresh = 0.14f;
    static constexpr f32 kDuckedGain = 0.45f;

    ImpactDucker() noexcept { Configure(44100.0f); }

    void Configure(f32 sample_rate_hz) noexcept {
        const f32 sr = std::max(sample_rate_hz, dsp_internal::kMinSampleRateHz);
        m_attack_coeff = dsp_internal::ComputeExpCoeff(kAttackMs, sr);
        m_release_coeff = dsp_internal::ComputeExpCoeff(kReleaseMs, sr);
        m_hold_frames = static_cast<u32>(std::max(1.0f, std::round(sr * (kHoldMs * dsp_internal::kMsToSec))));
    }

    void Reset() noexcept {
        m_gain = 1.0f;
        m_hold_remaining = 0u;
        m_armed = true;
    }

    void ProcessFrame(f32 sfx_energy, f32& music_gain_out) noexcept {
        if (m_armed && sfx_energy >= kEngageThresh) {
            m_armed = false;
            m_hold_remaining = m_hold_frames;
        } else if (!m_armed && sfx_energy <= kRearmThresh) {
            m_armed = true;
        }

        if (m_hold_remaining > 0u) {
            m_gain = dsp_internal::FlushDenormal(kDuckedGain + (m_gain - kDuckedGain) * m_attack_coeff);
            --m_hold_remaining;
        } else {
            m_gain = dsp_internal::FlushDenormal(1.0f + (m_gain - 1.0f) * m_release_coeff);
        }
        music_gain_out = m_gain;
    }

private:
    f32 m_attack_coeff = 0.0f;
    f32 m_release_coeff = 0.0f;
    u32 m_hold_frames = 4410u;
    u32 m_hold_remaining = 0u;
    f32 m_gain = 1.0f;
    bool m_armed = true;
};

} // namespace core::dsp
