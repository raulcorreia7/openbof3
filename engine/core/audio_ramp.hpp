#pragma once

// Lock-free, real-time-safe stereo half-cosine fade envelope and underrun smoother.
// Enforces a >= 5.8 ms half-cosine ramp to prevent hard-step clicks on start, pause,
// resume, mute, unmute, track transition, and xrun/underrun boundaries.

#include <engine/core/scalars.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace core::audio {

inline constexpr f32 kMinClickFreeRampMs = 5.8f;
inline constexpr f32 kDefaultClickFreeRampMs = 6.0f;
inline constexpr u32 kDefaultRampSampleRateHz = 48000u;

[[nodiscard]] inline u32 ComputeRampFrames(u32 sample_rate_hz, f32 duration_ms = kDefaultClickFreeRampMs) noexcept {
    const u32 sr = std::max<u32>(sample_rate_hz, 1u);
    const f32 clamped_ms = std::max(duration_ms, kMinClickFreeRampMs);
    const f64 frames = std::ceil(static_cast<f64>(sr) * static_cast<f64>(clamped_ms) * 0.001);
    return static_cast<u32>(std::max<f64>(1.0, frames));
}

[[nodiscard]] inline f32 HalfCosineFadeIn(f32 t) noexcept {
    const f32 clamped = std::clamp(t, 0.0f, 1.0f);
    return 0.5f * (1.0f - std::cos(std::numbers::pi_v<f32> * clamped));
}

[[nodiscard]] inline f32 HalfCosineFadeOut(f32 t) noexcept {
    const f32 clamped = std::clamp(t, 0.0f, 1.0f);
    return 0.5f * (1.0f + std::cos(std::numbers::pi_v<f32> * clamped));
}

// Per-sample half-cosine envelope with smooth underrun decay from the last rendered stereo pair.
class CosineRampEnvelope {
public:
    CosineRampEnvelope() noexcept { Configure(kDefaultRampSampleRateHz, kDefaultClickFreeRampMs); }

    void Configure(u32 sample_rate_hz, f32 ramp_ms = kDefaultClickFreeRampMs) noexcept {
        m_sample_rate = std::max<u32>(sample_rate_hz, 1u);
        m_ramp_frames = ComputeRampFrames(m_sample_rate, ramp_ms);
    }

    void Reset(f32 initial_gain = 1.0f) noexcept {
        const f32 g = std::max(0.0f, initial_gain);
        m_current_gain = g;
        m_start_gain = g;
        m_target_gain = g;
        m_ramp_pos = 0u;
        m_ramping = false;
        m_decay_l = 0.0f;
        m_decay_r = 0.0f;
        m_decay_pos = 0u;
        m_decay_active = false;
        m_last_l = 0.0f;
        m_last_r = 0.0f;
    }

    void SetTarget(f32 target_gain) noexcept {
        const f32 clamped = std::max(0.0f, target_gain);
        if (std::abs(clamped - m_target_gain) <= 1e-6f) return;
        m_start_gain = m_current_gain;
        m_target_gain = clamped;
        m_ramp_pos = 0u;
        m_ramping = std::abs(m_target_gain - m_start_gain) > 1e-6f;
        if (!m_ramping) m_current_gain = m_target_gain;
    }

    void TriggerFadeIn(f32 target_gain = 1.0f) noexcept {
        const f32 clamped = std::max(0.0f, target_gain);
        m_decay_active = false;
        m_decay_pos = 0u;
        m_current_gain = 0.0f;
        m_start_gain = 0.0f;
        m_target_gain = clamped;
        m_ramp_pos = 0u;
        m_ramping = clamped > 1e-6f;
    }

    void TriggerFadeOut() noexcept { SetTarget(0.0f); }

    void BeginUnderrunDecay() noexcept {
        m_decay_l = m_last_l;
        m_decay_r = m_last_r;
        m_decay_pos = 0u;
        m_decay_active = (std::abs(m_decay_l) > 1e-7f || std::abs(m_decay_r) > 1e-7f);
        m_current_gain = 0.0f;
        m_start_gain = 0.0f;
        m_target_gain = 0.0f;
        m_ramp_pos = 0u;
        m_ramping = false;
        if (!m_decay_active) {
            m_last_l = 0.0f;
            m_last_r = 0.0f;
        }
    }

    [[nodiscard]] f32 NextGain() noexcept {
        if (!m_ramping) return m_current_gain;
        ++m_ramp_pos;
        if (m_ramp_pos >= m_ramp_frames) {
            m_current_gain = m_target_gain;
            m_ramping = false;
            return m_current_gain;
        }
        const f32 t = static_cast<f32>(m_ramp_pos) / static_cast<f32>(m_ramp_frames);
        m_current_gain = m_start_gain + (m_target_gain - m_start_gain) * HalfCosineFadeIn(t);
        return m_current_gain;
    }

    void ProcessStereoFrame(f32& l, f32& r) noexcept {
        m_decay_active = false;
        const f32 gain = NextGain();
        l *= gain;
        r *= gain;
        m_last_l = l;
        m_last_r = r;
    }

    void RenderUnderrunFrame(f32& out_l, f32& out_r) noexcept {
        if (m_decay_active && m_decay_pos < m_ramp_frames) {
            ++m_decay_pos;
            const f32 t = static_cast<f32>(m_decay_pos) / static_cast<f32>(m_ramp_frames);
            const f32 weight = HalfCosineFadeOut(t);
            out_l = m_decay_l * weight;
            out_r = m_decay_r * weight;
            m_last_l = out_l;
            m_last_r = out_r;
            if (m_decay_pos >= m_ramp_frames) {
                m_decay_active = false;
                m_last_l = 0.0f;
                m_last_r = 0.0f;
            }
            return;
        }
        out_l = 0.0f;
        out_r = 0.0f;
        m_last_l = 0.0f;
        m_last_r = 0.0f;
        m_decay_active = false;
    }

    void ProcessInterleaved(f32* out_interleaved, u32 frames, u32 channels) noexcept {
        if (out_interleaved == nullptr || frames == 0u || channels == 0u) return;
        m_decay_active = false;
        if (!m_ramping && m_current_gain == 1.0f) {
            const usize last_off = static_cast<usize>(frames - 1u) * channels;
            m_last_l = out_interleaved[last_off];
            m_last_r = channels > 1u ? out_interleaved[last_off + 1u] : m_last_l;
            return;
        }
        if (!m_ramping && m_current_gain == 0.0f) {
            std::memset(out_interleaved, 0, static_cast<usize>(frames) * channels * sizeof(f32));
            m_last_l = 0.0f;
            m_last_r = 0.0f;
            return;
        }
        for (u32 f = 0u; f < frames; ++f) {
            const f32 gain = NextGain();
            const usize off = static_cast<usize>(f) * channels;
            for (u32 c = 0u; c < channels; ++c) {
                out_interleaved[off + c] *= gain;
            }
            m_last_l = out_interleaved[off];
            m_last_r = channels > 1u ? out_interleaved[off + 1u] : m_last_l;
        }
    }

    void RenderUnderrunInterleaved(f32* out_interleaved, u32 frames, u32 channels) noexcept {
        if (out_interleaved == nullptr || frames == 0u || channels == 0u) return;
        for (u32 f = 0u; f < frames; ++f) {
            f32 l = 0.0f;
            f32 r = 0.0f;
            RenderUnderrunFrame(l, r);
            const usize off = static_cast<usize>(f) * channels;
            out_interleaved[off] = l;
            if (channels > 1u) {
                out_interleaved[off + 1u] = r;
                for (u32 c = 2u; c < channels; ++c) out_interleaved[off + c] = 0.0f;
            }
        }
    }

    [[nodiscard]] u32 SampleRate() const noexcept { return m_sample_rate; }
    [[nodiscard]] u32 RampFrames() const noexcept { return m_ramp_frames; }
    [[nodiscard]] f32 CurrentGain() const noexcept { return m_current_gain; }
    [[nodiscard]] f32 TargetGain() const noexcept { return m_target_gain; }
    [[nodiscard]] bool IsRamping() const noexcept { return m_ramping; }
    [[nodiscard]] bool IsDecaying() const noexcept { return m_decay_active; }
    [[nodiscard]] f32 LastLeft() const noexcept { return m_last_l; }
    [[nodiscard]] f32 LastRight() const noexcept { return m_last_r; }

private:
    u32 m_sample_rate = kDefaultRampSampleRateHz;
    u32 m_ramp_frames = 288u;
    f32 m_current_gain = 1.0f;
    f32 m_start_gain = 1.0f;
    f32 m_target_gain = 1.0f;
    u32 m_ramp_pos = 0u;
    bool m_ramping = false;
    f32 m_decay_l = 0.0f;
    f32 m_decay_r = 0.0f;
    u32 m_decay_pos = 0u;
    bool m_decay_active = false;
    f32 m_last_l = 0.0f;
    f32 m_last_r = 0.0f;
};

} // namespace core::audio
