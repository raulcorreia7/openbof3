#include "spu/resampler.h"

#include "compat_platform.hpp"
#include "kernel/vsync.h"
#include "spu/spu_internal.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86) || defined(__SSE2__)
  #include <immintrin.h>
#elif defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
  #include <arm_neon.h>
#endif

namespace psx {
namespace {
constexpr u32 kDefaultDevFrames = 512U;
constexpr int kMinLatencyTargetMs = 5;
constexpr int kMaxLatencyTargetMs = 250;
constexpr auto kPalVBlankFrames = static_cast<u32>(
    psx::compat::CeilDiv(static_cast<u64>(AudioRingResampler::kSourceRate) * kPalRateDen, kPalRateNum));
constexpr u32 kMaxSafeTargetFill = AudioRingResampler::kRingFrames - AudioRingResampler::kHighWaterHeadroom - 1U;
constexpr u32 kSafetyFillFrames = 128U;
constexpr u32 kTargetChangeSlackFrames = 96U;
constexpr usize kDecimOutChunkFrames = 128U;

constexpr double kRateDeadbandFrames = 160.0;
constexpr double kMaxRateSkew = 0.005;
constexpr double kMaxSkewDeltaPerSecond = 0.002;
constexpr double kDriftEmaTauSeconds = 1.5;
constexpr double kCalibrationSeconds = 0.4;
constexpr double kCalibrationTauSeconds = 0.1;
constexpr double kPiKp = 0.03;
constexpr double kKaiserResampleBeta = 9.5;
constexpr double kKaiserDecimBeta = 8.0;
constexpr double kPi = std::numbers::pi;
constexpr double kTwo = 2.0;
constexpr double kResamplerHalf = 0.5;
constexpr double kMinCallbackSeconds = 1e-4;
constexpr u32 kMinCalibrationCallbacks = 4U;
constexpr u32 kMaxCalibrationCallbacks = 64U;
constexpr double kStretchRatioEpsilon = AudioRingResampler::kTimeStretchRatioEpsilon;
constexpr double kStretchMinFactor = 1.0001;
constexpr double kStretchMinTargetEnergy = 1.0;
constexpr double kStretchOffsetBias = 1e-6;
constexpr double kStretchMinConfidence = 0.2;
constexpr i32 kStretchCoarseStride = 4;
constexpr double kStretchDefaultScore = -2.0;
constexpr double kEnergyDenominatorEpsilon = 1.0;

static_assert(std::atomic<u32>::is_always_lock_free, "audio callback requires lock-free uint32 atomics");
static_assert(std::atomic<float>::is_always_lock_free, "audio callback requires lock-free float atomics");

constexpr float kGainStep = 1.0F / static_cast<float>(AudioRingResampler::kFadeFrames);
constexpr float kSample16Scale = 32768.0F;
constexpr float kInvSample16Scale = 1.0F / 32768.0F;
constexpr float kMsPerSecondF = 1000.0F;
constexpr float kPercentScale = 100.0F;

double KaiserWindow(double x, double beta, double i0_beta) noexcept {
    if (std::fabs(x) >= 1.0) {
        return 0.0;
    }
    const double inner = 1.0 - (x * x);
    return detail::BesselI0(beta * std::sqrt(std::max(0.0, inner))) / i0_beta;
}

void WriteStereoFrame(i16* dst, const std::array<float, 2>& frame, bool float_mode) {
    const float scale = float_mode ? kSample16Scale : 1.0F;
    dst[0] = detail::FloatToS16(frame[0] * scale);
    dst[1] = detail::FloatToS16(frame[1] * scale);
}

void WriteStereoFrame(float* dst, const std::array<float, 2>& frame, bool float_mode) {
    const float scale = float_mode ? 1.0F : kInvSample16Scale;
    // Keep FIR overshoot for Studio mastering. Hardware clamps at the sink.
    dst[0] = frame[0] * scale;
    dst[1] = frame[1] * scale;
}

using ResampleFirDotFn = std::array<float, 2> (*)(const float* samples, const float* c0, const float* c1, float a,
                                                  usize taps) noexcept;

std::array<float, 2> ResampleFirDotScalar(const float* samples, const float* c0, const float* c1, float a,
                                          usize taps) noexcept {
    float left = 0.0F;
    float right = 0.0F;
    for (usize j = 0U; j < taps; ++j) {
        const float c = c0[j] + ((c1[j] - c0[j]) * a);
        left += samples[j * 2U] * c;
        right += samples[(j * 2U) + 1U] * c;
    }
    return {left, right};
}

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86) || defined(__SSE2__)
  #if defined(__GNUC__) || defined(__clang__)
__attribute__((target("sse2")))
  #endif
std::array<float, 2> ResampleFirDotSse2(const float* samples, const float* c0, const float* c1, float a,
                                        usize taps) noexcept {
    constexpr usize kSse2TapStep = 4U;
    constexpr usize kSimdLaneCount = 4U;
    constexpr usize kRightOddLane = 3U;
    const __m128 va = _mm_set1_ps(a);
    __m128 acc = _mm_setzero_ps();
    usize j = 0U;
    for (; j + kSse2TapStep <= taps; j += kSse2TapStep) {
        const __m128 vc0 = _mm_loadu_ps(c0 + j);
        const __m128 vc1 = _mm_loadu_ps(c1 + j);
        const __m128 vc = _mm_add_ps(vc0, _mm_mul_ps(_mm_sub_ps(vc1, vc0), va));
        const __m128 vc_lo = _mm_unpacklo_ps(vc, vc);
        const __m128 vc_hi = _mm_unpackhi_ps(vc, vc);
        const __m128 s_lo = _mm_loadu_ps(samples + (j * 2U));
        const __m128 s_hi = _mm_loadu_ps(samples + (j * 2U) + kSimdLaneCount);
        acc = _mm_add_ps(acc, _mm_mul_ps(s_lo, vc_lo));
        acc = _mm_add_ps(acc, _mm_mul_ps(s_hi, vc_hi));
    }
    std::array<float, kSimdLaneCount> tmp{};
    _mm_storeu_ps(tmp.data(), acc);
    float left = tmp[0] + tmp[2];
    float right = tmp[1] + tmp[kRightOddLane];
    for (; j < taps; ++j) {
        const float c = c0[j] + ((c1[j] - c0[j]) * a);
        left += samples[j * 2U] * c;
        right += samples[(j * 2U) + 1U] * c;
    }
    return {left, right};
}

  #if defined(__GNUC__) || defined(__clang__)
__attribute__((target("avx2,fma")))
  #endif
std::array<float, 2> ResampleFirDotAvx2Fma(const float* samples, const float* c0, const float* c1, float a,
                                           usize taps) noexcept {
    constexpr usize kAvx2TapStep = 8U;
    constexpr usize kSimdLaneCount = 4U;
    constexpr usize kRightOddLane = 3U;
    const __m256 va = _mm256_set1_ps(a);
    __m256 acc0 = _mm256_setzero_ps();
    __m256 acc1 = _mm256_setzero_ps();
    usize j = 0U;
    for (; j + kAvx2TapStep <= taps; j += kAvx2TapStep) {
        const __m256 vc0 = _mm256_loadu_ps(c0 + j);
        const __m256 vc1 = _mm256_loadu_ps(c1 + j);
        const __m256 vc = _mm256_fmadd_ps(_mm256_sub_ps(vc1, vc0), va, vc0);
        const __m256 vc_lo = _mm256_unpacklo_ps(vc, vc);
        const __m256 vc_hi = _mm256_unpackhi_ps(vc, vc);
        const __m256 vc_03 = _mm256_permute2f128_ps(vc_lo, vc_hi, 0x20);
        const __m256 vc_47 = _mm256_permute2f128_ps(vc_lo, vc_hi, 0x31);
        const __m256 s03 = _mm256_loadu_ps(samples + (j * 2U));
        const __m256 s47 = _mm256_loadu_ps(samples + (j * 2U) + kAvx2TapStep);
        acc0 = _mm256_fmadd_ps(s03, vc_03, acc0);
        acc1 = _mm256_fmadd_ps(s47, vc_47, acc1);
    }
    const __m256 sum = _mm256_add_ps(acc0, acc1);
    const __m128 v128 = _mm_add_ps(_mm256_castps256_ps128(sum), _mm256_extractf128_ps(sum, 1));
    std::array<float, kSimdLaneCount> tmp{};
    _mm_storeu_ps(tmp.data(), v128);
    float left = tmp[0] + tmp[2];
    float right = tmp[1] + tmp[kRightOddLane];
    for (; j < taps; ++j) {
        const float c = c0[j] + ((c1[j] - c0[j]) * a);
        left += samples[j * 2U] * c;
        right += samples[(j * 2U) + 1U] * c;
    }
    return {left, right};
}
#endif

#if defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
std::array<float, 2> ResampleFirDotNeon(const float* samples, const float* c0, const float* c1, float a,
                                        usize taps) noexcept {
    const float32x4_t va = vdupq_n_f32(a);
    float32x4_t acc_l = vdupq_n_f32(0.0F);
    float32x4_t acc_r = vdupq_n_f32(0.0F);
    usize j = 0U;
    for (; j + 4U <= taps; j += 4U) {
        const float32x4_t vc0 = vld1q_f32(c0 + j);
        const float32x4_t vc1 = vld1q_f32(c1 + j);
        const float32x4_t vc = vmlaq_f32(vc0, vsubq_f32(vc1, vc0), va);
        const float32x4x2_t s = vld2q_f32(samples + (j * 2U));
        acc_l = vmlaq_f32(acc_l, s.val[0], vc);
        acc_r = vmlaq_f32(acc_r, s.val[1], vc);
    }
    const float32x2_t sum_l2 = vadd_f32(vget_low_f32(acc_l), vget_high_f32(acc_l));
    const float32x2_t sum_r2 = vadd_f32(vget_low_f32(acc_r), vget_high_f32(acc_r));
    float left = vget_lane_f32(vpadd_f32(sum_l2, sum_l2), 0);
    float right = vget_lane_f32(vpadd_f32(sum_r2, sum_r2), 0);
    for (; j < taps; ++j) {
        const float c = c0[j] + ((c1[j] - c0[j]) * a);
        left += samples[j * 2U] * c;
        right += samples[(j * 2U) + 1U] * c;
    }
    return {left, right};
}
#endif

struct ResampleSimdKernels {
    ResampleFirDotFn fir_dot = &ResampleFirDotScalar;
};

constexpr std::array<ResampleSimdKernels, psx::compat::kSimdIsaCount> kResampleSimdTable = {{
    {&ResampleFirDotScalar},
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86) || defined(__SSE2__)
    {&ResampleFirDotSse2},
    {&ResampleFirDotSse2},
    {&ResampleFirDotSse2},
    {&ResampleFirDotAvx2Fma},
#else
    {&ResampleFirDotScalar},
    {&ResampleFirDotScalar},
    {&ResampleFirDotScalar},
    {&ResampleFirDotScalar},
#endif
#if defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
    {&ResampleFirDotNeon},
#else
    {&ResampleFirDotScalar},
#endif
}};

} // namespace

void AudioRingResampler::Configure(u32 dev_freq, u32 dev_frames) {
    m_dev_freq = (dev_freq > 0U) ? dev_freq : kSourceRate;
    m_dev_frames = (dev_frames > 0U) ? dev_frames : kDefaultDevFrames;
    m_base_step = static_cast<double>(kSourceRate) / static_cast<double>(m_dev_freq);
    m_callback_seconds = static_cast<double>(m_dev_frames) / static_cast<double>(m_dev_freq);
    m_ema_alpha = 1.0 - std::exp(-m_callback_seconds / kDriftEmaTauSeconds);
    m_hardware_period_ms = (static_cast<float>(m_dev_frames) * kMsPerSecondF) / static_cast<float>(m_dev_freq);

    const double cutoff = m_dev_freq >= kSourceRate
                              ? 0.5
                              : (0.5 * (static_cast<double>(m_dev_freq) / static_cast<double>(kSourceRate)) * 0.94);
    BuildResampleFilter(cutoff);

    const auto period_at_source_rate =
        static_cast<u32>(psx::compat::CeilDiv(static_cast<u64>(m_dev_frames) * kSourceRate, m_dev_freq));
    const auto min_safe =
        static_cast<u32>(psx::compat::Clamp<u64>(static_cast<u64>(period_at_source_rate) + kPalVBlankFrames +
                                                     static_cast<u32>(kRateDeadbandFrames) + kSafetyFillFrames,
                                                 1U, static_cast<u64>(kMaxSafeTargetFill)));
    m_min_safe_fill = min_safe;
    const auto target = static_cast<u32>(psx::compat::Clamp<u64>(
        [&]() {
            const double ring_ms =
                std::max(0.0, static_cast<double>(m_requested_latency_ms) - static_cast<double>(m_hardware_period_ms));
            const auto desired = static_cast<u64>((ring_ms * static_cast<double>(kSourceRate)) / 1000.0);
            return std::max<u64>(desired, m_min_safe_fill);
        }(),
        m_min_safe_fill, static_cast<u64>(kMaxSafeTargetFill)));
    m_target_fill.store(target, std::memory_order_relaxed);
    m_target_epoch.fetch_add(1U, std::memory_order_release);
    ResetBufferState(target);
}

void AudioRingResampler::ResetEpochAtomics() noexcept {
    m_write_pos.store(0U, std::memory_order_relaxed);
    m_read_pos.store(0U, std::memory_order_relaxed);
    m_ramp_epoch.store(0U, std::memory_order_relaxed);
    m_seen_ramp_epoch = 0U;
    m_refill_epoch.store(0U, std::memory_order_relaxed);
    m_seen_refill_epoch = 0U;
    m_flush_epoch.store(0U, std::memory_order_relaxed);
    m_flush_target.store(0U, std::memory_order_relaxed);
    m_seen_flush_epoch = 0U;
    m_disc_write.store(0U, std::memory_order_relaxed);
    m_disc_read.store(0U, std::memory_order_relaxed);
    for (auto& slot : m_disc_pos) {
        slot.store(0U, std::memory_order_relaxed);
    }
    m_last_drc_ratio.store(1.0F, std::memory_order_relaxed);
    m_underrun_count.store(0U, std::memory_order_relaxed);
    m_overflow_count.store(0U, std::memory_order_relaxed);
    m_dropped_frames.store(0U, std::memory_order_relaxed);
    m_recovery_pending = false;
    m_seen_recovery_epoch = m_recovery_epoch.load(std::memory_order_relaxed);
    m_seen_target_epoch = m_target_epoch.load(std::memory_order_relaxed);
}

void AudioRingResampler::ResetFilterAndRateState(u32 target) noexcept {
    m_hist = {};
    m_primed = false;
    m_has_played = false;
    m_in_underrun = true;
    m_pos = 0U;
    m_frac = 0.0;
    m_ema_avail = static_cast<double>(target);
    m_center_fill = static_cast<double>(target);
    m_cal_ema = static_cast<double>(target);
    m_center_valid = false;
    m_cal_ema_valid = false;
    m_calibration_remaining = 0U;
    m_smoothed_skew = 0.0;
    m_cur_gain = 0.0F;
    m_last_sample = {};
    m_fade_anchor = {};
    m_fade_out_rem = 0U;
    m_fade_in_rem = 0U;
    m_pending_disc_head = 0U;
    m_pending_disc_count = 0U;
    m_boundary_active = false;
    m_boundary_pos = 0U;
    m_boundary_fade_in_rem = 0U;
    m_input_mode = InputMode::None;
    m_input_factor = 0U;
    m_input_ratio = 0.0;
}

void AudioRingResampler::InitStretchWindow() noexcept {
    for (u32 n = 0U; n < kStretchWindow; ++n) {
        const double angle = (2.0 * kPi * static_cast<double>(n)) / static_cast<double>(kStretchWindow);
        m_stretch_hann[n] = static_cast<float>(kResamplerHalf - (kResamplerHalf * std::cos(angle)));
    }
    m_decim_coeff.fill(0.0F);
    std::ranges::fill(m_decim_hist, IntFrame{});
}

void AudioRingResampler::ResetBufferState(u32 target) {
    m_callback_frames_remaining = 0U;
    m_last_reserved_frames = m_dev_frames;
    m_callback_step = m_base_step;
    m_callback_step_valid = false;
    ResetEpochAtomics();
    std::ranges::fill(m_ring, 0);
    std::ranges::fill(m_float_ring, 0.0F);
    m_float_mode.store(false, std::memory_order_relaxed);
    ResetFilterAndRateState(target);
    ResetDecimator();
    ResetStretchState();
    InitStretchWindow();
}

void AudioRingResampler::ResetDecimator() noexcept {
    m_decim_half = 0U;
    m_decim_received = 0U;
    m_decim_center = 0U;
    std::ranges::fill(m_decim_hist, IntFrame{});
    m_pitch_center = 0.0;
    m_pitch_cached_factor = 0.0;
    m_pitch_half = 0U;
    m_pitch_taps = 0U;
}

void AudioRingResampler::ResetStretchState() noexcept {
    std::ranges::fill(m_stretch_tail, Frame{});
    std::ranges::fill(m_stretch_match, IntFrame{});
    m_stretch_received = 0U;
    m_stretch_center = 0.0;
    m_stretch_have_match = false;
}

void AudioRingResampler::StartCalibration() noexcept {
    m_center_valid = false;
    m_cal_ema_valid = false;
    m_calibration_remaining = static_cast<u32>(psx::compat::Clamp<u64>(
        static_cast<u64>(std::ceil(kCalibrationSeconds / std::max(kMinCallbackSeconds, m_callback_seconds))),
        kMinCalibrationCallbacks, kMaxCalibrationCallbacks));
}

void AudioRingResampler::BuildResampleFilter(double cutoff) noexcept {
    constexpr usize kTaps = kResampleTaps;
    constexpr usize kHalfTaps = kResampleHalf;
    constexpr u32 kPhases = kResamplePhaseCount;
    const double i0_beta = detail::BesselI0(kKaiserResampleBeta);
    std::array<double, kTaps> taps{};
    for (u32 q = 0; q <= kPhases; ++q) {
        const double t = static_cast<double>(q) / static_cast<double>(kPhases);
        double sum = 0.0;
        for (usize j = 0U; j < kTaps; ++j) {
            const double d = t + static_cast<double>(kHalfTaps - 1U) - static_cast<double>(j);
            const double u = d / static_cast<double>(kHalfTaps);
            double value = 0.0;
            if (std::fabs(u) < 1.0) {
                value = kTwo * cutoff * detail::Sinc(kTwo * cutoff * d) * KaiserWindow(u, kKaiserResampleBeta, i0_beta);
            }
            taps[j] = value;
            sum += value;
        }
        const double scale = sum > 1e-12 ? (1.0 / sum) : 1.0;
        for (usize j = 0U; j < kTaps; ++j) {
            m_coeff[(static_cast<usize>(q) * kTaps) + j] = static_cast<float>(taps[j] * scale);
        }
    }
}

void AudioRingResampler::BuildDecimFilter(u32 factor) noexcept {
    m_decim_coeff.fill(0.0F);
    const auto half = static_cast<usize>(m_decim_half);
    const usize first = kDecimMaxHalf - half;
    const double inv_factor = 1.0 / static_cast<double>(factor);
    const double i0_beta = detail::BesselI0(kKaiserDecimBeta);
    double sum = 0.0;
    for (usize t = 0U; t <= (2U * half); ++t) {
        const int d = static_cast<int>(t) - static_cast<int>(half);
        const double u = static_cast<double>(d) / static_cast<double>(half);
        double value = 0.0;
        if (std::fabs(u) < 1.0) {
            value = inv_factor * detail::Sinc(static_cast<double>(d) * inv_factor) *
                    KaiserWindow(u, kKaiserDecimBeta, i0_beta);
        }
        m_decim_coeff[first + t] = static_cast<float>(value);
        sum += value;
    }
    const double scale = sum > 1e-12 ? (1.0 / sum) : 1.0;
    for (usize t = 0U; t <= (2U * half); ++t) {
        auto& coeff = m_decim_coeff[first + t];
        coeff = static_cast<float>(static_cast<double>(coeff) * scale);
    }
}

void AudioRingResampler::SetLatencyTargetMs(int target_ms) {
    m_requested_latency_ms = psx::compat::Clamp(target_ms, kMinLatencyTargetMs, kMaxLatencyTargetMs);
    const double ring_ms =
        std::max(0.0, static_cast<double>(m_requested_latency_ms) - static_cast<double>(m_hardware_period_ms));
    const auto desired = static_cast<u64>((ring_ms * static_cast<double>(kSourceRate)) / 1000.0);
    const auto target = static_cast<u32>(psx::compat::Clamp<u64>(
        std::max<u64>(desired, m_min_safe_fill), m_min_safe_fill, static_cast<u64>(kMaxSafeTargetFill)));
    m_target_fill.store(target, std::memory_order_relaxed);
    m_target_epoch.fetch_add(1U, std::memory_order_release);
}

void AudioRingResampler::ArmSmoothRamp() {
    m_ramp_epoch.fetch_add(1U, std::memory_order_release);
}

void AudioRingResampler::Flush() {
    ResetDecimator();
    ResetStretchState();
    m_input_mode = InputMode::None;
    m_input_factor = 0U;
    m_input_ratio = 0.0;
    m_flush_target.store(m_write_pos.load(std::memory_order_relaxed), std::memory_order_relaxed);
    m_flush_epoch.fetch_add(1U, std::memory_order_release);
}

void AudioRingResampler::RequestRefill() {
    m_refill_epoch.fetch_add(1U, std::memory_order_release);
}

void AudioRingResampler::RequestRecovery() {
    m_recovery_epoch.fetch_add(1U, std::memory_order_release);
}

void AudioRingResampler::ReserveCallbackFrames(u32 frames) {
    m_callback_frames_remaining = frames;
    m_callback_step_valid = false;
    if (frames > 0U && frames != m_last_reserved_frames) {
        m_last_reserved_frames = frames;
        m_callback_seconds = static_cast<double>(frames) / static_cast<double>(m_dev_freq);
        m_ema_alpha = 1.0 - std::exp(-m_callback_seconds / kDriftEmaTauSeconds);
    }
}

u32 AudioRingResampler::FillFrames() const {
    const u32 w = m_write_pos.load(std::memory_order_acquire);
    const u32 r = m_read_pos.load(std::memory_order_acquire);
    return std::min(w - r, kRingFrames);
}

void AudioRingResampler::MarkDiscontinuity(u32 position) noexcept {
    const u32 wcount = m_disc_write.load(std::memory_order_relaxed);
    const u32 rcount = m_disc_read.load(std::memory_order_acquire);
    if ((wcount - rcount) >= kDiscontinuityQueue) {
        return;
    }
    m_disc_pos[wcount % kDiscontinuityQueue].store(position, std::memory_order_relaxed);
    m_disc_write.store(wcount + 1U, std::memory_order_release);
}

void AudioRingResampler::MarkInputMode(InputMode mode, u32 factor, double ratio) {
    if (m_input_mode == mode &&
        (mode == InputMode::TimeStretch ? std::fabs(m_input_ratio - ratio) < kStretchRatioEpsilon
                                        : m_input_factor == factor)) {
        return;
    }
    if (m_input_mode == InputMode::TimeStretch && mode == InputMode::TimeStretch) {
        // Speed changes keep WSOLA's overlap tail, match block and sample history.
        m_input_ratio = ratio;
        return;
    }
    if (m_input_mode != InputMode::None) {
        MarkDiscontinuity(m_write_pos.load(std::memory_order_relaxed));
    }
    m_input_mode = mode;
    m_input_factor = factor;
    m_input_ratio = ratio;
    ResetDecimator();
    ResetStretchState();
    if (mode == InputMode::PitchShift && factor > 1U) {
        m_decim_half = static_cast<u32>(kDecimHalfPerFactor) * factor;
        BuildDecimFilter(factor);
        m_decim_received = 0U;
        m_decim_center = static_cast<u64>(m_decim_half);
        std::ranges::fill(m_decim_hist, IntFrame{});
    }
}

template <typename Sample>
u32 AudioRingResampler::WriteRingImpl(const Sample* src, u32 frames, std::vector<Sample>& ring, bool float_mode) {
    if (src == nullptr || frames == 0U) {
        return 0U;
    }
    const u32 w = m_write_pos.load(std::memory_order_relaxed);
    const u32 r = m_read_pos.load(std::memory_order_acquire);
    const u32 free_frames = kRingFrames - (w - r);
    const u32 count = std::min(frames, free_frames);
    if (count < frames) {
        m_overflow_count.fetch_add(1U, std::memory_order_relaxed);
        m_dropped_frames.fetch_add(frames - count, std::memory_order_relaxed);
    }
    if (count == 0U) {
        return 0U;
    }
    constexpr usize kBytesPerFrame = kChannels * sizeof(Sample);
    const u32 first_idx = w & kRingMask;
    const u32 first_chunk = std::min(count, kRingFrames - first_idx);
    psx::compat::MemoryCopy(&ring[static_cast<usize>(first_idx) * kChannels], src,
                            static_cast<usize>(first_chunk) * kBytesPerFrame);
    const u32 second_chunk = count - first_chunk;
    if (second_chunk > 0U) {
        psx::compat::MemoryCopy(ring.data(), src + (static_cast<usize>(first_chunk) * kChannels),
                                static_cast<usize>(second_chunk) * kBytesPerFrame);
    }
    m_float_mode.store(float_mode, std::memory_order_release);
    m_write_pos.store(w + count, std::memory_order_release);
    return count;
}

u32 AudioRingResampler::WriteRing(const i16* src, u32 frames) {
    return WriteRingImpl(src, frames, m_ring, false);
}

u32 AudioRingResampler::WriteRingFloat(const float* src, u32 frames) {
    return WriteRingImpl(src, frames, m_float_ring, true);
}

u32 AudioRingResampler::Push(const i16* src, u32 frames) {
    if (src == nullptr || frames == 0U) {
        return 0U;
    }
    MarkInputMode(InputMode::Pcm, 1U);
    return WriteRing(src, frames);
}

u32 AudioRingResampler::PushFloat(const float* src, u32 frames) {
    if (src == nullptr || frames == 0U) {
        return 0U;
    }
    MarkInputMode(InputMode::Pcm, 1U);
    return WriteRingFloat(src, frames);
}

AudioRingResampler::IntFrame AudioRingResampler::ComputeDecimSample(u64 base, usize half_size,
                                                                    usize coeff_first) const noexcept {
    float sum_l = 0.0F;
    float sum_r = 0.0F;
    for (usize t = 0U; t <= (2U * half_size); ++t) {
        const IntFrame& frame = m_decim_hist[(base + static_cast<u64>(t)) & kDecimHistoryMask];
        const float coeff = m_decim_coeff[coeff_first + t];
        sum_l += static_cast<float>(frame[0]) * coeff;
        sum_r += static_cast<float>(frame[1]) * coeff;
    }
    return {detail::FloatToS16(sum_l), detail::FloatToS16(sum_r)};
}

u32 AudioRingResampler::PushDecimated(const i16* src, u32 frames, unsigned factor) {
    if (src == nullptr || frames == 0U) {
        return 0U;
    }
    if (factor <= 1U) {
        MarkInputMode(InputMode::Pcm, 1U);
        return WriteRing(src, frames);
    }
    factor = std::min<unsigned>(factor, kMaxDecimFactor);
    if (m_input_mode != InputMode::PitchShift || factor != m_input_factor) {
        MarkInputMode(InputMode::PitchShift, factor);
    }
    const u64 half = m_decim_half;
    const auto half_size = static_cast<usize>(half);
    const usize coeff_first = kDecimMaxHalf - half_size;
    const auto factor64 = static_cast<u64>(factor);
    std::array<i16, kDecimOutChunkFrames * kChannels> out{};
    u32 out_count = 0U;
    u32 accepted = 0U;
    for (u32 i = 0U; i < frames; ++i) {
        const usize pos = static_cast<usize>(i) * kChannels;
        m_decim_hist[m_decim_received & kDecimHistoryMask] = {src[pos], src[pos + 1U]};
        ++m_decim_received;
        while (m_decim_received > (m_decim_center + half)) {
            const IntFrame sample = ComputeDecimSample(m_decim_center - half, half_size, coeff_first);
            out[static_cast<usize>(out_count) * kChannels] = sample[0];
            out[(static_cast<usize>(out_count) * kChannels) + 1U] = sample[1];
            ++out_count;
            if (out_count == kDecimOutChunkFrames) {
                accepted += WriteRing(out.data(), out_count);
                out_count = 0U;
            }
            m_decim_center += factor64;
        }
    }
    return out_count > 0U ? accepted + WriteRing(out.data(), out_count) : accepted;
}

void AudioRingResampler::BuildPitchFilter(double factor) noexcept {
    constexpr double kPitchCutoffScale = 0.45;
    constexpr double kPitchHalfPerFactor = 8.0;
    constexpr u32 kMinPitchHalf = 16U;
    const double cutoff = kPitchCutoffScale / factor;
    const auto half =
        psx::compat::Clamp(static_cast<u32>(std::ceil(kPitchHalfPerFactor * factor)), kMinPitchHalf, kPitchMaxHalf);
    const u32 taps = (2U * half) + 1U;
    const double i0_beta = detail::BesselI0(kKaiserDecimBeta);
    const double inv_half = 1.0 / static_cast<double>(half + 1U);
    for (u32 q = 0U; q <= kPitchPhases; ++q) {
        const double t = static_cast<double>(q) / static_cast<double>(kPitchPhases);
        float* row = &m_pitch_coeff[static_cast<usize>(q) * kPitchMaxTaps];
        double sum = 0.0;
        for (u32 j = 0U; j < taps; ++j) {
            const double d = t + static_cast<double>(half) - static_cast<double>(j);
            const double u = d * inv_half;
            double value = 0.0;
            if (std::fabs(u) < 1.0) {
                value = kTwo * cutoff * detail::Sinc(kTwo * cutoff * d) * KaiserWindow(u, kKaiserDecimBeta, i0_beta);
            }
            row[j] = static_cast<float>(value);
            sum += value;
        }
        const double scale = sum > 1e-12 ? (1.0 / sum) : 1.0;
        for (u32 j = 0U; j < taps; ++j) {
            row[j] = static_cast<float>(static_cast<double>(row[j]) * scale);
        }
    }
    m_pitch_cached_factor = factor;
    m_pitch_half = half;
    m_pitch_taps = taps;
}

AudioRingResampler::IntFrame AudioRingResampler::ComputePitchSample(u64 center_i, double frac) const noexcept {
    const double phase = frac * static_cast<double>(kPitchPhases);
    const auto q = std::min(static_cast<u32>(phase), kPitchPhases - 1U);
    const auto a = static_cast<float>(phase - static_cast<double>(q));
    const float* c0 = &m_pitch_coeff[static_cast<usize>(q) * kPitchMaxTaps];
    const float* c1 = c0 + kPitchMaxTaps;
    const u64 base = center_i - static_cast<u64>(m_pitch_half);
    float sum_l = 0.0F;
    float sum_r = 0.0F;
    for (u32 j = 0U; j < m_pitch_taps; ++j) {
        const IntFrame& frame = m_decim_hist[(base + static_cast<u64>(j)) & kDecimHistoryMask];
        const float coeff = c0[j] + ((c1[j] - c0[j]) * a);
        sum_l += static_cast<float>(frame[0]) * coeff;
        sum_r += static_cast<float>(frame[1]) * coeff;
    }
    return {detail::FloatToS16(sum_l), detail::FloatToS16(sum_r)};
}

u32 AudioRingResampler::PushPitchShifted(const i16* src, u32 frames, double factor) {
    if (src == nullptr || frames == 0U) {
        return 0U;
    }
    if (factor <= 1.0 + kStretchRatioEpsilon) {
        MarkInputMode(InputMode::Pcm, 1U);
        return WriteRing(src, frames);
    }
    factor = std::min(factor, static_cast<double>(kMaxDecimFactor));
    if (m_input_mode != InputMode::PitchShift || m_input_factor != 0U) {
        MarkInputMode(InputMode::PitchShift, 0U);
    }
    const bool first_filter = (m_pitch_half == 0U);
    const double recalc_threshold = std::max(kPitchFactorRecalcThreshold, m_pitch_cached_factor * 0.05);
    if (first_filter || std::fabs(factor - m_pitch_cached_factor) > recalc_threshold) {
        BuildPitchFilter(factor);
        if (first_filter) {
            m_pitch_center = static_cast<double>(m_pitch_half);
        }
    }
    std::array<i16, kDecimOutChunkFrames * kChannels> out{};
    u32 out_count = 0U;
    u32 accepted = 0U;
    const auto half64 = static_cast<u64>(m_pitch_half);
    for (u32 i = 0U; i < frames; ++i) {
        const usize pos = static_cast<usize>(i) * kChannels;
        m_decim_hist[m_decim_received & kDecimHistoryMask] = {src[pos], src[pos + 1U]};
        ++m_decim_received;
        while (true) {
            const auto center_i = static_cast<u64>(std::floor(m_pitch_center));
            if (m_decim_received <= center_i + half64 + 1U) {
                break;
            }
            const double frac = m_pitch_center - static_cast<double>(center_i);
            const IntFrame sample = ComputePitchSample(center_i, frac);
            out[static_cast<usize>(out_count) * kChannels] = sample[0];
            out[(static_cast<usize>(out_count) * kChannels) + 1U] = sample[1];
            ++out_count;
            if (out_count == kDecimOutChunkFrames) {
                accepted += WriteRing(out.data(), out_count);
                out_count = 0U;
            }
            m_pitch_center += factor;
        }
    }
    return out_count > 0U ? accepted + WriteRing(out.data(), out_count) : accepted;
}

double AudioRingResampler::ComputeStretchTargetEnergy() const noexcept {
    double target_energy = 0.0;
    for (u32 j = 0U; j < kStretchHop; j += 2U) {
        const auto l = static_cast<double>(m_stretch_match[j][0]);
        const auto r = static_cast<double>(m_stretch_match[j][1]);
        target_energy += (l * l) + (r * r);
    }
    return target_energy;
}

double AudioRingResampler::ScoreStretchCandidate(i64 start, double target_energy) const noexcept {
    double dot = 0.0;
    double energy = 0.0;
    for (u32 j = 0U; j < kStretchHop; j += 2U) {
        const auto idx = static_cast<u64>(start + j);
        const IntFrame& c = m_stretch_ring[idx & (kStretchRingFrames - 1U)];
        const auto cl = static_cast<double>(c[0]);
        const auto cr = static_cast<double>(c[1]);
        dot += (static_cast<double>(m_stretch_match[j][0]) * cl) + (static_cast<double>(m_stretch_match[j][1]) * cr);
        energy += (cl * cl) + (cr * cr);
    }
    return dot / std::sqrt((energy * target_energy) + kEnergyDenominatorEpsilon);
}

i32 AudioRingResampler::FindStretchOffset(double target_energy) const noexcept {
    if (!m_stretch_have_match || target_energy <= kStretchMinTargetEnergy) {
        return 0;
    }
    const auto center = static_cast<i64>(std::llround(m_stretch_center));
    double best_score = kStretchDefaultScore;
    i32 best_offset = 0;
    const auto try_offset = [&](i32 offset) {
        const double candidate = ScoreStretchCandidate(center + offset, target_energy) -
                                 (kStretchOffsetBias * static_cast<double>(std::abs(offset)));
        if (candidate > best_score) {
            best_score = candidate;
            best_offset = offset;
        }
    };
    for (i32 offset = -kStretchSearch; offset <= kStretchSearch; offset += kStretchCoarseStride) {
        try_offset(offset);
    }
    const i32 coarse = best_offset;
    for (i32 offset = coarse - (kStretchCoarseStride - 1); offset <= coarse + (kStretchCoarseStride - 1); ++offset) {
        if (offset >= -kStretchSearch && offset <= kStretchSearch) {
            try_offset(offset);
        }
    }
    return best_score < kStretchMinConfidence ? 0 : best_offset;
}

void AudioRingResampler::EmitStretchHop(u64 start, i16* out) noexcept {
    for (u32 j = 0U; j < kStretchHop; ++j) {
        const IntFrame& c = m_stretch_ring[(start + j) & (kStretchRingFrames - 1U)];
        const float h = m_stretch_hann[j];
        out[static_cast<usize>(j) * kChannels] =
            detail::FloatToS16(m_stretch_tail[j][0] + (static_cast<float>(c[0]) * h));
        out[(static_cast<usize>(j) * kChannels) + 1U] =
            detail::FloatToS16(m_stretch_tail[j][1] + (static_cast<float>(c[1]) * h));
    }
    for (u32 j = 0U; j < kStretchHop; ++j) {
        const IntFrame& c = m_stretch_ring[(start + kStretchHop + j) & (kStretchRingFrames - 1U)];
        const float h = m_stretch_hann[kStretchHop + j];
        m_stretch_tail[j] = {static_cast<float>(c[0]) * h, static_cast<float>(c[1]) * h};
        m_stretch_match[j] = c;
    }
}

u32 AudioRingResampler::PushTimeStretched(const i16* src, u32 frames, double factor) {
    if (src == nullptr || frames == 0U) {
        return 0U;
    }
    factor = psx::compat::Clamp(factor, kStretchMinFactor, static_cast<double>(kMaxDecimFactor));
    if (m_input_mode != InputMode::TimeStretch || std::fabs(m_input_ratio - factor) >= kStretchRatioEpsilon) {
        MarkInputMode(InputMode::TimeStretch, 0U, factor);
    }
    const double hop = factor * static_cast<double>(kStretchHop);
    const auto need_ahead = static_cast<double>(kStretchSearch + kStretchWindow);
    std::array<i16, usize{kStretchHop} * kChannels> out{};
    u32 accepted = 0U;
    for (u32 i = 0U; i < frames; ++i) {
        const usize pos = static_cast<usize>(i) * kChannels;
        m_stretch_ring[m_stretch_received & (kStretchRingFrames - 1U)] = {src[pos], src[pos + 1U]};
        ++m_stretch_received;
        const bool ready = !m_stretch_have_match
                               ? (m_stretch_received >= kStretchWindow)
                               : (static_cast<double>(m_stretch_received) >= (m_stretch_center + need_ahead));
        if (!ready) {
            continue;
        }
        const i32 best_offset = FindStretchOffset(ComputeStretchTargetEnergy());
        const auto start =
            static_cast<u64>(std::max<i64>(0, static_cast<i64>(std::llround(m_stretch_center)) + best_offset));
        EmitStretchHop(start, out.data());
        accepted += WriteRing(out.data(), kStretchHop);
        m_stretch_have_match = true;
        m_stretch_center += hop;
    }
    return accepted;
}

void AudioRingResampler::EnterUnderrun(bool paused) {
    if (!m_in_underrun) {
        m_in_underrun = true;
        m_fade_anchor = m_last_sample;
        m_fade_out_rem = kFadeFrames;
        m_primed = false;
        m_frac = 0.0;
        if (!paused) {
            m_underrun_count.fetch_add(1U, std::memory_order_relaxed);
        }
    }
}

void AudioRingResampler::StartCrossfade() noexcept {
    m_fade_anchor = m_last_sample;
    m_fade_in_rem = kFadeFrames;
    m_fade_out_rem = 0U;
}

AudioRingResampler::Frame AudioRingResampler::NextUnderrunFrame(float target_gain) {
    if (m_fade_out_rem > 0U) {
        const float factor = static_cast<float>(m_fade_out_rem - 1U) / static_cast<float>(kFadeFrames);
        --m_fade_out_rem;
        return NextGainScaled(m_fade_anchor[0] * factor, m_fade_anchor[1] * factor, target_gain);
    }
    m_last_sample = {0.0F, 0.0F};
    return NextGainScaled(0.0F, 0.0F, target_gain);
}

AudioRingResampler::Frame AudioRingResampler::NextGainScaled(float left, float right, float target_gain) {
    if (m_cur_gain != target_gain) [[unlikely]] {
        m_cur_gain = psx::compat::MoveTowards(m_cur_gain, target_gain, kGainStep);
    }
    m_last_sample[0] = left;
    m_last_sample[1] = right;
    return {left * m_cur_gain, right * m_cur_gain};
}

AudioRingResampler::Frame AudioRingResampler::ReadRingFrame(u32 idx, bool float_mode) const noexcept {
    const usize ring_base = static_cast<usize>(idx & kRingMask) * kChannels;
    if (float_mode) {
        return {m_float_ring[ring_base], m_float_ring[ring_base + 1U]};
    }
    return {static_cast<float>(m_ring[ring_base]), static_cast<float>(m_ring[ring_base + 1U])};
}

void AudioRingResampler::PrimeFilter(u32 w, u32& r, bool float_mode) noexcept {
    (void)w;
    for (usize i = 0U; i < kResampleTaps; ++i) {
        const u32 idx = r + static_cast<u32>(i);
        const Frame sample = ReadRingFrame(idx, float_mode);
        const usize slot = idx & kResampleHistoryMask;
        m_hist[slot] = sample;
        if (slot < kResampleTaps) {
            m_hist[slot + kResampleHistory] = sample;
        }
    }
    r += static_cast<u32>(kResampleTaps);
    m_pos = r - static_cast<u32>(kResampleHalf + 1U);
    m_frac = 0.0;
    m_primed = true;
}

AudioRingResampler::Frame AudioRingResampler::ComputeResampled(u32 pos, double frac,
                                                               ResampleFirDotFn fir_dot) const noexcept {
    const double phase = frac * static_cast<double>(kResamplePhaseCount);
    const auto q = std::min(static_cast<u32>(phase), kResamplePhaseCount - 1U);
    const auto a = static_cast<float>(phase - static_cast<double>(q));
    const float* c0 = &m_coeff[static_cast<usize>(q) * kResampleTaps];
    const float* c1 = c0 + kResampleTaps;
    const u32 base = (pos - static_cast<u32>(kResampleHalf - 1U)) & kResampleHistoryMask;
    return fir_dot(m_hist[base].data(), c0, c1, a, kResampleTaps);
}

void AudioRingResampler::LoadDiscontinuities() noexcept {
    const u32 wcount = m_disc_write.load(std::memory_order_acquire);
    u32 rcount = m_disc_read.load(std::memory_order_relaxed);
    while (rcount != wcount) {
        const u32 pos = m_disc_pos[rcount % kDiscontinuityQueue].load(std::memory_order_relaxed);
        if (m_pending_disc_count < kDiscontinuityQueue) {
            const usize slot = (m_pending_disc_head + m_pending_disc_count) % kDiscontinuityQueue;
            m_pending_disc[slot] = pos;
            ++m_pending_disc_count;
        }
        ++rcount;
    }
    m_disc_read.store(rcount, std::memory_order_release);
}

void AudioRingResampler::AdvanceBoundaryQueue(u32 pos, double frac) noexcept {
    while (!m_boundary_active && m_pending_disc_count > 0U) {
        const u32 candidate = m_pending_disc[m_pending_disc_head];
        m_pending_disc_head = (m_pending_disc_head + 1U) % kDiscontinuityQueue;
        --m_pending_disc_count;
        const double distance = static_cast<double>(static_cast<i32>(candidate - pos)) - frac;
        if (distance > 0.0) {
            m_boundary_active = true;
            m_boundary_pos = candidate;
        }
    }
}

double AudioRingResampler::ApplyBoundaryFadeIn(double gain) noexcept {
    if (m_boundary_fade_in_rem > 0U) {
        const float a = static_cast<float>(kFadeFrames - m_boundary_fade_in_rem + 1U) / static_cast<float>(kFadeFrames);
        gain *= static_cast<double>(a);
        --m_boundary_fade_in_rem;
    }
    return gain;
}

float AudioRingResampler::BoundaryGain(u32 pos, double frac, double step) noexcept {
    double gain = 1.0;
    for (;;) {
        AdvanceBoundaryQueue(pos, frac);
        if (!m_boundary_active) {
            break;
        }
        const double distance = static_cast<double>(static_cast<i32>(m_boundary_pos - pos)) - frac;
        if (distance <= 0.0) {
            m_boundary_active = false;
            m_boundary_fade_in_rem = kFadeFrames;
            continue;
        }
        const double span = std::max(1e-9, step * static_cast<double>(kFadeFrames));
        if (distance < span) {
            gain *= distance / span;
        }
        break;
    }
    return static_cast<float>(psx::compat::Clamp(ApplyBoundaryFadeIn(gain), 0.0, 1.0));
}

void AudioRingResampler::ResetRateServo() noexcept {
    m_ema_avail = static_cast<double>(m_target_fill.load(std::memory_order_relaxed));
    m_center_valid = false;
    m_cal_ema_valid = false;
    m_calibration_remaining = 0U;
    m_smoothed_skew = 0.0;
    m_last_drc_ratio.store(1.0F, std::memory_order_relaxed);
}

double AudioRingResampler::UpdateRateCalibration(u32 avail) noexcept {
    const double fast_alpha =
        1.0 - std::exp(-std::max(kMinCallbackSeconds, m_callback_seconds) / kCalibrationTauSeconds);
    if (!m_cal_ema_valid) {
        m_cal_ema = static_cast<double>(avail);
        m_cal_ema_valid = true;
    } else {
        m_cal_ema += fast_alpha * (static_cast<double>(avail) - m_cal_ema);
    }
    if (m_calibration_remaining > 0U) {
        --m_calibration_remaining;
    }
    if (m_calibration_remaining == 0U) {
        m_center_fill = m_cal_ema;
        m_ema_avail = m_cal_ema;
        m_center_valid = true;
    }
    m_last_drc_ratio.store(1.0F, std::memory_order_relaxed);
    return m_base_step;
}

double AudioRingResampler::UpdateRateStep(u32 avail, bool active) noexcept {
    if (!active) {
        ResetRateServo();
        return m_base_step;
    }
    if (!m_center_valid) {
        return UpdateRateCalibration(avail);
    }
    m_ema_avail += m_ema_alpha * (static_cast<double>(avail) - m_ema_avail);
    const double diff = m_ema_avail - m_center_fill;
    double raw_skew = 0.0;
    if (std::fabs(diff) > kRateDeadbandFrames) {
        const double adjusted = diff > 0.0 ? (diff - kRateDeadbandFrames) : (diff + kRateDeadbandFrames);
        const double error = psx::compat::Clamp(adjusted / std::max(1.0, m_center_fill), -1.0, 1.0);
        raw_skew = psx::compat::Clamp(kPiKp * error, -kMaxRateSkew, kMaxRateSkew);
    }
    const double max_delta = kMaxSkewDeltaPerSecond * m_callback_seconds;
    m_smoothed_skew = psx::compat::MoveTowards(m_smoothed_skew, raw_skew, max_delta);
    m_last_drc_ratio.store(static_cast<float>(1.0 + m_smoothed_skew), std::memory_order_relaxed);
    return m_base_step * (1.0 + m_smoothed_skew);
}

void AudioRingResampler::ApplyFlushEpoch(u32 w, u32& r) {
    const u32 target = m_flush_target.load(std::memory_order_relaxed);
    const u32 avail = w - r;
    const auto drop = static_cast<i32>(target - r);
    if (drop >= 0) {
        const auto drop_frames = static_cast<u32>(drop);
        r = drop_frames <= avail ? target : w;
    }
    m_primed = false;
    m_frac = 0.0;
    m_pending_disc_head = 0U;
    m_pending_disc_count = 0U;
    m_boundary_active = false;
    m_boundary_fade_in_rem = 0U;
    m_fade_anchor = m_last_sample;
    m_fade_out_rem = kFadeFrames;
    m_fade_in_rem = 0U;
    m_in_underrun = true;
    m_has_played = false;
    m_callback_step_valid = false;
    m_ema_avail = static_cast<double>(m_target_fill.load(std::memory_order_relaxed));
    m_center_valid = false;
    m_cal_ema_valid = false;
    m_calibration_remaining = 0U;
    m_smoothed_skew = 0.0;
    m_last_drc_ratio.store(1.0F, std::memory_order_relaxed);
}

void AudioRingResampler::ApplyRecoveryEpoch() {
    const u32 epoch = m_recovery_epoch.load(std::memory_order_acquire);
    if (epoch != m_seen_recovery_epoch) {
        m_seen_recovery_epoch = epoch;
        m_recovery_pending = true;
        m_callback_step_valid = false;
    }
}

void AudioRingResampler::ApplyRefillEpoch() {
    const u32 epoch = m_refill_epoch.load(std::memory_order_acquire);
    if (epoch != m_seen_refill_epoch) {
        m_seen_refill_epoch = epoch;
        EnterUnderrun(true);
        m_primed = false;
        m_frac = 0.0;
        m_callback_step_valid = false;
    }
}

void AudioRingResampler::ApplyRampEpoch() {
    const u32 epoch = m_ramp_epoch.load(std::memory_order_acquire);
    if (epoch != m_seen_ramp_epoch) {
        m_seen_ramp_epoch = epoch;
        if (!m_in_underrun) {
            StartCrossfade();
        }
    }
}

void AudioRingResampler::ApplyPendingRequests(u32 w, u32& r) {
    const u32 flush_epoch = m_flush_epoch.load(std::memory_order_acquire);
    if (flush_epoch != m_seen_flush_epoch) {
        m_seen_flush_epoch = flush_epoch;
        ApplyFlushEpoch(w, r);
    }
    ApplyRecoveryEpoch();
    ApplyRefillEpoch();
    ApplyRampEpoch();
    LoadDiscontinuities();
}

void AudioRingResampler::ApplyTargetFillEpoch(u32 w, u32& r, bool paused) noexcept {
    const u32 target_epoch = m_target_epoch.load(std::memory_order_acquire);
    if (target_epoch == m_seen_target_epoch) {
        return;
    }
    m_seen_target_epoch = target_epoch;
    if (paused || !m_has_played) {
        return;
    }
    const u32 target = m_target_fill.load(std::memory_order_relaxed);
    const u32 avail = w - r;
    if (avail > target + kTargetChangeSlackFrames) {
        r += avail - target;
        m_primed = false;
        m_frac = 0.0;
        if (!m_in_underrun) {
            StartCrossfade();
        }
    } else if (avail + kTargetChangeSlackFrames < target) {
        EnterUnderrun(true);
        m_primed = false;
        m_frac = 0.0;
    }
}

bool AudioRingResampler::HandleBufferOverrun(u32 w, u32& r) noexcept {
    const u32 target = m_target_fill.load(std::memory_order_relaxed);
    const u32 avail = w - r;
    if (avail <= target + kHighWaterHeadroom) {
        return false;
    }
    m_overflow_count.fetch_add(1U, std::memory_order_relaxed);
    r += avail - target;
    m_primed = false;
    m_frac = 0.0;
    if (m_has_played && !m_in_underrun) {
        StartCrossfade();
    }
    return true;
}

double AudioRingResampler::PrepareCallback(u32 w, u32& r, bool paused) noexcept {
    if (m_callback_step_valid) {
        return m_callback_step;
    }
    ApplyTargetFillEpoch(w, r, paused);
    const bool overrun = HandleBufferOverrun(w, r);
    m_callback_step = UpdateRateStep(w - r, !paused && !overrun && !m_in_underrun && m_primed && w != r);
    m_callback_step_valid = true;
    return m_callback_step;
}

bool AudioRingResampler::EnsureStreamReady(u32 w, u32& r, bool float_mode) {
    const u32 avail = w - r;
    if (m_in_underrun) {
        const u32 target = m_target_fill.load(std::memory_order_relaxed);
        const u32 start_fill = m_recovery_pending ? std::min(target, kRecoveryFillFrames) : target;
        if (avail < start_fill || avail < kResampleTaps) {
            return false;
        }
        m_recovery_pending = false;
        // Drop prefill overshoot before playback starts so the slow pitch servo
        // starts balanced instead of bending pitch for seconds to drain it.
        r += avail - start_fill;
    } else if (m_primed) {
        return true;
    } else if (avail < kResampleTaps) {
        EnterUnderrun(true);
        return false;
    }
    m_in_underrun = false;
    m_has_played = true;
    PrimeFilter(w, r, float_mode);
    StartCalibration();
    StartCrossfade();
    return true;
}

bool AudioRingResampler::FillFilterToCurrentPos(u32 w, u32& r, bool float_mode) {
    if (m_frac >= 1.0) {
        const auto advance = static_cast<u32>(m_frac);
        m_pos += advance;
        m_frac -= static_cast<double>(advance);
    }
    while (static_cast<i32>(r - (m_pos + static_cast<u32>(kResampleHalf))) <= 0) {
        if (r == w) {
            EnterUnderrun(false);
            return false;
        }
        const Frame sample = ReadRingFrame(r, float_mode);
        const usize slot = r & kResampleHistoryMask;
        m_hist[slot] = sample;
        if (slot < kResampleTaps) {
            m_hist[slot + kResampleHistory] = sample;
        }
        ++r;
    }
    return true;
}

AudioRingResampler::Frame AudioRingResampler::ApplyFadeIn(Frame raw) noexcept {
    if (m_fade_in_rem > 0U) {
        const float alpha = static_cast<float>(kFadeFrames - m_fade_in_rem + 1U) / static_cast<float>(kFadeFrames);
        const float inv = 1.0F - alpha;
        raw[0] = (m_fade_anchor[0] * inv) + (raw[0] * alpha);
        raw[1] = (m_fade_anchor[1] * inv) + (raw[1] * alpha);
        --m_fade_in_rem;
    }
    return raw;
}

AudioRingResampler::Frame AudioRingResampler::NextResampledFrame(u32 w, u32& r, bool paused, float target_gain,
                                                                 double step, bool float_mode,
                                                                 ResampleFirDotFn fir_dot) {
    if (paused) {
        EnterUnderrun(true);
        return NextUnderrunFrame(target_gain);
    }
    if (!EnsureStreamReady(w, r, float_mode) || !FillFilterToCurrentPos(w, r, float_mode)) {
        return NextUnderrunFrame(target_gain);
    }
    Frame raw = (m_frac == 0.0) ? m_hist[m_pos & kResampleHistoryMask] : ComputeResampled(m_pos, m_frac, fir_dot);
    if (m_boundary_active || m_pending_disc_count > 0U || m_boundary_fade_in_rem > 0U) [[unlikely]] {
        const float boundary_gain = BoundaryGain(m_pos, m_frac, step);
        if (boundary_gain != 1.0F) {
            raw[0] *= boundary_gain;
            raw[1] *= boundary_gain;
        }
    }
    if (m_fade_in_rem > 0U) [[unlikely]] {
        raw = ApplyFadeIn(raw);
    }
    m_frac += step;
    return NextGainScaled(raw[0], raw[1], target_gain);
}

template <typename SampleT>
void AudioRingResampler::PullImpl(SampleT* dst, u32 out_frames, bool paused, float target_gain) {
    if (out_frames == 0U) {
        return;
    }
    if (m_callback_frames_remaining < out_frames) {
        ReserveCallbackFrames(out_frames);
    }
    const u32 w = m_write_pos.load(std::memory_order_acquire);
    const bool float_mode = m_float_mode.load(std::memory_order_acquire);
    u32 r = m_read_pos.load(std::memory_order_relaxed);
    ApplyPendingRequests(w, r);
    const double step = PrepareCallback(w, r, paused);
    if (paused) [[unlikely]] {
        EnterUnderrun(true);
        for (u32 produced = 0U; produced < out_frames; ++produced) {
            WriteStereoFrame(&dst[static_cast<usize>(produced) * kChannels], NextUnderrunFrame(target_gain),
                             float_mode);
        }
    } else {
        const ResampleFirDotFn fir_dot = psx::compat::ActiveSimdKernel(kResampleSimdTable).fir_dot;
        for (u32 produced = 0U; produced < out_frames; ++produced) {
            WriteStereoFrame(&dst[static_cast<usize>(produced) * kChannels],
                             NextResampledFrame(w, r, false, target_gain, step, float_mode, fir_dot), float_mode);
        }
    }
    m_callback_frames_remaining -= out_frames;
    m_read_pos.store(r, std::memory_order_release);
}

void AudioRingResampler::Pull(i16* dst, u32 out_frames, bool paused, float target_gain) {
    PullImpl(dst, out_frames, paused, target_gain);
}

void AudioRingResampler::PullFloat(float* dst, u32 out_frames, bool paused, float target_gain) {
    PullImpl(dst, out_frames, paused, target_gain);
}

ResamplerStats AudioRingResampler::Stats() const {
    const u32 avail = FillFrames();
    const float fill_ms = (static_cast<float>(avail) * kMsPerSecondF) / static_cast<float>(kSourceRate);
    const float target_ms = (static_cast<float>(m_target_fill.load(std::memory_order_relaxed)) * kMsPerSecondF) /
                            static_cast<float>(kSourceRate);
    return ResamplerStats{
        .ring_fill_ms = fill_ms,
        .ring_fill_pct = (static_cast<float>(avail) * kPercentScale) / static_cast<float>(kRingFrames),
        .hardware_period_ms = m_hardware_period_ms,
        .total_latency_ms = fill_ms + m_hardware_period_ms,
        .target_fill_ms = target_ms,
        .drc_ratio = m_last_drc_ratio.load(std::memory_order_relaxed),
        .underruns = m_underrun_count.load(std::memory_order_relaxed),
        .overflows = m_overflow_count.load(std::memory_order_relaxed),
        .dropped_frames = m_dropped_frames.load(std::memory_order_relaxed),
    };
}

} // namespace psx
