#include "compat_platform.hpp"
#include "spu/spu_internal.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <span>
#include <type_traits>

#ifdef REVERB_ARCH_X86
  #include <immintrin.h>
#elifdef REVERB_ARCH_ARM
  #include <arm_neon.h>
#endif

namespace psx {
using namespace psx::detail;

namespace {
alignas(64) constexpr std::array<i16, kReverbUpTaps> kReverbFirTaps20 = {
    -2, 4, -20, 70, -206, 532, -1232, 2664, -5920, 20492, 20492, -5920, 2664, -1232, 532, -206, 70, -20, 4, -2,
};

[[nodiscard]] inline i32 ReverbFirDot20Scalar(const i16* samples) noexcept {
    constexpr int kReverbHalfTaps = kReverbUpTaps / 2;
    i32 acc = 0;
    for (int i = 0; i < kReverbHalfTaps; ++i) {
        acc += static_cast<i32>(kReverbFirTaps20[static_cast<usize>(i)]) *
               (static_cast<i32>(samples[i]) + static_cast<i32>(samples[kReverbUpTaps - 1 - i]));
    }
    return acc;
}

[[nodiscard]] inline std::array<float, kCubicTaps> CubicHermiteWeights(float t) noexcept {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return {
        kHalfF * (-t + (kCubicTwoF * t2) - t3),
        kHalfF * (kCubicTwoF - (kCubicFiveF * t2) + (kCubicThreeF * t3)),
        kHalfF * (t + (kCubicFourF * t2) - (kCubicThreeF * t3)),
        kHalfF * (-t2 + t3),
    };
}

[[nodiscard]] inline float Sinc8DotScalar(const i16* samples, const float* weights) noexcept {
    float acc = 0.0F;
    for (usize k = 0U; k < kSincTaps; ++k) {
        acc += static_cast<float>(samples[k]) * weights[k];
    }
    return acc;
}

[[nodiscard]] inline float CubicHermiteDotScalar(const i16* samples, float frac) noexcept {
    const auto w = CubicHermiteWeights(frac);
    return (static_cast<float>(samples[0]) * w[0]) + (static_cast<float>(samples[1]) * w[1]) +
           (static_cast<float>(samples[2]) * w[2]) + (static_cast<float>(samples[kGaussLastTap]) * w[kGaussLastTap]);
}

inline void ApplyStereoWidthScalar(float* stereo, usize frames, float width) noexcept {
    if (width == 1.0F) {
        return;
    }
    const float side_scale = kHalfF * width;
    for (usize i = 0U; i < frames; ++i) {
        const float l = stereo[i * 2U];
        const float r = stereo[(i * 2U) + 1U];
        const float mid = kHalfF * (l + r);
        const float side = side_scale * (l - r);
        stereo[i * 2U] = mid + side;
        stereo[(i * 2U) + 1U] = mid - side;
    }
}

[[nodiscard]] inline float SoftLimitOneScalar(float x, float threshold = kLimiterThreshold,
                                              float headroom = kLimiterHeadroom) noexcept {
    const float ax = std::fabs(x);
    if (ax <= threshold) {
        return x;
    }
    const float excess = ax - threshold;
    const float limited = threshold + ((headroom * excess) / (headroom + excess));
    return std::copysign(limited, x);
}

inline void ApplySoftLimiterScalar(float* samples, usize count) noexcept {
    for (usize i = 0U; i < count; ++i) {
        samples[i] = SoftLimitOneScalar(samples[i]);
    }
}

inline constexpr SpuSimdOps kScalarSimdOps{
    &ReverbFirDot20Scalar, &Sinc8DotScalar, &CubicHermiteDotScalar, &ApplyStereoWidthScalar, &ApplySoftLimiterScalar,
};

#ifdef REVERB_ARCH_X86
inline constexpr bool kHasX86Simd = true;
inline constexpr bool kHasArmSimd = false;

[[nodiscard]] REVERB_TARGET_SSE2 inline i32 ReverbFirDot20Sse2(const i16* samples) noexcept {
    constexpr usize kVecHalf = 8U;
    constexpr usize kVecTail = 16U;
    constexpr int kShuffleHiLo = _MM_SHUFFLE(1, 0, 3, 2);
    constexpr int kShufflePairs = _MM_SHUFFLE(2, 3, 0, 1);
    const __m128i s0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(samples));
    const __m128i s1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(samples + kVecHalf));
    const __m128i s2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(samples + kVecTail));
    const __m128i t0 = _mm_load_si128(reinterpret_cast<const __m128i*>(kReverbFirTaps20.data()));
    const __m128i t1 = _mm_load_si128(reinterpret_cast<const __m128i*>(kReverbFirTaps20.data() + kVecHalf));
    const __m128i t2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(kReverbFirTaps20.data() + kVecTail));
    __m128i acc = _mm_add_epi32(_mm_madd_epi16(s0, t0), _mm_madd_epi16(s1, t1));
    acc = _mm_add_epi32(acc, _mm_madd_epi16(s2, t2));
    acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, kShuffleHiLo));
    acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, kShufflePairs));
    return _mm_cvtsi128_si32(acc);
}

[[nodiscard]] REVERB_TARGET_AVX2 inline i32 ReverbFirDot20Avx2(const i16* samples) noexcept {
    constexpr usize kVecTail = 16U;
    constexpr int kShuffleHiLo = _MM_SHUFFLE(1, 0, 3, 2);
    constexpr int kShufflePairs = _MM_SHUFFLE(2, 3, 0, 1);
    const __m256i s01 = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(samples));
    const __m256i t01 = _mm256_load_si256(reinterpret_cast<const __m256i*>(kReverbFirTaps20.data()));
    const __m256i prod = _mm256_madd_epi16(s01, t01);
    __m128i acc = _mm_add_epi32(_mm256_castsi256_si128(prod), _mm256_extracti128_si256(prod, 1));
    const __m128i s2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(samples + kVecTail));
    const __m128i t2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(kReverbFirTaps20.data() + kVecTail));
    acc = _mm_add_epi32(acc, _mm_madd_epi16(s2, t2));
    acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, kShuffleHiLo));
    acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, kShufflePairs));
    return _mm_cvtsi128_si32(acc);
}

[[nodiscard]] REVERB_TARGET_SSE2 inline float Sinc8DotSse2(const i16* samples, const float* weights) noexcept {
    const __m128i s16 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(samples));
    const __m128i sign = _mm_srai_epi16(s16, 15);
    const __m128 sf0 = _mm_cvtepi32_ps(_mm_unpacklo_epi16(s16, sign));
    const __m128 sf1 = _mm_cvtepi32_ps(_mm_unpackhi_epi16(s16, sign));
    const __m128 w0 = _mm_loadu_ps(weights);
    const __m128 w1 = _mm_loadu_ps(weights + 4U);
    __m128 acc = _mm_add_ps(_mm_mul_ps(sf0, w0), _mm_mul_ps(sf1, w1));
    acc = _mm_add_ps(acc, _mm_movehl_ps(acc, acc));
    acc = _mm_add_ss(acc, _mm_shuffle_ps(acc, acc, 1));
    return _mm_cvtss_f32(acc);
}

[[nodiscard]] REVERB_TARGET_AVX2 inline float Sinc8DotAvx2(const i16* samples, const float* weights) noexcept {
    const __m128i s16 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(samples));
    const __m256 sf = _mm256_cvtepi32_ps(_mm256_cvtepi16_epi32(s16));
    const __m256 w = _mm256_loadu_ps(weights);
    const __m256 prod = _mm256_mul_ps(sf, w);
    __m128 acc = _mm_add_ps(_mm256_castps256_ps128(prod), _mm256_extractf128_ps(prod, 1));
    acc = _mm_add_ps(acc, _mm_movehl_ps(acc, acc));
    acc = _mm_add_ss(acc, _mm_shuffle_ps(acc, acc, 1));
    return _mm_cvtss_f32(acc);
}

[[nodiscard]] REVERB_TARGET_SSE2 inline float CubicHermiteDotSse2(const i16* samples, float frac) noexcept {
    const auto w = CubicHermiteWeights(frac);
    const __m128i s16 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(samples));
    const __m128i sign = _mm_srai_epi16(s16, 15);
    const __m128 sf = _mm_cvtepi32_ps(_mm_unpacklo_epi16(s16, sign));
    __m128 acc = _mm_mul_ps(sf, _mm_loadu_ps(w.data()));
    acc = _mm_add_ps(acc, _mm_movehl_ps(acc, acc));
    acc = _mm_add_ss(acc, _mm_shuffle_ps(acc, acc, 1));
    return _mm_cvtss_f32(acc);
}

REVERB_TARGET_SSE2 inline void ApplyStereoWidthSse2(float* stereo, usize frames, float width) noexcept {
    if (width == 1.0F) {
        return;
    }
    const __m128 half = _mm_set1_ps(kHalfF);
    const __m128 side_k = _mm_set1_ps(kHalfF * width);
    usize i = 0U;
    for (; i + 2U <= frames; i += 2U) {
        const __m128 v = _mm_loadu_ps(stereo + (i * 2U)); // [L0, R0, L1, R1]
        const __m128 swapped = _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 3, 0, 1));
        const __m128 mid = _mm_mul_ps(half, _mm_add_ps(v, swapped));
        const __m128 diff = _mm_sub_ps(v, swapped);
        const __m128 side = _mm_mul_ps(side_k, diff);
        _mm_storeu_ps(stereo + (i * 2U), _mm_add_ps(mid, side));
    }
    if (i < frames) {
        ApplyStereoWidthScalar(stereo + (i * 2U), frames - i, width);
    }
}

REVERB_TARGET_AVX2 inline void ApplyStereoWidthAvx2(float* stereo, usize frames, float width) noexcept {
    if (width == 1.0F) {
        return;
    }
    const __m256 half = _mm256_set1_ps(kHalfF);
    const __m256 side_k = _mm256_set1_ps(kHalfF * width);
    usize i = 0U;
    for (; i + kSseFloatLanes <= frames; i += kSseFloatLanes) {
        const __m256 v = _mm256_loadu_ps(stereo + (i * 2U));
        const __m256 swapped = _mm256_shuffle_ps(v, v, _MM_SHUFFLE(2, 3, 0, 1));
        const __m256 mid = _mm256_mul_ps(half, _mm256_add_ps(v, swapped));
        const __m256 side = _mm256_mul_ps(side_k, _mm256_sub_ps(v, swapped));
        _mm256_storeu_ps(stereo + (i * 2U), _mm256_add_ps(mid, side));
    }
    if (i < frames) {
        ApplyStereoWidthSse2(stereo + (i * 2U), frames - i, width);
    }
}

  #define BOF3_APPLY_SOFT_LIMITER_SIMD(VecT, Lanes, Prefix, TailFn)                                                    \
      const VecT sign_mask = Prefix##_set1_ps(-0.0F);                                                                  \
      const VecT thr = Prefix##_set1_ps(kLimiterThreshold);                                                            \
      const VecT head = Prefix##_set1_ps(kLimiterHeadroom);                                                            \
      const VecT zero = Prefix##_setzero_ps();                                                                         \
      usize i = 0U;                                                                                                    \
      for (; i + (Lanes) <= count; i += (Lanes)) {                                                                     \
          const VecT x = Prefix##_loadu_ps(samples + i);                                                               \
          const VecT ax = Prefix##_andnot_ps(sign_mask, x);                                                            \
          const VecT excess = Prefix##_max_ps(zero, Prefix##_sub_ps(ax, thr));                                         \
          const VecT comp = Prefix##_div_ps(Prefix##_mul_ps(head, excess), Prefix##_add_ps(head, excess));             \
          const VecT mag = Prefix##_min_ps(ax, thr);                                                                   \
          const VecT limited = Prefix##_or_ps(Prefix##_add_ps(mag, comp), Prefix##_and_ps(x, sign_mask));              \
          Prefix##_storeu_ps(samples + i, limited);                                                                    \
      }                                                                                                                \
      if (i < count) {                                                                                                 \
          TailFn(samples + i, count - i);                                                                              \
      }

REVERB_TARGET_SSE2 inline void ApplySoftLimiterSse2(float* samples, usize count) noexcept {
    BOF3_APPLY_SOFT_LIMITER_SIMD(__m128, kSseFloatLanes, _mm, ApplySoftLimiterScalar)}

REVERB_TARGET_AVX2 inline void ApplySoftLimiterAvx2(float* samples, usize count) noexcept {
    BOF3_APPLY_SOFT_LIMITER_SIMD(__m256, kAvxFloatLanes, _mm256, ApplySoftLimiterSse2)
}

  #undef BOF3_APPLY_SOFT_LIMITER_SIMD

inline constexpr SpuSimdOps kSse2SimdOps{
    .fir_dot20 = &ReverbFirDot20Sse2,
    .sinc8_dot = &Sinc8DotSse2,
    .cubic_hermite_dot = &CubicHermiteDotSse2,
    .stereo_width = &ApplyStereoWidthSse2,
    .soft_limiter = &ApplySoftLimiterSse2,
};
inline constexpr SpuSimdOps kAvx2SimdOps{
    .fir_dot20 = &ReverbFirDot20Avx2,
    .sinc8_dot = &Sinc8DotAvx2,
    .cubic_hermite_dot = &CubicHermiteDotSse2,
    .stereo_width = &ApplyStereoWidthAvx2,
    .soft_limiter = &ApplySoftLimiterAvx2,
};
inline constexpr SpuSimdOps kNeonSimdOps = kScalarSimdOps;
#elifdef REVERB_ARCH_ARM
inline constexpr bool kHasX86Simd = false;
inline constexpr bool kHasArmSimd = true;

[[nodiscard]] inline i32 ReverbFirDot20Neon(const i16* samples) noexcept {
    constexpr usize kVecHalf = 8U;
    constexpr usize kVecTail = 16U;
    const int16x8_t s0 = vld1q_s16(samples);
    const int16x8_t s1 = vld1q_s16(samples + kVecHalf);
    const int16x4_t s2 = vld1_s16(samples + kVecTail);
    const int16x8_t t0 = vld1q_s16(kReverbFirTaps20.data());
    const int16x8_t t1 = vld1q_s16(kReverbFirTaps20.data() + kVecHalf);
    const int16x4_t t2 = vld1_s16(kReverbFirTaps20.data() + kVecTail);
    int32x4_t acc = vmull_s16(vget_low_s16(s0), vget_low_s16(t0));
    acc = vmlal_s16(acc, vget_high_s16(s0), vget_high_s16(t0));
    acc = vmlal_s16(acc, vget_low_s16(s1), vget_low_s16(t1));
    acc = vmlal_s16(acc, vget_high_s16(s1), vget_high_s16(t1));
    acc = vmlal_s16(acc, s2, t2);
  #if defined(__aarch64__) || defined(_M_ARM64)
    return vaddvq_s32(acc);
  #else
    const int32x2_t pair = vadd_s32(vget_low_s32(acc), vget_high_s32(acc));
    return vget_lane_s32(vpadd_s32(pair, pair), 0);
  #endif
}

[[nodiscard]] inline float Sinc8DotNeon(const i16* samples, const float* weights) noexcept {
    const int16x8_t s16 = vld1q_s16(samples);
    const float32x4_t sf0 = vcvtq_f32_s32(vmovl_s16(vget_low_s16(s16)));
    const float32x4_t sf1 = vcvtq_f32_s32(vmovl_s16(vget_high_s16(s16)));
    const float32x4_t w0 = vld1q_f32(weights);
    const float32x4_t w1 = vld1q_f32(weights + 4U);
    const float32x4_t acc = vmlaq_f32(vmulq_f32(sf0, w0), sf1, w1);
  #if defined(__aarch64__) || defined(_M_ARM64)
    return vaddvq_f32(acc);
  #else
    const float32x2_t pair = vadd_f32(vget_low_f32(acc), vget_high_f32(acc));
    return vget_lane_f32(vpadd_f32(pair, pair), 0);
  #endif
}

[[nodiscard]] inline float CubicHermiteDotNeon(const i16* samples, float frac) noexcept {
    const auto w = CubicHermiteWeights(frac);
    const int16x4_t s16 = vld1_s16(samples);
    const float32x4_t sf = vcvtq_f32_s32(vmovl_s16(s16));
    const float32x4_t acc = vmulq_f32(sf, vld1q_f32(w.data()));
  #if defined(__aarch64__) || defined(_M_ARM64)
    return vaddvq_f32(acc);
  #else
    const float32x2_t pair = vadd_f32(vget_low_f32(acc), vget_high_f32(acc));
    return vget_lane_f32(vpadd_f32(pair, pair), 0);
  #endif
}

inline void ApplyStereoWidthNeon(float* stereo, usize frames, float width) noexcept {
    if (width == 1.0F) {
        return;
    }
    const float32x4_t half = vdupq_n_f32(kHalfF);
    const float32x4_t side_k = vdupq_n_f32(kHalfF * width);
    usize i = 0U;
    for (; i + 2U <= frames; i += 2U) {
        const float32x4_t v = vld1q_f32(stereo + (i * 2U));
        const float32x4_t swapped = vrev64q_f32(v);
        const float32x4_t mid = vmulq_f32(half, vaddq_f32(v, swapped));
        const float32x4_t side = vmulq_f32(side_k, vsubq_f32(v, swapped));
        vst1q_f32(stereo + (i * 2U), vaddq_f32(mid, side));
    }
    if (i < frames) {
        ApplyStereoWidthScalar(stereo + (i * 2U), frames - i, width);
    }
}

inline void ApplySoftLimiterNeon(float* samples, usize count) noexcept {
    const float32x4_t thr = vdupq_n_f32(kLimiterThreshold);
    const float32x4_t head = vdupq_n_f32(kLimiterHeadroom);
    const float32x4_t zero = vdupq_n_f32(0.0F);
    const uint32x4_t sign_mask = vdupq_n_u32(0x80000000U);
    usize i = 0U;
    for (; i + 4U <= count; i += 4U) {
        const float32x4_t x = vld1q_f32(samples + i);
        const float32x4_t ax = vabsq_f32(x);
        const float32x4_t excess = vmaxq_f32(zero, vsubq_f32(ax, thr));
        const float32x4_t denom = vaddq_f32(head, excess);
        const float32x4_t numer = vmulq_f32(head, excess);
  #if defined(__aarch64__) || defined(_M_ARM64)
        const float32x4_t comp = vdivq_f32(numer, denom);
  #else
        float32x4_t inv = vrecpeq_f32(denom);
        inv = vmulq_f32(vrecpsq_f32(denom, inv), inv);
        inv = vmulq_f32(vrecpsq_f32(denom, inv), inv);
        const float32x4_t comp = vmulq_f32(numer, inv);
  #endif
        const float32x4_t mag = vaddq_f32(vminq_f32(ax, thr), comp);
        const float32x4_t limited =
            vreinterpretq_f32_u32(vbslq_u32(sign_mask, vreinterpretq_u32_f32(x), vreinterpretq_u32_f32(mag)));
        vst1q_f32(samples + i, limited);
    }
    if (i < count) {
        ApplySoftLimiterScalar(samples + i, count - i);
    }
}

inline constexpr SpuSimdOps kSse2SimdOps = kScalarSimdOps;
inline constexpr SpuSimdOps kAvx2SimdOps = kScalarSimdOps;
inline constexpr SpuSimdOps kNeonSimdOps{
    .fir_dot20 = &ReverbFirDot20Neon,
    .sinc8_dot = &Sinc8DotNeon,
    .cubic_hermite_dot = &CubicHermiteDotNeon,
    .stereo_width = &ApplyStereoWidthNeon,
    .soft_limiter = &ApplySoftLimiterNeon,
};
#else
inline constexpr bool kHasX86Simd = false;
inline constexpr bool kHasArmSimd = false;
inline constexpr SpuSimdOps kSse2SimdOps = kScalarSimdOps;
inline constexpr SpuSimdOps kAvx2SimdOps = kScalarSimdOps;
inline constexpr SpuSimdOps kNeonSimdOps = kScalarSimdOps;
#endif

// A linked 64-frame lookahead covers the reconstruction kernel and a gain ramp.
// The additional margin below -1 dBTP covers inter-phase peaks and quantization.
constexpr usize kLookahead = 64U;
constexpr usize kPeakTaps = 32U;
constexpr usize kOversample = 8U;
constexpr usize kPeakHistory = 3U * kLookahead;
constexpr float kPeakCeiling = 0.86F;
constexpr float kReleaseSeconds = 0.080F;

const auto& PeakPhases() noexcept {
    static const auto phases = [] {
        std::array<std::array<float, kPeakTaps>, kOversample - 1U> bank{};
        for (usize phase = 1U; phase < kOversample; ++phase) {
            auto& row = bank[phase - 1U];
            double sum = 0.0;
            constexpr usize kHalfPeakTaps = kPeakTaps / 2U;
            for (usize tap = 0U; tap < kPeakTaps; ++tap) {
                const double x =
                    std::numbers::pi * (static_cast<double>(tap) - static_cast<double>(kHalfPeakTaps - 1U) -
                                        static_cast<double>(phase) / kOversample);
                const double weight =
                    (std::sin(x) / x) * (0.5 + 0.5 * std::cos(x / static_cast<double>(kHalfPeakTaps)));
                row[tap] = static_cast<float>(weight);
                sum += weight;
            }
            for (float& tap : row) {
                tap /= static_cast<float>(sum);
            }
        }
        return bank;
    }();
    return phases;
}

float StereoPeak(const float* window) noexcept {
    constexpr auto kCenter = (kPeakTaps / 2U - 1U) * 2U;
    float peak = std::max(std::abs(window[kCenter]), std::abs(window[kCenter + 1U]));
    for (const auto& phase : PeakPhases()) {
        float l = 0.0F;
        float r = 0.0F;
        for (usize i = 0U; i < phase.size(); ++i) {
            l += window[2U * i] * phase[i];
            r += window[2U * i + 1U] * phase[i];
        }
        peak = std::max({peak, std::abs(l), std::abs(r)});
    }
    return peak;
}

constexpr float kWetCutoffHz = 240.0F;

float WetHighPass(float sample, float& state) noexcept {
    static const float g = std::tan(std::numbers::pi_v<float> * kWetCutoffHz / kSPUSampleRate);
    static const float alpha = g / (1.0F + g);
    const float step = alpha * (sample - state);
    const float low = state + step;
    state = FlushDenormalF(low + step);
    return sample - low;
}

// Each Studio render quantum publishes its sidechain on the calling thread.
// Sync and worker renders share the envelope, never a cross-thread sample mailbox.
thread_local float s_effect_level = 0.0F;

} // namespace

} // namespace psx

namespace psx::detail {
[[nodiscard]] float DcBlockCoeff() noexcept {
    static const auto s_dc_coeff = static_cast<float>(std::exp(
        (-2.0 * std::numbers::pi * static_cast<double>(kDcBlockCutoffHz)) / static_cast<double>(kSPUSampleRate)));
    return s_dc_coeff;
}

void WarmSpuReverbTables() noexcept {
    (void)DcBlockCoeff();
    (void)PeakPhases();
}

void ApplyDcBlockerScalar(float* stereo, usize frames, std::array<float, 2>& x_prev,
                          std::array<float, 2>& y_prev) noexcept {
    const float r = DcBlockCoeff();
    float xl = x_prev[0];
    float xr = x_prev[1];
    float yl = y_prev[0];
    float yr = y_prev[1];
    for (usize i = 0U; i < frames; ++i) {
        const float in_l = stereo[i * 2U];
        const float in_r = stereo[(i * 2U) + 1U];
        yl = FlushDenormalF((in_l - xl) + (r * yl));
        yr = FlushDenormalF((in_r - xr) + (r * yr));
        xl = in_l;
        xr = in_r;
        stereo[i * 2U] = yl;
        stereo[(i * 2U) + 1U] = yr;
    }
    x_prev[0] = xl;
    x_prev[1] = xr;
    y_prev[0] = yl;
    y_prev[1] = yr;
}

const SpuSimdOps& GetSpuSimdOps(ReverbSimdKernel kernel) noexcept {
    switch (kernel) {
    case ReverbSimdKernel::Avx2:
        return kAvx2SimdOps;
    case ReverbSimdKernel::Sse2:
        return kSse2SimdOps;
    case ReverbSimdKernel::Neon:
        return kNeonSimdOps;
    case ReverbSimdKernel::Scalar:
    case ReverbSimdKernel::Auto:
    default:
        return kScalarSimdOps;
    }
}

} // namespace psx::detail

namespace psx {

void SPU::StudioHdReverbState::Reset() noexcept {
    comb_buf = {};
    comb_lp = {};
    comb_pos = {};
    apf_buf = {};
    apf_pos = {};
    quiet_samples = 0U;
}

namespace {
inline constexpr usize kStudioHdCombCount = 4U;
inline constexpr usize kSimdAlign = 16U;
#ifdef REVERB_ARCH_X86
template <usize MaxCombLen>
REVERB_TARGET_SSE2 inline float
StepStudioHdCombsSse2(std::array<std::array<float, MaxCombLen>, kStudioHdCombCount>& c_buf,
                      std::array<float, kStudioHdCombCount>& c_lp, std::array<usize, kStudioHdCombCount>& c_pos,
                      const std::array<usize, kStudioHdCombCount>& comb_lens, float input, float feedback,
                      float damp) noexcept {
    const __m128 v_del = _mm_set_ps(c_buf[3][c_pos[3]], c_buf[2][c_pos[2]], c_buf[1][c_pos[1]], c_buf[0][c_pos[0]]);
    const __m128 v_lp_prev = _mm_loadu_ps(c_lp.data());
    const __m128 v_lp =
        _mm_add_ps(_mm_mul_ps(v_del, _mm_set1_ps(1.0F - damp)), _mm_mul_ps(v_lp_prev, _mm_set1_ps(damp)));
    const __m128 v_denorm_thr = _mm_set1_ps(1e-20F);
    const __m128 v_sign_mask = _mm_set1_ps(-0.0F);
    const __m128 v_lp_flushed = _mm_andnot_ps(_mm_cmplt_ps(_mm_andnot_ps(v_sign_mask, v_lp), v_denorm_thr), v_lp);
    _mm_storeu_ps(c_lp.data(), v_lp_flushed);
    const __m128 v_next = _mm_add_ps(_mm_set1_ps(input), _mm_mul_ps(v_lp_flushed, _mm_set1_ps(feedback)));
    const __m128 v_next_flushed = _mm_andnot_ps(_mm_cmplt_ps(_mm_andnot_ps(v_sign_mask, v_next), v_denorm_thr), v_next);
    alignas(kSimdAlign) float next4[kStudioHdCombCount];
    _mm_store_ps(next4, v_next_flushed);
    for (usize i = 0U; i < c_buf.size(); ++i) {
        usize pos = c_pos[i];
        c_buf[i][pos] = next4[i];
        c_pos[i] = (++pos >= comb_lens[i]) ? 0U : pos;
    }
    const __m128 shuf = _mm_add_ps(v_del, _mm_movehl_ps(v_del, v_del));
    return _mm_cvtss_f32(_mm_add_ss(shuf, _mm_shuffle_ps(shuf, shuf, 1)));
}
#elifdef __ARM_NEON
template <usize MaxCombLen>
inline float StepStudioHdCombsNeon(std::array<std::array<float, MaxCombLen>, kStudioHdCombCount>& c_buf,
                                   std::array<float, kStudioHdCombCount>& c_lp,
                                   std::array<usize, kStudioHdCombCount>& c_pos,
                                   const std::array<usize, kStudioHdCombCount>& comb_lens, float input, float feedback,
                                   float damp) noexcept {
    alignas(kSimdAlign) const float del4[kStudioHdCombCount] = {c_buf[0][c_pos[0]], c_buf[1][c_pos[1]],
                                                                c_buf[2][c_pos[2]], c_buf[3][c_pos[3]]};
    const float32x4_t v_del = vld1q_f32(del4);
    const float32x4_t v_lp_prev = vld1q_f32(c_lp.data());
    const float32x4_t v_lp = vmlaq_n_f32(vmulq_n_f32(v_del, 1.0F - damp), v_lp_prev, damp);
    const float32x4_t v_thr = vdupq_n_f32(1e-20F);
    const float32x4_t v_lp_flushed = vbslq_f32(vcgeq_f32(vabsq_f32(v_lp), v_thr), v_lp, vdupq_n_f32(0.0F));
    vst1q_f32(c_lp.data(), v_lp_flushed);
    const float32x4_t v_next = vmlaq_n_f32(vdupq_n_f32(input), v_lp_flushed, feedback);
    const float32x4_t v_next_flushed = vbslq_f32(vcgeq_f32(vabsq_f32(v_next), v_thr), v_next, vdupq_n_f32(0.0F));
    alignas(kSimdAlign) float next4[kStudioHdCombCount];
    vst1q_f32(next4, v_next_flushed);
    for (usize i = 0U; i < c_buf.size(); ++i) {
        usize pos = c_pos[i];
        c_buf[i][pos] = next4[i];
        c_pos[i] = (++pos >= comb_lens[i]) ? 0U : pos;
    }
    const float32x2_t sum2 = vadd_f32(vget_low_f32(v_del), vget_high_f32(v_del));
    return vget_lane_f32(vpadd_f32(sum2, sum2), 0);
}
#endif
} // namespace

float SPU::StudioHdReverbState::StepChannel(usize ch, float input, float feedback, float damp,
                                            ReverbSimdKernel kernel) noexcept {
    const auto& comb_lens = (ch == 0U) ? kCombLensL : kCombLensR;
    const auto& apf_lens = (ch == 0U) ? kApfLensL : kApfLensR;
    auto& c_buf = comb_buf[ch];
    auto& c_lp = comb_lp[ch];
    auto& c_pos = comb_pos[ch];
    float acc = 0.0F;
#ifdef REVERB_ARCH_X86
    if (kernel == ReverbSimdKernel::Avx2 || kernel == ReverbSimdKernel::Sse2) {
        acc = StepStudioHdCombsSse2(c_buf, c_lp, c_pos, comb_lens, input, feedback, damp);
    } else
#elifdef __ARM_NEON
    if (kernel == ReverbSimdKernel::Neon) {
        acc = StepStudioHdCombsNeon(c_buf, c_lp, c_pos, comb_lens, input, feedback, damp);
    } else
#else
    (void)kernel;
#endif
    {
        const float damp_inv = 1.0F - damp;
        for (usize i = 0U; i < kCombCount; ++i) {
            const usize len = comb_lens[i];
            usize pos = c_pos[i];
            const float delayed = c_buf[i][pos];
            const float lp = FlushDenormalF((delayed * damp_inv) + (c_lp[i] * damp));
            c_lp[i] = lp;
            c_buf[i][pos] = FlushDenormalF(input + (lp * feedback));
            c_pos[i] = (++pos >= len) ? 0U : pos;
            acc += delayed;
        }
    }
    auto& a_buf = apf_buf[ch];
    auto& a_pos = apf_pos[ch];
    for (usize i = 0U; i < kAllpassCount; ++i) {
        const usize len = apf_lens[i];
        usize pos = a_pos[i];
        const float buf_out = a_buf[i][pos];
        a_buf[i][pos] = FlushDenormalF(acc + (buf_out * kAllpassGain));
        acc = buf_out - (acc * kAllpassGain);
        a_pos[i] = (++pos >= len) ? 0U : pos;
    }
    return acc;
}

u32 SPU::ReverbBase() const {
    constexpr auto kLastPair = static_cast<u32>(kSPURamSize - 2U);
    const u32 raw = (static_cast<u32>(m_regs[kRegRevBase]) << kAddrShift) & kRamMask;
    return std::min(raw, kLastPair) & ~1U;
}

namespace {
i32 NormReverbOffset(i32 off, i32 span) noexcept {
    off %= span;
    return off < 0 ? (off + span) : off;
}
} // namespace

static_assert(kRevMRSame == kRevMLSame + 1U);
static_assert(kRevDRSame == kRevDLSame + 1U);
static_assert(kRevMRDiff == kRevMLDiff + 1U);
static_assert(kRevDRDiff == kRevDLDiff + 1U);
static_assert(kRevMRApf1 == kRevMLApf1 + 1U);
static_assert(kRevMRApf2 == kRevMLApf2 + 1U);
static_assert(kRevVRIn == kRevVLIn + 1U);
static_assert(kRevMRComb1 == kRevMLComb1 + 1U);
static_assert(kRevMRComb2 == kRevMLComb2 + 1U);
static_assert(kRevMRComb3 == kRevMLComb3 + 1U);
static_assert(kRevMRComb4 == kRevMLComb4 + 1U);

SPU::ReverbBlockParams SPU::BuildReverbBlockParams() const noexcept {
    const u16* const r = &m_regs[kRegRevBaseIdx];
    const u32 base = ReverbBase();
    const auto span = static_cast<i32>(kSPURamSize - base);
    const auto s16 = [](u16 reg) noexcept -> i32 { return static_cast<i16>(reg); };
    ReverbBlockParams rp{
        .base = base,
        .span = span,
        .write_enabled = (m_regs[kRegSPUCnt] & kCntRevMasterEnable) != 0U,
        .simd_kernel = ActiveReverbSimdKernel(),
        .v_wall = s16(r[kRevVWall]),
        .v_iir = s16(r[kRevVIir]),
        .v_comb1 = s16(r[kRevVComb1]),
        .v_comb2 = s16(r[kRevVComb2]),
        .v_comb3 = s16(r[kRevVComb3]),
        .v_comb4 = s16(r[kRevVComb4]),
        .v_apf1 = s16(r[kRevVApf1]),
        .v_apf2 = s16(r[kRevVApf2]),
    };
    const auto d_apf1 = static_cast<i32>(r[kRevDApf1]);
    const auto d_apf2 = static_cast<i32>(r[kRevDApf2]);
    for (usize c = 0U; c < 2U; ++c) {
        const i32 ms = RegBytes(r[kRevMLSame + c]);
        const i32 md = RegBytes(r[kRevMLDiff + c]);
        rp.v_in[c] = s16(r[kRevVLIn + c]);
        rp.m_same[c] = NormReverbOffset(ms, span);
        rp.m_same_prev[c] = NormReverbOffset(ms - 2, span);
        rp.d_same[c] = NormReverbOffset(RegBytes(r[kRevDLSame + c]), span);
        rp.m_diff[c] = NormReverbOffset(md, span);
        rp.m_diff_prev[c] = NormReverbOffset(md - 2, span);
        rp.d_diff_other[c] = NormReverbOffset(RegBytes(r[kRevDLDiff + (c ^ 1U)]), span);
        rp.m_comb[c][0] = NormReverbOffset(RegBytes(r[kRevMLComb1 + c]), span);
        rp.m_comb[c][1] = NormReverbOffset(RegBytes(r[kRevMLComb2 + c]), span);
        rp.m_comb[c][2] = NormReverbOffset(RegBytes(r[kRevMLComb3 + c]), span);
        rp.m_comb[c][kReverbComb3Idx] = NormReverbOffset(RegBytes(r[kRevMLComb4 + c]), span);
        rp.m_apf1[c] = NormReverbOffset(RegBytes(r[kRevMLApf1 + c]), span);
        rp.d_apf1[c] = NormReverbOffset((static_cast<i32>(r[kRevMLApf1 + c]) - d_apf1) << kAddrShift, span);
        rp.m_apf2[c] = NormReverbOffset(RegBytes(r[kRevMLApf2 + c]), span);
        rp.d_apf2[c] = NormReverbOffset((static_cast<i32>(r[kRevMLApf2 + c]) - d_apf2) << kAddrShift, span);
    }
    return rp;
}

namespace {
struct ReverbChannelPtrs {
    u8* m_same = nullptr;
    u8* m_same_prev = nullptr;
    const u8* d_same = nullptr;
    u8* m_diff = nullptr;
    u8* m_diff_prev = nullptr;
    const u8* d_diff_other = nullptr;
    std::array<const u8*, kReverbCombCount> m_comb{};
    const u8* d_apf1 = nullptr;
    u8* m_apf1 = nullptr;
    const u8* d_apf2 = nullptr;
    u8* m_apf2 = nullptr;
};

struct ReverbGains {
    i32 v_wall = 0;
    i32 v_iir = 0;
    i32 v_comb1 = 0;
    i32 v_comb2 = 0;
    i32 v_comb3 = 0;
    i32 v_comb4 = 0;
    i32 v_apf1 = 0;
    i32 v_apf2 = 0;
    i32 v_in = 0;
};

[[nodiscard]] inline u8* WrapReverbTap(u8* ram_base, i32 rel, i32 off, i32 span, u32& safe_pairs) noexcept {
    i32 w = rel + off;
    if (w >= span) {
        w -= span;
    }
    const auto avail = static_cast<u32>(span - w) >> 1U;
    safe_pairs = std::min(safe_pairs, avail);
    return ram_base + static_cast<u32>(w);
}

template <bool WriteEnabled>
[[nodiscard]] inline i16 StepReverbNetworkPtrs(const ReverbChannelPtrs& p, const ReverbGains& g, i32 ds, usize off,
                                               i32& wrote_or) noexcept {
    if constexpr (WriteEnabled) {
        const i32 v_in = Mul15Coeff(ds, g.v_in);
        const i32 sprev = LoadRamLeS16Ptr(p.m_same_prev + off);
        const i16 ms = psx::compat::Clamp16(
            Mul15Coeff(v_in + Mul15Coeff(LoadRamLeS16Ptr(p.d_same + off), g.v_wall) - sprev, g.v_iir) + sprev);
        StoreRamLeS16Ptr(p.m_same + off, ms);
        const i32 dprev = LoadRamLeS16Ptr(p.m_diff_prev + off);
        const i16 md = psx::compat::Clamp16(
            Mul15Coeff(v_in + Mul15Coeff(LoadRamLeS16Ptr(p.d_diff_other + off), g.v_wall) - dprev, g.v_iir) + dprev);
        StoreRamLeS16Ptr(p.m_diff + off, md);
        wrote_or |= static_cast<i32>(ms) | static_cast<i32>(md);
    }
    i32 comb = Mul15Coeff(LoadRamLeS16Ptr(p.m_comb[0] + off), g.v_comb1);
    comb += Mul15Coeff(LoadRamLeS16Ptr(p.m_comb[1] + off), g.v_comb2);
    comb += Mul15Coeff(LoadRamLeS16Ptr(p.m_comb[2] + off), g.v_comb3);
    comb += Mul15Coeff(LoadRamLeS16Ptr(p.m_comb[kReverbComb3Idx] + off), g.v_comb4);
    const i32 delayed1 = LoadRamLeS16Ptr(p.d_apf1 + off);
    const i32 next1 = comb - Mul15Coeff(delayed1, g.v_apf1);
    if constexpr (WriteEnabled) {
        const i16 a1w = psx::compat::Clamp16(next1);
        StoreRamLeS16Ptr(p.m_apf1 + off, a1w);
        wrote_or |= static_cast<i32>(a1w);
    }
    const i32 apf1 = Mul15Coeff(next1, g.v_apf1) + delayed1;
    const i32 delayed2 = LoadRamLeS16Ptr(p.d_apf2 + off);
    const i32 next2 = apf1 - Mul15Coeff(delayed2, g.v_apf2);
    if constexpr (WriteEnabled) {
        const i16 a2w = psx::compat::Clamp16(next2);
        StoreRamLeS16Ptr(p.m_apf2 + off, a2w);
        wrote_or |= static_cast<i32>(a2w);
    }
    return psx::compat::Clamp16(Mul15Coeff(next2, g.v_apf2) + delayed2);
}

[[nodiscard]] inline bool IsBufferAllZeroS16(const i16* data, usize count) noexcept {
    u32 acc = 0U;
    for (usize i = 0U; i < count; ++i) {
        acc |= static_cast<u16>(data[i]);
    }
    return acc == 0U;
}

[[nodiscard]] bool IsRamRangeAllZero(const u8* data, usize size) noexcept {
    usize offset = 0U;
    u64 acc = 0U;
    while (offset + sizeof(u64) <= size) {
        u64 word = 0U;
        std::memcpy(&word, data + offset, sizeof(word));
        acc |= word;
        offset += sizeof(u64);
    }
    while (offset < size) {
        acc |= data[offset];
        ++offset;
    }
    return acc == 0U;
}

[[nodiscard]] inline bool AreOutputRingsZero(const SPUReverbState& rev) noexcept {
    return IsBufferAllZeroS16(rev.output_ring[0].data(), kReverbOutSize) &&
           IsBufferAllZeroS16(rev.output_ring[1].data(), kReverbOutSize);
}

template <auto FirFn>
[[nodiscard]] inline i32 DownsampleFromHalf(const std::array<std::array<i16, kReverbInSize>, 2>& halves, u32 centre,
                                            u32 tap_parity) noexcept {
    const u32 first_slot = (centre - kReverbDownDelay) & kReverbInMask;
    const u32 start = first_slot >> 1U;
    const u32 center_slot = (centre & kReverbInMask) >> 1U;
    const i32 fir_acc = FirFn(&halves[tap_parity][start]);
    const i64 acc =
        (static_cast<i64>(halves[tap_parity ^ 1U][center_slot]) << kFractionBits) + static_cast<i64>(fir_acc);
    return psx::compat::Clamp16(static_cast<i32>(acc >> (kFractionBits + 1U)));
}

template <auto FirFn> [[nodiscard]] inline i32 UpsampleFromRing(const i16* ring, u32 t, bool on_output_frame) noexcept {
    if (on_output_frame) {
        return ring[(t - kReverbUpDelay) & kReverbOutMask];
    }
    const u32 start = (t - static_cast<u32>(kReverbUpTaps)) & kReverbOutMask;
    return psx::compat::Clamp16(FirFn(ring + start) >> kFractionBits);
}

inline void WriteInputHalfMirror(std::array<std::array<i16, kReverbInSize>, 2>& halves, u32 parity, u32 half_idx,
                                 i16 sample) noexcept {
    halves[parity][half_idx] = sample;
    halves[parity][half_idx + kReverbHalfSize] = sample;
}

inline void WriteOutputRingMirror(i16* ring, u32 out_idx, i16 value) noexcept {
    ring[out_idx] = value;
    ring[out_idx + kReverbOutSize] = value;
}

template <bool WriteEnabled>
void FillReverbChannelPtrs(u8* ram_base, i32 rel, i32 span, usize c, ReverbChannelPtrs& p, const auto& rp,
                           u32& safe_pairs) noexcept {
    if constexpr (WriteEnabled) {
        p.m_same = WrapReverbTap(ram_base, rel, rp.m_same[c], span, safe_pairs);
        p.m_same_prev = WrapReverbTap(ram_base, rel, rp.m_same_prev[c], span, safe_pairs);
        p.d_same = WrapReverbTap(ram_base, rel, rp.d_same[c], span, safe_pairs);
        p.m_diff = WrapReverbTap(ram_base, rel, rp.m_diff[c], span, safe_pairs);
        p.m_diff_prev = WrapReverbTap(ram_base, rel, rp.m_diff_prev[c], span, safe_pairs);
        p.d_diff_other = WrapReverbTap(ram_base, rel, rp.d_diff_other[c], span, safe_pairs);
    }
    for (usize k = 0U; k < kReverbCombCount; ++k) {
        p.m_comb[k] = WrapReverbTap(ram_base, rel, rp.m_comb[c][k], span, safe_pairs);
    }
    p.d_apf1 = WrapReverbTap(ram_base, rel, rp.d_apf1[c], span, safe_pairs);
    p.m_apf1 = WrapReverbTap(ram_base, rel, rp.m_apf1[c], span, safe_pairs);
    p.d_apf2 = WrapReverbTap(ram_base, rel, rp.d_apf2[c], span, safe_pairs);
    p.m_apf2 = WrapReverbTap(ram_base, rel, rp.m_apf2[c], span, safe_pairs);
}

template <bool WriteEnabled>
u32 PrepareReverbChannelPtrs(u8* ram_base, i32 rel, i32 span, u32 max_pairs, std::array<ReverbChannelPtrs, 2>& ptrs,
                             const auto& rp) noexcept {
    u32 safe_pairs = std::min(max_pairs, static_cast<u32>(span - rel) >> 1U);
    FillReverbChannelPtrs<WriteEnabled>(ram_base, rel, span, 0U, ptrs[0], rp, safe_pairs);
    FillReverbChannelPtrs<WriteEnabled>(ram_base, rel, span, 1U, ptrs[1], rp, safe_pairs);
    return safe_pairs;
}

template <bool WriteEnabled, bool ZeroInput, auto FirFn>
inline i16 StepReverbPairChannel(usize ch, u32 n, u32 h0, i16 in_sample_l, i16 in_sample_r,
                                 std::array<std::array<i16, kReverbInSize>, 2>& in_h0,
                                 std::array<std::array<i16, kReverbInSize>, 2>& in_h1, const ReverbChannelPtrs& p,
                                 const ReverbGains& g, usize off, i16* out_ring, u32& t_ch, i32& wrote_or) noexcept {
    if constexpr (!ZeroInput) {
        const auto parity = static_cast<u32>(ch);
        WriteInputHalfMirror(in_h0, parity, h0, in_sample_l);
        WriteInputHalfMirror(in_h1, parity, h0, in_sample_r);
    }
    i32 ds = 0;
    if constexpr (WriteEnabled && !ZeroInput) {
        ds = DownsampleFromHalf<FirFn>((ch == 0U) ? in_h0 : in_h1, n - kReverbDownDelay, static_cast<u32>(ch));
    }
    const i16 rev_out = StepReverbNetworkPtrs<WriteEnabled>(p, g, ds, off, wrote_or);
    WriteOutputRingMirror(out_ring, (t_ch++) & kReverbOutMask, rev_out);
    return rev_out;
}
} // namespace

template <bool WriteEnabled> i16 SPU::ReverbNetworkImpl(int ch, i32 input, const ReverbBlockParams& rp) {
    const auto c = static_cast<usize>(ch);
    const i32 rel = static_cast<i32>(m_reverb.cursor) - static_cast<i32>(rp.base);
    u32 unused_pairs = 1U;
    ReverbChannelPtrs p{};
    FillReverbChannelPtrs<WriteEnabled>(m_ram.data() + rp.base, rel, rp.span, c, p, rp, unused_pairs);
    const ReverbGains g{rp.v_wall,  rp.v_iir,  rp.v_comb1, rp.v_comb2, rp.v_comb3,
                        rp.v_comb4, rp.v_apf1, rp.v_apf2,  rp.v_in[c]};
    i32 wrote_or = 0;
    const i16 out = StepReverbNetworkPtrs<WriteEnabled>(p, g, input, 0U, wrote_or);
    if constexpr (WriteEnabled) {
        if (wrote_or != 0) {
            m_reverb_zero_base = static_cast<u32>(kSPURamSize);
            m_reverb_ram_scanned = false;
        }
    }
    return out;
}

i16 SPU::ReverbNetwork(int ch, i32 input, const ReverbBlockParams& rp) {
    return rp.write_enabled ? ReverbNetworkImpl<true>(ch, input, rp) : ReverbNetworkImpl<false>(ch, input, rp);
}

i32 SPU::ReverbDownsample(int ch, u32 centre, ReverbSimdKernel kernel) const {
    const auto c_idx = static_cast<usize>(ch);
    const u32 first_slot = (centre - kReverbDownDelay) & kReverbInMask;
    const u32 tap_parity = first_slot & 1U;
    const u32 start = first_slot >> 1U;
    const u32 center_slot = (centre & kReverbInMask) >> 1U;
    const i16* samples = &m_reverb.input_half[c_idx][tap_parity][start];
    const i32 fir_acc = GetSpuSimdOps(kernel).fir_dot20(samples);
    const i64 acc = (static_cast<i64>(m_reverb.input_half[c_idx][tap_parity ^ 1U][center_slot]) << kFractionBits) +
                    static_cast<i64>(fir_acc);
    return psx::compat::Clamp16(static_cast<i32>(acc >> (kFractionBits + 1U)));
}

i32 SPU::ReverbUpsample(int ch, bool on_output_frame, ReverbSimdKernel kernel) const {
    const auto c_idx = static_cast<usize>(ch);
    const u32 t = m_reverb.output_ticks[c_idx];
    if (on_output_frame) {
        return m_reverb.output_ring[c_idx][(t - kReverbUpDelay) & kReverbOutMask];
    }
    const u32 start = (t - static_cast<u32>(kReverbUpTaps)) & kReverbOutMask;
    const i16* samples = &m_reverb.output_ring[c_idx][start];
    return psx::compat::Clamp16(GetSpuSimdOps(kernel).fir_dot20(samples) >> kFractionBits);
}

std::pair<i32, i32> SPU::ReverbTick(i32 in_left, i32 in_right, const ReverbBlockParams& rp) {
    const u32 n = m_ticks;
    const int ch = static_cast<int>(n & 1U);
    const u32 parity = n & 1U;
    const u32 half_idx = (n >> 1U) & kReverbHalfMask;
    const auto s_left = static_cast<i16>(in_left);
    const auto s_right = static_cast<i16>(in_right);
    m_reverb.input_half[0][parity][half_idx] = s_left;
    m_reverb.input_half[0][parity][half_idx + kReverbHalfSize] = s_left;
    m_reverb.input_half[1][parity][half_idx] = s_right;
    m_reverb.input_half[1][parity][half_idx + kReverbHalfSize] = s_right;
    if ((s_left | s_right) != 0) {
        m_reverb_quiet_in = 0U;
        m_reverb_quiet_blocks = 0U;
        m_reverb_out_zero = false;
    }
    const i32 ds = rp.write_enabled ? ReverbDownsample(ch, n - kReverbDownDelay, rp.simd_kernel) : 0;
    const u32 slot = m_reverb.output_ticks[static_cast<usize>(ch)]++;
    const u32 out_idx = slot & kReverbOutMask;
    const i16 rev_out = ReverbNetwork(ch, ds, rp);
    m_reverb.output_ring[static_cast<usize>(ch)][out_idx] = rev_out;
    m_reverb.output_ring[static_cast<usize>(ch)][out_idx + kReverbOutSize] = rev_out;
    if (rev_out != 0) {
        m_reverb_out_zero = false;
    }
    if (ch == 1) {
        AdvanceReverbCursor(rp.base, 1U);
    }
    return {ReverbUpsample(0, ch == 1, rp.simd_kernel), ReverbUpsample(1, ch == 0, rp.simd_kernel)};
}

void SPU::ResetReverbCaches(u32 zero_base, u16 quiet_in, bool out_zero, bool ram_scanned) noexcept {
    m_reverb_zero_base = zero_base;
    m_reverb_quiet_in = quiet_in;
    m_reverb_quiet_blocks = 0U;
    m_reverb_out_zero = out_zero;
    m_reverb_ram_scanned = ram_scanned;
    if (m_studio_hd != nullptr) {
        m_studio_hd->Reset();
    }
}

void SPU::AdvanceReverbCursor(u32 base, u32 pairs) noexcept {
    const auto span = static_cast<u32>(kSPURamSize - base);
    const u32 rel = m_reverb.cursor - base;
    const u32 adv = (pairs * 2U) % span;
    const u32 next = rel + adv;
    m_reverb.cursor = base + ((next >= span) ? (next - span) : next);
}

void SPU::AdvanceDormantReverb(int block, const ReverbBlockParams& rp) noexcept {
    const auto count = static_cast<u32>(block);
    const u32 first_odd = m_ticks & 1U;
    const u32 even_ticks = (count + (first_odd ^ 1U)) >> 1U;
    const u32 odd_ticks = (count + first_odd) >> 1U;
    m_reverb.output_ticks[0] += even_ticks;
    m_reverb.output_ticks[1] += odd_ticks;
    if (odd_ticks > 0U) {
        AdvanceReverbCursor(rp.base, odd_ticks);
    }
    m_ticks += count;
}

bool SPU::TrySkipDormantReverb(i32* out_l, i32* out_r, int block, const ReverbBlockParams& rp, bool in_zero) noexcept {
    if (!in_zero || m_reverb_quiet_in < kReverbInSize) {
        return false;
    }
    if (!m_reverb_out_zero) {
        if (!AreOutputRingsZero(m_reverb)) {
            return false;
        }
        m_reverb_out_zero = true;
    }
    if (rp.base < m_reverb_zero_base) {
        if (m_reverb_ram_scanned || ++m_reverb_quiet_blocks < kReverbScanDelayBlocks) {
            return false;
        }
        if (!IsRamRangeAllZero(m_ram.data() + rp.base, kSPURamSize - rp.base)) {
            m_reverb_ram_scanned = true;
            return false;
        }
        m_reverb_zero_base = rp.base;
    }
    const auto bytes = static_cast<usize>(block) * sizeof(i32);
    psx::compat::MemorySet(out_l, 0, bytes);
    psx::compat::MemorySet(out_r, 0, bytes);
    AdvanceDormantReverb(block, rp);
    return true;
}

template <bool WriteEnabled, bool ZeroInput, auto FirFn>
i32 SPU::ReverbProcessChunk(usize pairs, const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                            const ReverbBlockParams& rp) noexcept {
    const i32 rel = static_cast<i32>(m_reverb.cursor) - static_cast<i32>(rp.base);
    std::array<ReverbChannelPtrs, 2> ptrs{};
    const u32 safe_pairs =
        PrepareReverbChannelPtrs<WriteEnabled>(m_ram.data() + rp.base, rel, rp.span, static_cast<u32>(pairs), ptrs, rp);
    const ReverbGains g0{rp.v_wall,  rp.v_iir,  rp.v_comb1, rp.v_comb2, rp.v_comb3,
                         rp.v_comb4, rp.v_apf1, rp.v_apf2,  rp.v_in[0]};
    const ReverbGains g1{rp.v_wall,  rp.v_iir,  rp.v_comb1, rp.v_comb2, rp.v_comb3,
                         rp.v_comb4, rp.v_apf1, rp.v_apf2,  rp.v_in[1]};
    i32 wrote_or = 0;
    i32 rev_out_or = 0;
    u32 n = m_ticks;
    for (u32 p = 0U; p < safe_pairs; ++p) {
        const usize i0 = static_cast<usize>(p) * 2U;
        const usize i1 = i0 + 1U;
        const u32 h0 = (n >> 1U) & kReverbHalfMask;
        const i16 rev0 = StepReverbPairChannel<WriteEnabled, ZeroInput, FirFn>(
            0U, n, h0, in_l[i0], in_r[i0], m_reverb.input_half[0], m_reverb.input_half[1], ptrs[0], g0, i0,
            m_reverb.output_ring[0].data(), m_reverb.output_ticks[0], wrote_or);
        out_l[i0] = UpsampleFromRing<FirFn>(m_reverb.output_ring[0].data(), m_reverb.output_ticks[0], false);
        out_r[i0] = UpsampleFromRing<FirFn>(m_reverb.output_ring[1].data(), m_reverb.output_ticks[1], true);
        ++n;
        const i16 rev1 = StepReverbPairChannel<WriteEnabled, ZeroInput, FirFn>(
            1U, n, h0, in_l[i1], in_r[i1], m_reverb.input_half[0], m_reverb.input_half[1], ptrs[1], g1, i0,
            m_reverb.output_ring[1].data(), m_reverb.output_ticks[1], wrote_or);
        out_l[i1] = UpsampleFromRing<FirFn>(m_reverb.output_ring[0].data(), m_reverb.output_ticks[0], true);
        out_r[i1] = UpsampleFromRing<FirFn>(m_reverb.output_ring[1].data(), m_reverb.output_ticks[1], false);
        ++n;
        rev_out_or |= static_cast<i32>(rev0) | static_cast<i32>(rev1);
    }
    if constexpr (WriteEnabled) {
        if (wrote_or != 0) {
            m_reverb_zero_base = static_cast<u32>(kSPURamSize);
            m_reverb_ram_scanned = false;
        }
    }
    m_reverb_out_zero = m_reverb_out_zero && (rev_out_or == 0);
    m_ticks = n;
    AdvanceReverbCursor(rp.base, safe_pairs);
    return static_cast<i32>(safe_pairs);
}

template <bool WriteEnabled, bool ZeroInput>
int SPU::ReverbProcessPairsScalar(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int pos, int block,
                                  const ReverbBlockParams& rp) noexcept {
    while (pos + 2 <= block) {
        const auto rem_pairs = static_cast<usize>(block - pos) >> 1U;
        pos += ReverbProcessChunk<WriteEnabled, ZeroInput, &ReverbFirDot20Scalar>(rem_pairs, in_l + pos, in_r + pos,
                                                                                  out_l + pos, out_r + pos, rp) *
               2;
    }
    return pos;
}

template <bool WriteEnabled, bool ZeroInput>
REVERB_TARGET_SSE2 int SPU::ReverbProcessPairsSse2(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int pos,
                                                   int block, const ReverbBlockParams& rp) noexcept {
    while (pos + 2 <= block) {
        const auto rem_pairs = static_cast<usize>(block - pos) >> 1U;
        pos += ReverbProcessChunk<WriteEnabled, ZeroInput, kSse2SimdOps.fir_dot20>(rem_pairs, in_l + pos, in_r + pos,
                                                                                   out_l + pos, out_r + pos, rp) *
               2;
    }
    return pos;
}

template <bool WriteEnabled, bool ZeroInput>
REVERB_TARGET_AVX2 int SPU::ReverbProcessPairsAvx2(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int pos,
                                                   int block, const ReverbBlockParams& rp) noexcept {
    while (pos + 2 <= block) {
        const auto rem_pairs = static_cast<usize>(block - pos) >> 1U;
        pos += ReverbProcessChunk<WriteEnabled, ZeroInput, kAvx2SimdOps.fir_dot20>(rem_pairs, in_l + pos, in_r + pos,
                                                                                   out_l + pos, out_r + pos, rp) *
               2;
    }
    return pos;
}

template <bool WriteEnabled, bool ZeroInput>
int SPU::ReverbProcessPairsNeon(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int pos, int block,
                                const ReverbBlockParams& rp) noexcept {
    while (pos + 2 <= block) {
        const auto rem_pairs = static_cast<usize>(block - pos) >> 1U;
        pos += ReverbProcessChunk<WriteEnabled, ZeroInput, kNeonSimdOps.fir_dot20>(rem_pairs, in_l + pos, in_r + pos,
                                                                                   out_l + pos, out_r + pos, rp) *
               2;
    }
    return pos;
}

constexpr usize kReverbDispatchModes = 4U;

const std::array<SPU::ReverbPairsFn, kReverbDispatchModes>& SPU::GetReverbPairsTable(ReverbSimdKernel kernel) noexcept {
    static constexpr std::array<ReverbPairsFn, kReverbDispatchModes> kScalarTable = {
        &SPU::ReverbProcessPairsScalar<false, false>,
        &SPU::ReverbProcessPairsScalar<false, true>,
        &SPU::ReverbProcessPairsScalar<true, false>,
        &SPU::ReverbProcessPairsScalar<true, true>,
    };
    static constexpr std::array<ReverbPairsFn, kReverbDispatchModes> kAvx2Table = {
        &SPU::ReverbProcessPairsAvx2<false, false>,
        &SPU::ReverbProcessPairsAvx2<false, true>,
        &SPU::ReverbProcessPairsAvx2<true, false>,
        &SPU::ReverbProcessPairsAvx2<true, true>,
    };
    static constexpr std::array<ReverbPairsFn, kReverbDispatchModes> kSse2Table = {
        &SPU::ReverbProcessPairsSse2<false, false>,
        &SPU::ReverbProcessPairsSse2<false, true>,
        &SPU::ReverbProcessPairsSse2<true, false>,
        &SPU::ReverbProcessPairsSse2<true, true>,
    };
    static constexpr std::array<ReverbPairsFn, kReverbDispatchModes> kNeonTable = {
        &SPU::ReverbProcessPairsNeon<false, false>,
        &SPU::ReverbProcessPairsNeon<false, true>,
        &SPU::ReverbProcessPairsNeon<true, false>,
        &SPU::ReverbProcessPairsNeon<true, true>,
    };
    switch (kernel) {
    case ReverbSimdKernel::Avx2:
        return kHasX86Simd ? kAvx2Table : kScalarTable;
    case ReverbSimdKernel::Sse2:
        return kHasX86Simd ? kSse2Table : kScalarTable;
    case ReverbSimdKernel::Neon:
        return kHasArmSimd ? kNeonTable : kScalarTable;
    case ReverbSimdKernel::Scalar:
    case ReverbSimdKernel::Auto:
    default:
        return kScalarTable;
    }
}

void SPU::ReverbProcessHardware(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int block,
                                const ReverbBlockParams& rp) {
    const auto count = static_cast<usize>(block);
    const bool in_zero = IsBufferAllZeroS16(in_l, count) && IsBufferAllZeroS16(in_r, count);
    if (TrySkipDormantReverb(out_l, out_r, block, rp, in_zero)) {
        return;
    }
    if (!in_zero) {
        m_reverb_quiet_in = 0U;
        m_reverb_quiet_blocks = 0U;
        m_reverb_out_zero = false;
    }
    int pos = 0;
    if ((m_ticks & 1U) != 0U && pos < block) {
        const auto [rl, rr] = ReverbTick(in_l[pos], in_r[pos], rp);
        out_l[pos] = rl;
        out_r[pos] = rr;
        ++m_ticks;
        ++pos;
    }
    const bool zero_in = in_zero && (m_reverb_quiet_in >= kReverbInSize);
    const std::array<ReverbPairsFn, kReverbDispatchModes>& dispatch = GetReverbPairsTable(rp.simd_kernel);
    const usize mode = (rp.write_enabled ? 2U : 0U) | (zero_in ? 1U : 0U);
    pos = (this->*dispatch[mode])(in_l, in_r, out_l, out_r, pos, block, rp);
    if (pos < block) {
        const auto [rl, rr] = ReverbTick(in_l[pos], in_r[pos], rp);
        out_l[pos] = rl;
        out_r[pos] = rr;
        ++m_ticks;
    }
    if (in_zero && m_reverb_quiet_in < kReverbInSize) {
        m_reverb_quiet_in = static_cast<u16>(std::min<u32>(kReverbInSize, m_reverb_quiet_in + static_cast<u32>(block)));
    }
}

template <typename InSample, typename OutSample>
void SPU::ReverbProcessStudioHdImpl(const InSample* in_l, const InSample* in_r, OutSample* out_l, OutSample* out_r,
                                    int block, const ReverbBlockParams& rp) noexcept {
    if (m_studio_hd == nullptr) {
        m_studio_hd.reset(new (std::nothrow) StudioHdReverbState());
    }
    if (m_studio_hd == nullptr) {
        if constexpr (std::is_same_v<InSample, i16>) {
            ReverbProcessHardware(in_l, in_r, out_l, out_r, block, rp);
        } else {
            std::fill_n(out_l, static_cast<usize>(block), OutSample{});
            std::fill_n(out_r, static_cast<usize>(block), OutSample{});
            AdvanceDormantReverb(block, rp);
        }
        return;
    }
    const float wall =
        std::min(1.0F, static_cast<float>(psx::compat::AbsInt(rp.v_wall)) * StudioHdReverbState::kInvInt16);
    const float iir =
        std::min(1.0F, static_cast<float>(psx::compat::AbsInt(rp.v_iir)) * StudioHdReverbState::kInvInt16);
    const float feedback = StudioHdReverbState::kFeedbackBase + (wall * StudioHdReverbState::kFeedbackRange);
    const float damp = StudioHdReverbState::kDampBase + ((1.0F - iir) * StudioHdReverbState::kDampRange);
    const float in_gain_l =
        rp.write_enabled
            ? (static_cast<float>(rp.v_in[0]) * StudioHdReverbState::kInvInt16 * StudioHdReverbState::kInputScale)
            : 0.0F;
    const float in_gain_r =
        rp.write_enabled
            ? (static_cast<float>(rp.v_in[1]) * StudioHdReverbState::kInvInt16 * StudioHdReverbState::kInputScale)
            : 0.0F;
    StudioHdReverbState& st = *m_studio_hd;
    constexpr u32 kStudioHdQuietWindow = 4096U;
    constexpr float kSilenceThreshold = 1e-7F;
    bool input_silent = true;
    if constexpr (std::is_same_v<InSample, i16>) {
        input_silent = (in_gain_l == 0.0F || IsBufferAllZeroS16(in_l, static_cast<usize>(block))) &&
                       (in_gain_r == 0.0F || IsBufferAllZeroS16(in_r, static_cast<usize>(block)));
    } else if (in_gain_l != 0.0F || in_gain_r != 0.0F) {
        for (int i = 0; i < block; ++i) {
            if (std::fabs(in_l[i] * in_gain_l) > kSilenceThreshold ||
                std::fabs(in_r[i] * in_gain_r) > kSilenceThreshold) {
                input_silent = false;
                break;
            }
        }
    }
    if (input_silent && st.quiet_samples >= kStudioHdQuietWindow) {
        std::fill_n(out_l, static_cast<usize>(block), OutSample{});
        std::fill_n(out_r, static_cast<usize>(block), OutSample{});
        AdvanceDormantReverb(block, rp);
        return;
    }
    float peak_out = 0.0F;
    for (int i = 0; i < block; ++i) {
        const float mono_l = static_cast<float>(in_l[i]) * in_gain_l;
        const float mono_r = static_cast<float>(in_r[i]) * in_gain_r;
        float wet_l = st.StepChannel(0U, mono_l, feedback, damp, rp.simd_kernel);
        float wet_r = st.StepChannel(1U, mono_r, feedback, damp, rp.simd_kernel);
        if constexpr (std::is_same_v<OutSample, float>) {
            // Reserve one state sample beyond each first allpass delay. Only
            // the return is filtered, so the decay and dry signal stay intact.
            static_assert(StudioHdReverbState::kApfLensR.front() < StudioHdReverbState::kMaxApfLen);
            wet_l = WetHighPass(wet_l, st.apf_buf[0].front().back());
            wet_r = WetHighPass(wet_r, st.apf_buf[1].front().back());
        }
        peak_out = std::max({peak_out, std::fabs(wet_l), std::fabs(wet_r)});
        if constexpr (std::is_same_v<OutSample, i32>) {
            constexpr float kScale = StudioHdReverbState::kOutputScale * StudioHdReverbState::kInt16Scale;
            out_l[i] = psx::compat::Clamp16(static_cast<i32>(wet_l * kScale));
            out_r[i] = psx::compat::Clamp16(static_cast<i32>(wet_r * kScale));
        } else {
            out_l[i] = wet_l * StudioHdReverbState::kOutputScale;
            out_r[i] = wet_r * StudioHdReverbState::kOutputScale;
        }
    }
    if (input_silent && peak_out < kSilenceThreshold) {
        st.quiet_samples = std::min(kStudioHdQuietWindow, st.quiet_samples + static_cast<u32>(block));
    } else {
        st.quiet_samples = 0U;
    }
    AdvanceDormantReverb(block, rp);
}

void SPU::ReverbProcessStudioHd(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int block,
                                const ReverbBlockParams& rp) noexcept {
    ReverbProcessStudioHdImpl(in_l, in_r, out_l, out_r, block, rp);
}

void SPU::ReverbProcessStudioHdFloat(const float* in_l, const float* in_r, float* out_l, float* out_r, int block,
                                     const ReverbBlockParams& rp) noexcept {
    ReverbProcessStudioHdImpl(in_l, in_r, out_l, out_r, block, rp);
}

void SPU::ReverbProcessBlock(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int block,
                             const ReverbBlockParams& rp) {
    if (m_reverb_quality == ReverbQuality::StudioHd) {
        ReverbProcessStudioHd(in_l, in_r, out_l, out_r, block, rp);
        return;
    }
    ReverbProcessHardware(in_l, in_r, out_l, out_r, block, rp);
}

// The SPU and output callback own independent delay lines. The first two planes
// hold interleaved audio and the third holds pending linked gain reduction.
void LimitStudioPeaks(std::span<float> stereo, std::span<float, kPeakHistory> history, u32 rate, float knee) noexcept {
    constexpr usize kRamp = kLookahead - kPeakTaps;
    const float release = std::exp(-1.0F / (kReleaseSeconds * static_cast<float>(rate)));
    std::array<float, (kBlockMaxFrames + kLookahead) * 2U> audio;
    std::array<float, kBlockMaxFrames + kLookahead> reduction;
    const auto delayed = history.first<2U * kLookahead>();
    const auto pending = history.last<kLookahead>();
    while (stereo.size() >= 2U) {
        const auto frames = std::min(stereo.size() / 2U, kBlockMaxFrames);
        std::ranges::copy(delayed, audio.begin());
        std::copy_n(stereo.begin(), 2U * frames, audio.begin() + 2U * kLookahead);
        std::ranges::copy(pending, reduction.begin());
        std::fill_n(reduction.begin() + kLookahead, frames, 0.0F);
        for (usize i = 0U; i < frames; ++i) {
            const float peak = StereoPeak(audio.data() + (i + kRamp + 1U) * 2U);
            if (peak > knee) {
                const float limited = SoftLimitOneScalar(peak, knee, kPeakCeiling - knee);
                const float depth = 1.0F - limited / peak;
                // Overlapping attacks take the deepest request, never compound.
                for (usize j = 1U; j <= kRamp; ++j) {
                    reduction[i + j] = std::max(reduction[i + j], depth * static_cast<float>(j) / kRamp);
                }
                for (usize j = kRamp + 1U; j <= kLookahead; ++j) {
                    reduction[i + j] = std::max(reduction[i + j], depth);
                }
            }
            const float gain = 1.0F - reduction[i];
            stereo[2U * i] = audio[2U * i] * gain;
            stereo[2U * i + 1U] = audio[2U * i + 1U] * gain;
            reduction[i + 1U] = std::max(reduction[i + 1U], FlushDenormalF(reduction[i] * release));
        }
        std::copy_n(audio.data() + 2U * frames, delayed.size(), delayed.begin());
        std::copy_n(reduction.data() + frames, pending.size(), pending.begin());
        stereo = stereo.subspan(frames * 2U);
    }
}

void PullStudioSamples(SPU& spu, std::span<i16> out, SPUCdPullFn cd_pull, float music_volume, float& depth, int& hold,
                       bool& armed) {
    // Sub-millisecond control steps keep SEQ and XA together. Restore the
    // configured music gain between pulls, including quality switches.
    constexpr usize kControlFrames = 32U;
    constexpr float kMaxReduction = 0.25F;
    while (out.size() >= 2U) {
        const auto count = static_cast<int>(std::min(out.size() / 2U, kControlFrames));
        const float gain = 1.0F - kMaxReduction * depth * depth * (3.0F - 2.0F * depth);
        spu.SetMusicVolume(music_volume * gain);
        s_effect_level = 0.0F;
        spu.PullSamples(out.data(), count, cd_pull);
        out = out.subspan(2U * static_cast<usize>(count));
        const float level = s_effect_level;
        constexpr float kImpact = 0.40F;
        constexpr float kRearm = 0.20F;
        constexpr float kAttackFrames = 0.022F * kSPUSampleRate;
        constexpr float kReleaseFrames = 0.460F * kSPUSampleRate;
        constexpr int kHoldFrames = static_cast<int>(0.100F * kSPUSampleRate);
        if (level < kRearm) {
            armed = true;
        }
        if (armed && level >= kImpact) {
            hold = kHoldFrames;
            armed = false;
        }
        if (hold > 0) {
            depth = std::min(1.0F, depth + static_cast<float>(count) / kAttackFrames);
            hold -= count;
        } else {
            depth = std::max(0.0F, depth - static_cast<float>(count) / kReleaseFrames);
        }
    }
    spu.SetMusicVolume(music_volume);
}

void SPU::ApplyMasteringFloat(float* interleaved_stereo, int frames) noexcept {
    if (frames <= 0) {
        return;
    }
    const auto frame_count = static_cast<usize>(frames);
    const ReverbSimdKernel kernel = ActiveReverbSimdKernel();
    ApplyDcBlockerScalar(interleaved_stereo, frame_count, m_dc_x_prev, m_dc_y_prev);
    const SpuSimdOps& simd = GetSpuSimdOps(kernel);
    simd.stereo_width(interleaved_stereo, frame_count, m_stereo_width);
    if (m_studio_hd == nullptr) {
        m_studio_hd.reset(new (std::nothrow) StudioHdReverbState());
        if (m_studio_hd == nullptr) {
            std::fill_n(interleaved_stereo, frame_count * 2U, 0.0F);
            return;
        }
    }
    // The left fourth comb ends before the mastering history. Sharing its
    // backing storage gives both delay lines the same reset/restore lifetime.
    static_assert(StudioHdReverbState::kCombLensL.back() + kPeakHistory <= StudioHdReverbState::kMaxCombLen);
    auto history = std::span(m_studio_hd->comb_buf.front().back()).last<kPeakHistory>();
    constexpr float kStudioKnee = 0.77F;
    LimitStudioPeaks({interleaved_stereo, frame_count * 2U}, history, kSPUSampleRate, kStudioKnee);

    // Score decoded non-music voices after ADSR, panning and the user's SFX bus.
    // Energy adds across simultaneous effects without cancellation from the bed.
    float power = 0.0F;
    auto effects = m_active_mask & ~m_music_voice_mask;
    while (effects != 0U) {
        const auto index = static_cast<usize>(std::countr_zero(effects));
        const auto& voice = m_voices[index];
        effects &= effects - 1U;
        int maximum = 0;
        for (const auto sample : std::span(m_voice_window[index]).subspan<kVoiceWindowPrefix, kAdpcmBlockSamples>()) {
            maximum = std::max(maximum, std::abs(static_cast<int>(sample)));
        }
        const int pan =
            std::max(std::abs(static_cast<int>(voice.vol_l.current)), std::abs(static_cast<int>(voice.vol_r.current)));
        const float level = (static_cast<float>(maximum) * kInvInt16F) * (static_cast<float>(pan) * kInvInt16F) *
                            (static_cast<float>(voice.env_level) * kInvInt16F);
        power += level * level;
    }
    s_effect_level = (m_regs[kRegSPUCnt] & kCntMuteSPU) != 0U
                         ? std::sqrt(power) * static_cast<float>(m_sfx_gain_q8) * kInvQ8F
                         : 0.0F;
}

ReverbSimdKernel ActiveReverbSimdKernel() noexcept {
    switch (psx::compat::ActiveSimdIsa()) {
    case psx::compat::SimdIsa::Avx2Fma:
    case psx::compat::SimdIsa::Avx2:
        return kHasX86Simd ? ReverbSimdKernel::Avx2 : ReverbSimdKernel::Scalar;
    case psx::compat::SimdIsa::Ssse3:
    case psx::compat::SimdIsa::Sse2:
        return kHasX86Simd ? ReverbSimdKernel::Sse2 : ReverbSimdKernel::Scalar;
    case psx::compat::SimdIsa::Neon:
        return kHasArmSimd ? ReverbSimdKernel::Neon : ReverbSimdKernel::Scalar;
    case psx::compat::SimdIsa::Scalar:
    default:
        return ReverbSimdKernel::Scalar;
    }
}

bool IsReverbSimdKernelSupported(ReverbSimdKernel kernel) noexcept {
    const core::CpuCapabilities& cpu = core::CpuFeatures();
    switch (kernel) {
    case ReverbSimdKernel::Auto:
    case ReverbSimdKernel::Scalar:
        return true;
    case ReverbSimdKernel::Sse2:
        return kHasX86Simd && cpu.has_sse2;
    case ReverbSimdKernel::Avx2:
        return kHasX86Simd && cpu.has_avx2;
    case ReverbSimdKernel::Neon:
        return kHasArmSimd && cpu.has_neon;
    }
    (void)cpu;
    return false;
}

i32 ReverbFirDot20ForTest(const i16* samples, ReverbSimdKernel kernel) noexcept {
    if (kernel == ReverbSimdKernel::Auto) {
        return GetSpuSimdOps(ActiveReverbSimdKernel()).fir_dot20(samples);
    }
    if (!IsReverbSimdKernelSupported(kernel)) {
        return ReverbFirDot20Scalar(samples);
    }
    return GetSpuSimdOps(kernel).fir_dot20(samples);
}

float Sinc8DotForTest(const i16* samples, const float* weights, ReverbSimdKernel kernel) noexcept {
    const ReverbSimdKernel resolved = (kernel == ReverbSimdKernel::Auto) ? ActiveReverbSimdKernel() : kernel;
    if (!IsReverbSimdKernelSupported(resolved)) {
        return Sinc8DotScalar(samples, weights);
    }
    return GetSpuSimdOps(resolved).sinc8_dot(samples, weights);
}

float CubicHermiteDotForTest(const i16* samples, float frac, ReverbSimdKernel kernel) noexcept {
    const ReverbSimdKernel resolved = (kernel == ReverbSimdKernel::Auto) ? ActiveReverbSimdKernel() : kernel;
    if (!IsReverbSimdKernelSupported(resolved)) {
        return CubicHermiteDotScalar(samples, frac);
    }
    return GetSpuSimdOps(resolved).cubic_hermite_dot(samples, frac);
}

void ApplyStereoWidthFloatForTest(float* interleaved_stereo, usize frames, float width,
                                  ReverbSimdKernel kernel) noexcept {
    const ReverbSimdKernel resolved = (kernel == ReverbSimdKernel::Auto) ? ActiveReverbSimdKernel() : kernel;
    if (!IsReverbSimdKernelSupported(resolved)) {
        ApplyStereoWidthScalar(interleaved_stereo, frames, width);
        return;
    }
    GetSpuSimdOps(resolved).stereo_width(interleaved_stereo, frames, width);
}

void ApplySoftLimiterFloatForTest(float* samples, usize count, ReverbSimdKernel kernel) noexcept {
    const ReverbSimdKernel resolved = (kernel == ReverbSimdKernel::Auto) ? ActiveReverbSimdKernel() : kernel;
    if (!IsReverbSimdKernelSupported(resolved)) {
        ApplySoftLimiterScalar(samples, count);
        return;
    }
    GetSpuSimdOps(resolved).soft_limiter(samples, count);
}

void ApplyDcBlockerFloatForTest(float* interleaved_stereo, usize frames, std::array<float, 2>& x_prev,
                                std::array<float, 2>& y_prev) noexcept {
    ApplyDcBlockerScalar(interleaved_stereo, frames, x_prev, y_prev);
}

} // namespace psx

bool StudioMixActive() noexcept {
    return psx::GlobalSPU().GetMixQuality() == psx::MixQuality::StudioFloat32;
}

void MasterStudioOutput(std::span<float> stereo, std::span<float, psx::kPeakHistory> history, u32 rate) noexcept {
    constexpr float kDeviceKnee = 0.84F;
    psx::LimitStudioPeaks(stereo, history, rate, kDeviceKnee);
}
