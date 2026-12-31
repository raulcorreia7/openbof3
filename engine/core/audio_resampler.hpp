#pragma once

// Lock-free, zero-allocation stereo adaptive ring resampler with cubic Hermite
// interpolation, smooth PI Dynamic Rate Control (+/-0.5% max skew), and >=5.8 ms
// half-cosine fade ramps across start, pause, mute, underrun, and overflow recovery.

#include <engine/core/audio_ramp.hpp>
#include <engine/core/scalars.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>

namespace core::audio {

class AdaptiveRingResampler {
public:
    static constexpr u32 kRingFrames = 16384u;
    static constexpr u32 kRingMask = kRingFrames - 1u;
    static constexpr u32 kChannels = 2u;
    static constexpr u32 kDefaultSampleRateHz = 48000u;
    static constexpr f32 kDefaultTargetLatencyMs = 55.0f;
    static constexpr f64 kMaxDrcSkew = 0.005;
    static constexpr f64 kDrcSlewPerSec = 0.02;
    static constexpr f64 kDrcEmaTauSec = 0.35;
    static constexpr f64 kDrcKp = 0.006;
    static constexpr f64 kDrcKi = 0.004;
    static constexpr u32 kMinPrimeFrames = 4u;
    static constexpr u32 kOverflowRecoveryHeadroom = 1024u;
    static constexpr usize kCacheLineBytes = 64u;

    AdaptiveRingResampler() noexcept { Configure(kDefaultSampleRateHz, kDefaultSampleRateHz, kDefaultTargetLatencyMs); }

    void Configure(u32 source_rate_hz, u32 output_rate_hz, f32 target_latency_ms = kDefaultTargetLatencyMs,
                   f32 ramp_ms = kDefaultClickFreeRampMs) noexcept {
        const u32 src = source_rate_hz > 0u ? source_rate_hz : kDefaultSampleRateHz;
        const u32 dst = output_rate_hz > 0u ? output_rate_hz : kDefaultSampleRateHz;
        m_source_rate_hz.store(src, std::memory_order_relaxed);
        m_output_rate_hz.store(dst, std::memory_order_relaxed);
        m_target_latency_ms.store(std::max(0.0f, target_latency_ms), std::memory_order_relaxed);
        m_ramp_ms = std::max(ramp_ms, kMinClickFreeRampMs);
        m_active_source_rate = src;
        m_active_output_rate = dst;
        m_drc_enabled = target_latency_ms > 0.0f;
        m_target_fill = ComputeTargetFill(src, target_latency_ms);
        m_ramp.Configure(dst, m_ramp_ms);
        Reset();
    }

    void SetSourceSampleRate(u32 source_rate_hz) noexcept {
        if (source_rate_hz == 0u) return;
        m_source_rate_hz.store(source_rate_hz, std::memory_order_release);
    }

    void SetOutputSampleRate(u32 output_rate_hz) noexcept {
        if (output_rate_hz == 0u) return;
        m_output_rate_hz.store(output_rate_hz, std::memory_order_release);
    }

    void Reset() noexcept {
        m_write_pos.store(0u, std::memory_order_relaxed);
        m_read_pos.store(0u, std::memory_order_relaxed);
        m_underruns.store(0u, std::memory_order_relaxed);
        m_overflows.store(0u, std::memory_order_relaxed);
        m_dropped_frames.store(0u, std::memory_order_relaxed);
        m_last_drc_ratio.store(1.0f, std::memory_order_relaxed);
        m_hist = {};
        m_hist_loaded = 0u;
        m_frac = 0.0;
        m_primed = false;
        m_ema_avail = static_cast<f64>(m_target_fill);
        m_integral = 0.0;
        m_smoothed_skew = 0.0;
        m_recovering_overflow = false;
        m_ramp.Reset(0.0f);
    }

    u32 PushS16(const i16* interleaved_stereo, u32 frames) noexcept {
        if (interleaved_stereo == nullptr || frames == 0u) return 0u;
        constexpr f32 kInvS16 = 1.0f / 32768.0f;
        const u32 w = m_write_pos.load(std::memory_order_relaxed);
        const u32 r = m_read_pos.load(std::memory_order_acquire);
        const u32 free_frames = kRingFrames - (w - r);
        const u32 count = std::min(frames, free_frames);
        if (count < frames) {
            m_overflows.fetch_add(1u, std::memory_order_relaxed);
            m_dropped_frames.fetch_add(frames - count, std::memory_order_relaxed);
        }
        for (u32 i = 0u; i < count; ++i) {
            const u32 slot = (w + i) & kRingMask;
            m_ring[static_cast<usize>(slot) * kChannels] =
                static_cast<f32>(interleaved_stereo[static_cast<usize>(i) * 2u]) * kInvS16;
            m_ring[static_cast<usize>(slot) * kChannels + 1u] =
                static_cast<f32>(interleaved_stereo[static_cast<usize>(i) * 2u + 1u]) * kInvS16;
        }
        if (count > 0u) m_write_pos.store(w + count, std::memory_order_release);
        return count;
    }

    u32 PushFloat(const f32* interleaved_stereo, u32 frames) noexcept {
        if (interleaved_stereo == nullptr || frames == 0u) return 0u;
        const u32 w = m_write_pos.load(std::memory_order_relaxed);
        const u32 r = m_read_pos.load(std::memory_order_acquire);
        const u32 free_frames = kRingFrames - (w - r);
        const u32 count = std::min(frames, free_frames);
        if (count < frames) {
            m_overflows.fetch_add(1u, std::memory_order_relaxed);
            m_dropped_frames.fetch_add(frames - count, std::memory_order_relaxed);
        }
        if (count == 0u) return 0u;
        const u32 first_idx = w & kRingMask;
        const u32 first_chunk = std::min(count, kRingFrames - first_idx);
        std::memcpy(&m_ring[static_cast<usize>(first_idx) * kChannels], interleaved_stereo,
                    static_cast<usize>(first_chunk) * kChannels * sizeof(f32));
        const u32 second_chunk = count - first_chunk;
        if (second_chunk > 0u) {
            std::memcpy(m_ring.data(), interleaved_stereo + static_cast<usize>(first_chunk) * kChannels,
                        static_cast<usize>(second_chunk) * kChannels * sizeof(f32));
        }
        m_write_pos.store(w + count, std::memory_order_release);
        return count;
    }

    void Pull(f32* out_interleaved, u32 out_frames, bool paused = false, bool muted = false,
              f32 target_gain = 1.0f) noexcept {
        if (out_interleaved == nullptr || out_frames == 0u) return;
        SyncRatesRt();

        const u32 w = m_write_pos.load(std::memory_order_acquire);
        u32 r = m_read_pos.load(std::memory_order_relaxed);
        u32 avail = w - r;

        const bool silenced = paused || muted;
        const f32 effective_gain = silenced ? 0.0f : std::max(0.0f, target_gain);

        // Smooth bounded overflow recovery: fade out, jump to target fill, fade back in (zero step click).
        if (m_drc_enabled && !m_recovering_overflow && avail > kRingFrames - kOverflowRecoveryHeadroom) {
            m_recovering_overflow = true;
            m_ramp.SetTarget(0.0f);
        }
        if (m_recovering_overflow) {
            if (!m_ramp.IsRamping() && m_ramp.CurrentGain() <= 1e-6f) {
                const u32 desired_avail = std::min(avail, m_target_fill);
                r = w - desired_avail;
                m_read_pos.store(r, std::memory_order_release);
                avail = desired_avail;
                m_hist_loaded = 0u;
                m_frac = 0.0;
                m_ema_avail = static_cast<f64>(avail);
                m_integral = 0.0;
                m_smoothed_skew = 0.0;
                m_recovering_overflow = false;
                m_ramp.TriggerFadeIn(effective_gain);
            }
        }

        if (!m_primed) {
            const u32 prime_need = m_drc_enabled ? m_target_fill : kMinPrimeFrames;
            if (silenced || avail < prime_need) {
                m_ramp.RenderUnderrunInterleaved(out_interleaved, out_frames, kChannels);
                return;
            }
            PrimeHistory(w, r);
            avail = w - r;
            m_primed = true;
            m_ema_avail = static_cast<f64>(avail);
            m_ramp.TriggerFadeIn(effective_gain);
        } else if (!m_recovering_overflow) {
            m_ramp.SetTarget(effective_gain);
        }

        if (silenced && !m_ramp.IsRamping() && m_ramp.CurrentGain() <= 1e-6f) {
            std::memset(out_interleaved, 0, static_cast<usize>(out_frames) * kChannels * sizeof(f32));
            return;
        }

        const f64 step = ComputeStepRt(avail, out_frames);
        for (u32 i = 0u; i < out_frames; ++i) {
            while (m_frac >= 1.0) {
                if (r == w) {
                    m_read_pos.store(r, std::memory_order_release);
                    m_underruns.fetch_add(1u, std::memory_order_relaxed);
                    m_primed = false;
                    m_hist_loaded = 0u;
                    m_frac = 0.0;
                    m_ramp.BeginUnderrunDecay();
                    m_ramp.RenderUnderrunInterleaved(out_interleaved + static_cast<usize>(i) * kChannels,
                                                     out_frames - i, kChannels);
                    return;
                }
                ShiftHistory(ReadRingFrame(r));
                ++r;
                m_frac -= 1.0;
            }

            const f32 t = static_cast<f32>(m_frac);
            f32 l = CubicHermite(m_hist[0][0], m_hist[1][0], m_hist[2][0], m_hist[3][0], t);
            f32 rv = CubicHermite(m_hist[0][1], m_hist[1][1], m_hist[2][1], m_hist[3][1], t);
            m_ramp.ProcessStereoFrame(l, rv);
            out_interleaved[static_cast<usize>(i) * kChannels] = l;
            out_interleaved[static_cast<usize>(i) * kChannels + 1u] = rv;
            m_frac += step;
        }
        m_read_pos.store(r, std::memory_order_release);
    }

    [[nodiscard]] u32 FillFrames() const noexcept {
        const u32 w = m_write_pos.load(std::memory_order_acquire);
        const u32 r = m_read_pos.load(std::memory_order_acquire);
        return std::min(w - r, kRingFrames);
    }

    [[nodiscard]] u32 FreeFrames() const noexcept { return kRingFrames - FillFrames(); }

    [[nodiscard]] u32 AvailableOutputFrames() const noexcept {
        const u32 fill = FillFrames();
        const u32 src = SourceSampleRate();
        const u32 dst = OutputSampleRate();
        if (src == 0u || dst == 0u) return 0u;
        const u32 usable = m_primed ? fill : (fill >= kMinPrimeFrames ? fill - kMinPrimeFrames : 0u);
        return static_cast<u32>(std::floor(static_cast<f64>(usable) * static_cast<f64>(dst) / static_cast<f64>(src)));
    }

    [[nodiscard]] u32 TargetFillFrames() const noexcept { return m_target_fill; }
    [[nodiscard]] u32 SourceSampleRate() const noexcept { return m_source_rate_hz.load(std::memory_order_acquire); }
    [[nodiscard]] u32 OutputSampleRate() const noexcept { return m_output_rate_hz.load(std::memory_order_acquire); }
    [[nodiscard]] f32 LastDrcRatio() const noexcept { return m_last_drc_ratio.load(std::memory_order_relaxed); }
    [[nodiscard]] u64 UnderrunCount() const noexcept { return m_underruns.load(std::memory_order_relaxed); }
    [[nodiscard]] u64 OverflowCount() const noexcept { return m_overflows.load(std::memory_order_relaxed); }
    [[nodiscard]] u64 DroppedFrames() const noexcept { return m_dropped_frames.load(std::memory_order_relaxed); }
    [[nodiscard]] bool IsPrimed() const noexcept { return m_primed; }

private:
    using Frame = std::array<f32, kChannels>;

    [[nodiscard]] static u32 ComputeTargetFill(u32 source_rate_hz, f32 target_latency_ms) noexcept {
        if (target_latency_ms <= 0.0f) return kMinPrimeFrames;
        const f64 desired = std::round(static_cast<f64>(source_rate_hz) * static_cast<f64>(target_latency_ms) * 0.001);
        return static_cast<u32>(std::clamp(desired, 512.0, static_cast<f64>(kRingFrames / 2u)));
    }

    [[nodiscard]] static f32 CubicHermite(f32 y0, f32 y1, f32 y2, f32 y3, f32 t) noexcept {
        const f32 c0 = y1;
        const f32 c1 = 0.5f * (y2 - y0);
        const f32 c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const f32 c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + c0;
    }

    [[nodiscard]] Frame ReadRingFrame(u32 pos) const noexcept {
        const usize base = static_cast<usize>(pos & kRingMask) * kChannels;
        return {m_ring[base], m_ring[base + 1u]};
    }

    void ShiftHistory(Frame next) noexcept {
        m_hist[0] = m_hist[1];
        m_hist[1] = m_hist[2];
        m_hist[2] = m_hist[3];
        m_hist[3] = next;
    }

    void PrimeHistory(u32 w, u32& r) noexcept {
        const Frame first = (r != w) ? ReadRingFrame(r) : Frame{0.0f, 0.0f};
        m_hist[0] = first;
        m_hist[1] = first;
        m_hist[2] = first;
        m_hist[3] = first;
        for (u32 k = 0u; k < 3u && r != w; ++k) {
            ShiftHistory(ReadRingFrame(r));
            ++r;
        }
        m_hist_loaded = 4u;
        m_frac = 0.0;
    }

    void SyncRatesRt() noexcept {
        const u32 src = m_source_rate_hz.load(std::memory_order_acquire);
        const u32 dst = m_output_rate_hz.load(std::memory_order_acquire);
        if (src != m_active_source_rate) {
            m_active_source_rate = src;
            m_target_fill = ComputeTargetFill(src, m_target_latency_ms.load(std::memory_order_relaxed));
        }
        if (dst != m_active_output_rate) {
            m_active_output_rate = dst;
            m_ramp.Configure(dst, m_ramp_ms);
        }
    }

    [[nodiscard]] f64 ComputeStepRt(u32 avail, u32 out_frames) noexcept {
        const f64 base_step = static_cast<f64>(m_active_source_rate) / static_cast<f64>(m_active_output_rate);
        if (!m_drc_enabled || m_target_fill == 0u) {
            m_last_drc_ratio.store(1.0f, std::memory_order_relaxed);
            return base_step;
        }
        const f64 dt = static_cast<f64>(out_frames) / static_cast<f64>(std::max<u32>(m_active_output_rate, 1u));
        const f64 alpha = 1.0 - std::exp(-dt / kDrcEmaTauSec);
        m_ema_avail += alpha * (static_cast<f64>(avail) - m_ema_avail);

        const f64 err = (m_ema_avail - static_cast<f64>(m_target_fill)) / static_cast<f64>(m_target_fill);
        m_integral = std::clamp(m_integral + err * kDrcKi * dt, -kMaxDrcSkew, kMaxDrcSkew);
        const f64 desired_skew = std::clamp(kDrcKp * err + m_integral, -kMaxDrcSkew, kMaxDrcSkew);
        const f64 max_delta = kDrcSlewPerSec * dt;
        m_smoothed_skew = std::clamp(desired_skew, m_smoothed_skew - max_delta, m_smoothed_skew + max_delta);
        const f64 drc_ratio = 1.0 + m_smoothed_skew;
        m_last_drc_ratio.store(static_cast<f32>(drc_ratio), std::memory_order_relaxed);
        return base_step * drc_ratio;
    }

    alignas(kCacheLineBytes) std::atomic<u32> m_write_pos{0u};
    alignas(kCacheLineBytes) std::atomic<u32> m_read_pos{0u};

    std::atomic<u32> m_source_rate_hz{kDefaultSampleRateHz};
    std::atomic<u32> m_output_rate_hz{kDefaultSampleRateHz};
    std::atomic<f32> m_target_latency_ms{kDefaultTargetLatencyMs};
    std::atomic<f32> m_last_drc_ratio{1.0f};
    std::atomic<u64> m_underruns{0u};
    std::atomic<u64> m_overflows{0u};
    std::atomic<u64> m_dropped_frames{0u};

    std::array<f32, static_cast<usize>(kRingFrames) * kChannels> m_ring{};
    std::array<Frame, 4u> m_hist{};
    CosineRampEnvelope m_ramp{};
    u32 m_active_source_rate = kDefaultSampleRateHz;
    u32 m_active_output_rate = kDefaultSampleRateHz;
    u32 m_target_fill = 2640u;
    f32 m_ramp_ms = kDefaultClickFreeRampMs;
    u32 m_hist_loaded = 0u;
    f64 m_frac = 0.0;
    f64 m_ema_avail = 2640.0;
    f64 m_integral = 0.0;
    f64 m_smoothed_skew = 0.0;
    bool m_drc_enabled = true;
    bool m_primed = false;
    bool m_recovering_overflow = false;
};

} // namespace core::audio
