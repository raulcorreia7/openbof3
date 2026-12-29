#include <bof3/extras/studio_hd_reverb.hpp>
#include <engine/core/hardware_caps.hpp>

#include <algorithm>
#include <bit>
#include <cmath>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define BOF3_HD_SIMD_X86_ATTR 1
#else
  #define BOF3_HD_SIMD_X86_ATTR 0
#endif

#if defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #include <immintrin.h>
  #define BOF3_HD_SIMD_MSVC 1
#else
  #define BOF3_HD_SIMD_MSVC 0
#endif

#if defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
  #include <arm_neon.h>
  #define BOF3_HD_SIMD_NEON 1
#else
  #define BOF3_HD_SIMD_NEON 0
#endif

#if defined(__wasm_simd128__)
  #include <wasm_simd128.h>
  #define BOF3_HD_SIMD_WASM 1
#else
  #define BOF3_HD_SIMD_WASM 0
#endif

namespace bof3::extras {
namespace {

constexpr usize kFdnCh = StudioHdReverb::kLines;
constexpr usize kHalfCh = 4u;
constexpr usize kCh3 = 3u;
constexpr usize kCh4 = 4u;
constexpr usize kCh5 = 5u;
constexpr usize kCh6 = 6u;
constexpr usize kCh7 = 7u;
constexpr usize kDenormFlushPeriod = 32u;
constexpr usize kVelvetMask = StudioHdReverb::kMaxDelay - 1u;

constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;
constexpr f32 kHadamardNorm = 0.35355339f; // 1 / sqrt(8)
constexpr f32 kInvInt16 = 1.0f / 32768.0f;
constexpr f32 kInt16Scale = 32768.0f;
constexpr f32 kBaseFeedback = 0.72f;
constexpr f32 kBaseDamp = 0.32f;
constexpr f32 kVelvetGain = 0.12f;
constexpr f32 kOutputGain = 0.35f;
constexpr f32 kHdFeedbackMin = 0.1f;
constexpr f32 kHdFeedbackMax = 0.92f;
constexpr f32 kHdDampScale = 0.4f;
constexpr f32 kHdDampMin = 0.05f;
constexpr f32 kHdDampMax = 0.85f;
constexpr u32 kFloatExpMask = 0x7F800000u;

constexpr std::array<usize, kFdnCh> kDelayLens = {
    1187u, 1399u, 1621u, 1877u, 2143u, 2447u, 2791u, 3169u,
};
constexpr std::array<usize, StudioHdReverb::kVelvetTaps> kVelvetOffsets = {
    37u, 113u, 229u, 389u, 571u, 769u, 991u, 1237u,
};

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return ::core::ClampTo<i16>(value, kI16Min, kI16Max);
}

[[nodiscard]] inline f32 FlushDenormalScalar(f32 x) noexcept {
    return ::core::dsp::dsp_internal::FlushDenormal(x);
}

void ComputeParams(i16 v_wall, i16 v_iir, f32& feedback, f32& damp) noexcept {
    const f32 wall = std::min(1.0f, static_cast<f32>(std::abs(static_cast<i32>(v_wall))) * kInvInt16);
    const f32 iir = std::min(1.0f, static_cast<f32>(std::abs(static_cast<i32>(v_iir))) * kInvInt16);
    feedback = std::clamp(kBaseFeedback * (0.5f + 0.5f * wall), kHdFeedbackMin, kHdFeedbackMax);
    damp = std::clamp(kBaseDamp + kHdDampScale * (1.0f - iir), kHdDampMin, kHdDampMax);
}

inline void StepVelvetUnrolled(f32* velvet_buf, usize& velvet_pos, f32& velvet_lp, f32 in_l, f32 in_r, f32 damp,
                               f32 damp_inv, f32& er_l, f32& er_r) noexcept {
    velvet_lp = velvet_lp * damp + (0.5f * (in_l + in_r)) * damp_inv;
    velvet_buf[velvet_pos] = velvet_lp;
    const usize p = velvet_pos + StudioHdReverb::kMaxDelay;
    er_l = velvet_buf[(p - kVelvetOffsets[0]) & kVelvetMask] + velvet_buf[(p - kVelvetOffsets[2]) & kVelvetMask] -
           velvet_buf[(p - kVelvetOffsets[kCh4]) & kVelvetMask] - velvet_buf[(p - kVelvetOffsets[kCh6]) & kVelvetMask];
    er_r = -velvet_buf[(p - kVelvetOffsets[1]) & kVelvetMask] - velvet_buf[(p - kVelvetOffsets[kCh3]) & kVelvetMask] +
           velvet_buf[(p - kVelvetOffsets[kCh5]) & kVelvetMask] + velvet_buf[(p - kVelvetOffsets[kCh7]) & kVelvetMask];
    velvet_pos = (velvet_pos + 1u) & kVelvetMask;
}

struct ScalarPolicy {
    struct Vec {
        std::array<f32, kFdnCh> v{};
    };
    struct Constants {
        f32 feedback = 0.0f;
        f32 damp = 0.0f;
        f32 damp_inv = 1.0f;
    };

    static Constants MakeConstants(f32 feedback, f32 damp) noexcept { return {feedback, damp, 1.0f - damp}; }
    static Vec LoadState(const f32* src) noexcept {
        Vec r;
        for (usize i = 0u; i < kFdnCh; ++i) r.v[i] = src[i];
        return r;
    }
    static void StoreState(f32* dst, const Vec& x) noexcept {
        for (usize i = 0u; i < kFdnCh; ++i) dst[i] = x.v[i];
    }
    static Vec Gather8(f32* const ptrs[kFdnCh], usize k) noexcept {
        return Vec{{ptrs[0][k], ptrs[1][k], ptrs[2][k], ptrs[kCh3][k], ptrs[kCh4][k], ptrs[kCh5][k], ptrs[kCh6][k],
                    ptrs[kCh7][k]}};
    }
    static void Scatter8(f32* const ptrs[kFdnCh], usize k, const Vec& x) noexcept {
        for (usize i = 0u; i < kFdnCh; ++i) ptrs[i][k] = x.v[i];
    }
    static Vec FlushDenormal(Vec x, const Constants&) noexcept {
        for (f32& e : x.v) e = FlushDenormalScalar(e);
        return x;
    }
    static Vec StepFdn(const Vec& read, Vec& damp_state, f32 inj_l, f32 inj_r, const Constants& c) noexcept {
        std::array<f32, kFdnCh> m = read.v;
        for (usize step = 1u; step < kFdnCh; step <<= 1u) {
            for (usize i = 0u; i < kFdnCh; i += step * 2u) {
                for (usize j = 0u; j < step; ++j) {
                    const f32 a = m[i + j];
                    const f32 b = m[i + j + step];
                    m[i + j] = a + b;
                    m[i + j + step] = a - b;
                }
            }
        }
        Vec write{};
        for (usize i = 0u; i < kFdnCh; ++i) {
            const f32 damped = (m[i] * kHadamardNorm) * c.damp_inv + damp_state.v[i] * c.damp;
            damp_state.v[i] = damped;
            write.v[i] = (((i & 1u) == 0u) ? inj_l : inj_r) + damped * c.feedback;
        }
        return write;
    }
    static void SumStereo(const Vec& r, f32& sum_l, f32& sum_r) noexcept {
        sum_l = r.v[0] + r.v[2] + r.v[kCh4] + r.v[kCh6];
        sum_r = r.v[1] + r.v[kCh3] + r.v[kCh5] + r.v[kCh7];
    }
};

#if BOF3_HD_SIMD_X86_ATTR || BOF3_HD_SIMD_MSVC
struct Sse2Policy {
    struct Vec {
        __m128 lo;
        __m128 hi;
    };
    struct Constants {
        __m128 sign_pair;
        __m128 sign_quad;
        __m128 norm;
        __m128 damp;
        __m128 damp_inv;
        __m128 feedback;
        __m128i exp_mask;
        __m128i zero_i;
    };

  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2"), always_inline)) inline
  #endif
        static Constants MakeConstants(f32 feedback, f32 damp) noexcept {
        return {
            _mm_setr_ps(0.0f, -0.0f, 0.0f, -0.0f),
            _mm_setr_ps(0.0f, 0.0f, -0.0f, -0.0f),
            _mm_set1_ps(kHadamardNorm),
            _mm_set1_ps(damp),
            _mm_set1_ps(1.0f - damp),
            _mm_set1_ps(feedback),
            _mm_set1_epi32(static_cast<i32>(kFloatExpMask)),
            _mm_setzero_si128(),
        };
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2"), always_inline)) inline
  #endif
        static Vec LoadState(const f32* src) noexcept {
        return {_mm_load_ps(src), _mm_load_ps(src + kHalfCh)};
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2"), always_inline)) inline
  #endif
        static void StoreState(f32* dst, Vec x) noexcept {
        _mm_store_ps(dst, x.lo);
        _mm_store_ps(dst + kHalfCh, x.hi);
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2"), always_inline)) inline
  #endif
        static Vec Gather8(f32* const ptrs[kFdnCh], usize k) noexcept {
        return {
            _mm_setr_ps(ptrs[0][k], ptrs[1][k], ptrs[2][k], ptrs[kCh3][k]),
            _mm_setr_ps(ptrs[kCh4][k], ptrs[kCh5][k], ptrs[kCh6][k], ptrs[kCh7][k]),
        };
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2"), always_inline)) inline
  #endif
        static void Scatter8(f32* const ptrs[kFdnCh], usize k, Vec x) noexcept {
        _mm_store_ss(ptrs[0] + k, x.lo);
        _mm_store_ss(ptrs[1] + k, _mm_shuffle_ps(x.lo, x.lo, _MM_SHUFFLE(1, 1, 1, 1)));
        _mm_store_ss(ptrs[2] + k, _mm_movehl_ps(x.lo, x.lo));
        _mm_store_ss(ptrs[kCh3] + k, _mm_shuffle_ps(x.lo, x.lo, _MM_SHUFFLE(3, 3, 3, 3)));
        _mm_store_ss(ptrs[kCh4] + k, x.hi);
        _mm_store_ss(ptrs[kCh5] + k, _mm_shuffle_ps(x.hi, x.hi, _MM_SHUFFLE(1, 1, 1, 1)));
        _mm_store_ss(ptrs[kCh6] + k, _mm_movehl_ps(x.hi, x.hi));
        _mm_store_ss(ptrs[kCh7] + k, _mm_shuffle_ps(x.hi, x.hi, _MM_SHUFFLE(3, 3, 3, 3)));
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2"), always_inline)) inline
  #endif
        static __m128 FlushOne(__m128 v, const Constants& c) noexcept {
        const __m128i is_zero = _mm_cmpeq_epi32(_mm_and_si128(_mm_castps_si128(v), c.exp_mask), c.zero_i);
        return _mm_andnot_ps(_mm_castsi128_ps(is_zero), v);
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2"), always_inline)) inline
  #endif
        static Vec FlushDenormal(Vec x, const Constants& c) noexcept {
        return {FlushOne(x.lo, c), FlushOne(x.hi, c)};
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2"), always_inline)) inline
  #endif
        static Vec StepFdn(Vec r, Vec& damp_state, f32 inj_l, f32 inj_r, const Constants& c) noexcept {
        const __m128 s1_0 = _mm_add_ps(_mm_shuffle_ps(r.lo, r.lo, _MM_SHUFFLE(2, 2, 0, 0)),
                                       _mm_xor_ps(_mm_shuffle_ps(r.lo, r.lo, _MM_SHUFFLE(3, 3, 1, 1)), c.sign_pair));
        const __m128 s1_1 = _mm_add_ps(_mm_shuffle_ps(r.hi, r.hi, _MM_SHUFFLE(2, 2, 0, 0)),
                                       _mm_xor_ps(_mm_shuffle_ps(r.hi, r.hi, _MM_SHUFFLE(3, 3, 1, 1)), c.sign_pair));
        const __m128 s2_0 = _mm_add_ps(_mm_shuffle_ps(s1_0, s1_0, _MM_SHUFFLE(1, 0, 1, 0)),
                                       _mm_xor_ps(_mm_shuffle_ps(s1_0, s1_0, _MM_SHUFFLE(3, 2, 3, 2)), c.sign_quad));
        const __m128 s2_1 = _mm_add_ps(_mm_shuffle_ps(s1_1, s1_1, _MM_SHUFFLE(1, 0, 1, 0)),
                                       _mm_xor_ps(_mm_shuffle_ps(s1_1, s1_1, _MM_SHUFFLE(3, 2, 3, 2)), c.sign_quad));
        const __m128 m0 = _mm_mul_ps(_mm_add_ps(s2_0, s2_1), c.norm);
        const __m128 m1 = _mm_mul_ps(_mm_sub_ps(s2_0, s2_1), c.norm);
        const __m128 inj = _mm_setr_ps(inj_l, inj_r, inj_l, inj_r);
        damp_state.lo = _mm_add_ps(_mm_mul_ps(m0, c.damp_inv), _mm_mul_ps(damp_state.lo, c.damp));
        damp_state.hi = _mm_add_ps(_mm_mul_ps(m1, c.damp_inv), _mm_mul_ps(damp_state.hi, c.damp));
        return {
            _mm_add_ps(inj, _mm_mul_ps(damp_state.lo, c.feedback)),
            _mm_add_ps(inj, _mm_mul_ps(damp_state.hi, c.feedback)),
        };
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2"), always_inline)) inline
  #endif
        static void SumStereo(Vec r, f32& sum_l, f32& sum_r) noexcept {
        const __m128 sum = _mm_add_ps(r.lo, r.hi);
        const __m128 pair_sum = _mm_add_ps(sum, _mm_movehl_ps(sum, sum));
        sum_l = _mm_cvtss_f32(pair_sum);
        sum_r = _mm_cvtss_f32(_mm_shuffle_ps(pair_sum, pair_sum, _MM_SHUFFLE(1, 1, 1, 1)));
    }
};

struct Avx2Policy {
    using Vec = __m256;
    struct Constants {
        __m256 sign_pair;
        __m256 sign_quad;
        __m256 sign_half;
        __m256 norm;
        __m256 damp;
        __m256 damp_inv;
        __m256 feedback;
        __m256i exp_mask;
        __m256i zero_i;
    };

  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("avx2"), always_inline)) inline
  #endif
        static Constants MakeConstants(f32 feedback, f32 damp) noexcept {
        return {
            _mm256_setr_ps(0.0f, -0.0f, 0.0f, -0.0f, 0.0f, -0.0f, 0.0f, -0.0f),
            _mm256_setr_ps(0.0f, 0.0f, -0.0f, -0.0f, 0.0f, 0.0f, -0.0f, -0.0f),
            _mm256_setr_ps(0.0f, 0.0f, 0.0f, 0.0f, -0.0f, -0.0f, -0.0f, -0.0f),
            _mm256_set1_ps(kHadamardNorm),
            _mm256_set1_ps(damp),
            _mm256_set1_ps(1.0f - damp),
            _mm256_set1_ps(feedback),
            _mm256_set1_epi32(static_cast<i32>(kFloatExpMask)),
            _mm256_setzero_si256(),
        };
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("avx2"), always_inline)) inline
  #endif
        static Vec LoadState(const f32* src) noexcept {
        return _mm256_load_ps(src);
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("avx2"), always_inline)) inline
  #endif
        static void StoreState(f32* dst, Vec x) noexcept {
        _mm256_store_ps(dst, x);
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("avx2"), always_inline)) inline
  #endif
        static Vec Gather8(f32* const ptrs[kFdnCh], usize k) noexcept {
        return _mm256_setr_ps(ptrs[0][k], ptrs[1][k], ptrs[2][k], ptrs[kCh3][k], ptrs[kCh4][k], ptrs[kCh5][k],
                              ptrs[kCh6][k], ptrs[kCh7][k]);
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("avx2"), always_inline)) inline
  #endif
        static void Scatter8(f32* const ptrs[kFdnCh], usize k, Vec x) noexcept {
        const __m128 lo = _mm256_castps256_ps128(x);
        const __m128 hi = _mm256_extractf128_ps(x, 1);
        _mm_store_ss(ptrs[0] + k, lo);
        _mm_store_ss(ptrs[1] + k, _mm_shuffle_ps(lo, lo, _MM_SHUFFLE(1, 1, 1, 1)));
        _mm_store_ss(ptrs[2] + k, _mm_movehl_ps(lo, lo));
        _mm_store_ss(ptrs[kCh3] + k, _mm_shuffle_ps(lo, lo, _MM_SHUFFLE(3, 3, 3, 3)));
        _mm_store_ss(ptrs[kCh4] + k, hi);
        _mm_store_ss(ptrs[kCh5] + k, _mm_shuffle_ps(hi, hi, _MM_SHUFFLE(1, 1, 1, 1)));
        _mm_store_ss(ptrs[kCh6] + k, _mm_movehl_ps(hi, hi));
        _mm_store_ss(ptrs[kCh7] + k, _mm_shuffle_ps(hi, hi, _MM_SHUFFLE(3, 3, 3, 3)));
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("avx2"), always_inline)) inline
  #endif
        static Vec FlushDenormal(Vec v, const Constants& c) noexcept {
        const __m256i is_zero = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(v), c.exp_mask), c.zero_i);
        return _mm256_andnot_ps(_mm256_castsi256_ps(is_zero), v);
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("avx2"), always_inline)) inline
  #endif
        static Vec StepFdn(Vec r, Vec& damp_state, f32 inj_l, f32 inj_r, const Constants& c) noexcept {
        // 8-channel parallel Hadamard butterfly using sign-bit XOR and hoisted constants.
        const __m256 s1 = _mm256_add_ps(_mm256_moveldup_ps(r), _mm256_xor_ps(_mm256_movehdup_ps(r), c.sign_pair));
        const __m256 s2 = _mm256_add_ps(_mm256_permute_ps(s1, _MM_SHUFFLE(1, 0, 1, 0)),
                                        _mm256_xor_ps(_mm256_permute_ps(s1, _MM_SHUFFLE(3, 2, 3, 2)), c.sign_quad));
        const __m256 lo = _mm256_permute2f128_ps(s2, s2, 0x00);
        const __m256 hi = _mm256_permute2f128_ps(s2, s2, 0x11);
        const __m256 mixed = _mm256_mul_ps(_mm256_add_ps(lo, _mm256_xor_ps(hi, c.sign_half)), c.norm);
        const __m256 inj = _mm256_setr_ps(inj_l, inj_r, inj_l, inj_r, inj_l, inj_r, inj_l, inj_r);
        damp_state = _mm256_add_ps(_mm256_mul_ps(mixed, c.damp_inv), _mm256_mul_ps(damp_state, c.damp));
        return _mm256_add_ps(inj, _mm256_mul_ps(damp_state, c.feedback));
    }
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("avx2"), always_inline)) inline
  #endif
        static void SumStereo(Vec r, f32& sum_l, f32& sum_r) noexcept {
        const __m128 sum4 = _mm_add_ps(_mm256_castps256_ps128(r), _mm256_extractf128_ps(r, 1));
        const __m128 sum2 = _mm_add_ps(sum4, _mm_movehl_ps(sum4, sum4));
        sum_l = _mm_cvtss_f32(sum2);
        sum_r = _mm_cvtss_f32(_mm_shuffle_ps(sum2, sum2, _MM_SHUFFLE(1, 1, 1, 1)));
    }
};
#endif // BOF3_HD_SIMD_X86_ATTR || BOF3_HD_SIMD_MSVC

#if BOF3_HD_SIMD_NEON || BOF3_HD_SIMD_WASM
template <typename Policy> void Scatter8ViaStore(f32* const ptrs[kFdnCh], usize k, typename Policy::Vec x) noexcept {
    alignas(16) f32 lanes[kFdnCh];
    Policy::StoreState(lanes, x);
    for (usize i = 0u; i < kFdnCh; ++i) ptrs[i][k] = lanes[i];
}
#endif

#if BOF3_HD_SIMD_NEON
struct NeonPolicy {
    struct Vec {
        float32x4_t lo;
        float32x4_t hi;
    };
    struct Constants {
        float32x4_t norm;
        float32x4_t damp;
        float32x4_t damp_inv;
        float32x4_t feedback;
        uint32x4_t exp_mask;
        uint32x4_t zero_u;
    };

    static Constants MakeConstants(f32 feedback, f32 damp) noexcept {
        return {vdupq_n_f32(kHadamardNorm), vdupq_n_f32(damp),          vdupq_n_f32(1.0f - damp),
                vdupq_n_f32(feedback),      vdupq_n_u32(kFloatExpMask), vdupq_n_u32(0u)};
    }
    static Vec LoadState(const f32* src) noexcept { return {vld1q_f32(src), vld1q_f32(src + kHalfCh)}; }
    static void StoreState(f32* dst, Vec x) noexcept {
        vst1q_f32(dst, x.lo);
        vst1q_f32(dst + kHalfCh, x.hi);
    }
    static Vec Gather8(f32* const ptrs[kFdnCh], usize k) noexcept {
        const f32 a[4] = {ptrs[0][k], ptrs[1][k], ptrs[2][k], ptrs[3][k]};
        const f32 b[4] = {ptrs[4][k], ptrs[5][k], ptrs[6][k], ptrs[7][k]};
        return {vld1q_f32(a), vld1q_f32(b)};
    }
    static void Scatter8(f32* const ptrs[kFdnCh], usize k, Vec x) noexcept { Scatter8ViaStore<NeonPolicy>(ptrs, k, x); }
    static float32x4_t FlushOne(float32x4_t v, const Constants& c) noexcept {
        const uint32x4_t nz = vmvnq_u32(vceqq_u32(vandq_u32(vreinterpretq_u32_f32(v), c.exp_mask), c.zero_u));
        return vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(v), nz));
    }
    static Vec FlushDenormal(Vec x, const Constants& c) noexcept { return {FlushOne(x.lo, c), FlushOne(x.hi, c)}; }
    static float32x4_t Hadamard4(float32x4_t v) noexcept {
        const float32x4x2_t tr = vtrnq_f32(v, v);
        const float32x4_t p_add = vaddq_f32(tr.val[0], vrev64q_f32(v));
        const float32x4_t p_sub = vsubq_f32(tr.val[0], vrev64q_f32(v));
        const float32x4_t s1 = vcombine_f32(vtrn_f32(vget_low_f32(p_add), vget_low_f32(p_sub)).val[0],
                                            vtrn_f32(vget_high_f32(p_add), vget_high_f32(p_sub)).val[0]);
        const float32x2_t lo = vget_low_f32(s1);
        const float32x2_t hi = vget_high_f32(s1);
        return vcombine_f32(vadd_f32(lo, hi), vsub_f32(lo, hi));
    }
    static Vec StepFdn(Vec r, Vec& damp_state, f32 inj_l, f32 inj_r, const Constants& c) noexcept {
        const float32x4_t s2_0 = Hadamard4(r.lo);
        const float32x4_t s2_1 = Hadamard4(r.hi);
        const float32x4_t m0 = vmulq_f32(vaddq_f32(s2_0, s2_1), c.norm);
        const float32x4_t m1 = vmulq_f32(vsubq_f32(s2_0, s2_1), c.norm);
        const f32 inj_arr[4] = {inj_l, inj_r, inj_l, inj_r};
        const float32x4_t inj = vld1q_f32(inj_arr);
        damp_state.lo = vmlaq_f32(vmulq_f32(m0, c.damp_inv), damp_state.lo, c.damp);
        damp_state.hi = vmlaq_f32(vmulq_f32(m1, c.damp_inv), damp_state.hi, c.damp);
        return {vmlaq_f32(inj, damp_state.lo, c.feedback), vmlaq_f32(inj, damp_state.hi, c.feedback)};
    }
    static void SumStereo(Vec r, f32& sum_l, f32& sum_r) noexcept {
        const float32x4_t s = vaddq_f32(r.lo, r.hi);
        const float32x2_t pair = vadd_f32(vget_low_f32(s), vget_high_f32(s));
        sum_l = vget_lane_f32(pair, 0);
        sum_r = vget_lane_f32(pair, 1);
    }
};
#endif // BOF3_HD_SIMD_NEON

#if BOF3_HD_SIMD_WASM
struct WasmPolicy {
    struct Vec {
        v128_t lo;
        v128_t hi;
    };
    struct Constants {
        v128_t sign_pair;
        v128_t sign_quad;
        v128_t norm;
        v128_t damp;
        v128_t damp_inv;
        v128_t feedback;
        v128_t exp_mask;
        v128_t zero_i;
    };

    static Constants MakeConstants(f32 feedback, f32 damp) noexcept {
        return {
            wasm_f32x4_make(0.0f, -0.0f, 0.0f, -0.0f),
            wasm_f32x4_make(0.0f, 0.0f, -0.0f, -0.0f),
            wasm_f32x4_splat(kHadamardNorm),
            wasm_f32x4_splat(damp),
            wasm_f32x4_splat(1.0f - damp),
            wasm_f32x4_splat(feedback),
            wasm_u32x4_splat(kFloatExpMask),
            wasm_i32x4_splat(0),
        };
    }
    static Vec LoadState(const f32* src) noexcept { return {wasm_v128_load(src), wasm_v128_load(src + kHalfCh)}; }
    static void StoreState(f32* dst, Vec x) noexcept {
        wasm_v128_store(dst, x.lo);
        wasm_v128_store(dst + kHalfCh, x.hi);
    }
    static Vec Gather8(f32* const ptrs[kFdnCh], usize k) noexcept {
        return {
            wasm_f32x4_make(ptrs[0][k], ptrs[1][k], ptrs[2][k], ptrs[3][k]),
            wasm_f32x4_make(ptrs[4][k], ptrs[5][k], ptrs[6][k], ptrs[7][k]),
        };
    }
    static void Scatter8(f32* const ptrs[kFdnCh], usize k, Vec x) noexcept { Scatter8ViaStore<WasmPolicy>(ptrs, k, x); }
    static v128_t FlushOne(v128_t v, const Constants& c) noexcept {
        return wasm_v128_andnot(v, wasm_i32x4_eq(wasm_v128_and(v, c.exp_mask), c.zero_i));
    }
    static Vec FlushDenormal(Vec x, const Constants& c) noexcept { return {FlushOne(x.lo, c), FlushOne(x.hi, c)}; }
    static Vec StepFdn(Vec r, Vec& damp_state, f32 inj_l, f32 inj_r, const Constants& c) noexcept {
        const v128_t s1_0 = wasm_f32x4_add(wasm_i32x4_shuffle(r.lo, r.lo, 0, 0, 2, 2),
                                           wasm_v128_xor(wasm_i32x4_shuffle(r.lo, r.lo, 1, 1, 3, 3), c.sign_pair));
        const v128_t s1_1 = wasm_f32x4_add(wasm_i32x4_shuffle(r.hi, r.hi, 0, 0, 2, 2),
                                           wasm_v128_xor(wasm_i32x4_shuffle(r.hi, r.hi, 1, 1, 3, 3), c.sign_pair));
        const v128_t s2_0 = wasm_f32x4_add(wasm_i32x4_shuffle(s1_0, s1_0, 0, 1, 0, 1),
                                           wasm_v128_xor(wasm_i32x4_shuffle(s1_0, s1_0, 2, 3, 2, 3), c.sign_quad));
        const v128_t s2_1 = wasm_f32x4_add(wasm_i32x4_shuffle(s1_1, s1_1, 0, 1, 0, 1),
                                           wasm_v128_xor(wasm_i32x4_shuffle(s1_1, s1_1, 2, 3, 2, 3), c.sign_quad));
        const v128_t m0 = wasm_f32x4_mul(wasm_f32x4_add(s2_0, s2_1), c.norm);
        const v128_t m1 = wasm_f32x4_mul(wasm_f32x4_sub(s2_0, s2_1), c.norm);
        const v128_t inj = wasm_f32x4_make(inj_l, inj_r, inj_l, inj_r);
        damp_state.lo = wasm_f32x4_add(wasm_f32x4_mul(m0, c.damp_inv), wasm_f32x4_mul(damp_state.lo, c.damp));
        damp_state.hi = wasm_f32x4_add(wasm_f32x4_mul(m1, c.damp_inv), wasm_f32x4_mul(damp_state.hi, c.damp));
        return {
            wasm_f32x4_add(inj, wasm_f32x4_mul(damp_state.lo, c.feedback)),
            wasm_f32x4_add(inj, wasm_f32x4_mul(damp_state.hi, c.feedback)),
        };
    }
    static void SumStereo(Vec r, f32& sum_l, f32& sum_r) noexcept {
        const v128_t s = wasm_f32x4_add(r.lo, r.hi);
        const v128_t pair = wasm_f32x4_add(s, wasm_i32x4_shuffle(s, s, 2, 3, 2, 3));
        sum_l = wasm_f32x4_extract_lane(pair, 0);
        sum_r = wasm_f32x4_extract_lane(pair, 1);
    }
};
#endif // BOF3_HD_SIMD_WASM

} // namespace

// Policy-parameterized FDN executor (friend of StudioHdReverb); collapses single-frame and block loops.
#define BOF3_HD_DEFINE_EXECUTORS(StepName, BlockName)                                                                  \
    template <typename Policy>                                                                                         \
    BOF3_HD_TARGET_ATTR static void StepName(StudioHdReverb& st, f32 in_l, f32 in_r, f32 feedback, f32 damp,           \
                                             f32& out_l, f32& out_r) noexcept {                                        \
        const auto c = Policy::MakeConstants(feedback, damp);                                                          \
        f32 er_l = 0.0f;                                                                                               \
        f32 er_r = 0.0f;                                                                                               \
        StepVelvetUnrolled(st.m_velvet_buf.data(), st.m_velvet_pos, st.m_velvet_lp, in_l, in_r, damp, 1.0f - damp,     \
                           er_l, er_r);                                                                                \
        st.m_velvet_lp = FlushDenormalScalar(st.m_velvet_lp);                                                          \
        f32* ptrs[kFdnCh];                                                                                             \
        for (usize i = 0u; i < kFdnCh; ++i) ptrs[i] = st.m_delay_buf[i].data() + st.m_write_pos[i];                    \
        auto damp_state = Policy::LoadState(st.m_damp_state.data());                                                   \
        const auto read = Policy::Gather8(ptrs, 0u);                                                                   \
        auto write_vals = Policy::StepFdn(read, damp_state, in_l + er_l * kVelvetGain, in_r + er_r * kVelvetGain, c);  \
        damp_state = Policy::FlushDenormal(damp_state, c);                                                             \
        write_vals = Policy::FlushDenormal(write_vals, c);                                                             \
        Policy::StoreState(st.m_damp_state.data(), damp_state);                                                        \
        Policy::Scatter8(ptrs, 0u, write_vals);                                                                        \
        for (usize i = 0u; i < kFdnCh; ++i) {                                                                          \
            const usize next = st.m_write_pos[i] + 1u;                                                                 \
            st.m_write_pos[i] = (next >= kDelayLens[i]) ? 0u : next;                                                   \
        }                                                                                                              \
        f32 sum_l = 0.0f;                                                                                              \
        f32 sum_r = 0.0f;                                                                                              \
        Policy::SumStereo(read, sum_l, sum_r);                                                                         \
        out_l = (sum_l + er_l * kVelvetGain) * kOutputGain;                                                            \
        out_r = (sum_r + er_r * kVelvetGain) * kOutputGain;                                                            \
    }                                                                                                                  \
    template <typename Policy>                                                                                         \
    BOF3_HD_TARGET_ATTR static void BlockName(StudioHdReverb& st, const i16* in_l, const i16* in_r, i32* out_l,        \
                                              i32* out_r, u32 frames, i16 v_wall, i16 v_iir) noexcept {                \
        f32 feedback = 0.0f;                                                                                           \
        f32 damp = 0.0f;                                                                                               \
        ComputeParams(v_wall, v_iir, feedback, damp);                                                                  \
        const f32 damp_inv = 1.0f - damp;                                                                              \
        const auto c = Policy::MakeConstants(feedback, damp);                                                          \
        auto damp_state = Policy::LoadState(st.m_damp_state.data());                                                   \
        f32 velvet_lp = st.m_velvet_lp;                                                                                \
        usize velvet_pos = st.m_velvet_pos;                                                                            \
        f32* const velvet_buf = st.m_velvet_buf.data();                                                                \
        usize pos = 0u;                                                                                                \
        usize flush_rem = kDenormFlushPeriod;                                                                          \
        while (pos < frames) {                                                                                         \
            usize safe = std::min<usize>(frames - pos, flush_rem);                                                     \
            f32* ptrs[kFdnCh];                                                                                         \
            for (usize ch = 0u; ch < kFdnCh; ++ch) {                                                                   \
                const usize wp = st.m_write_pos[ch];                                                                   \
                ptrs[ch] = st.m_delay_buf[ch].data() + wp;                                                             \
                safe = std::min(safe, kDelayLens[ch] - wp);                                                            \
            }                                                                                                          \
            for (usize k = 0u; k < safe; ++k) {                                                                        \
                const f32 fl = static_cast<f32>(in_l[pos + k]) * kInvInt16;                                            \
                const f32 fr = static_cast<f32>(in_r[pos + k]) * kInvInt16;                                            \
                f32 er_l = 0.0f;                                                                                       \
                f32 er_r = 0.0f;                                                                                       \
                StepVelvetUnrolled(velvet_buf, velvet_pos, velvet_lp, fl, fr, damp, damp_inv, er_l, er_r);             \
                const auto read = Policy::Gather8(ptrs, k);                                                            \
                const auto write_vals =                                                                                \
                    Policy::StepFdn(read, damp_state, fl + er_l * kVelvetGain, fr + er_r * kVelvetGain, c);            \
                Policy::Scatter8(ptrs, k, write_vals);                                                                 \
                f32 sum_l = 0.0f;                                                                                      \
                f32 sum_r = 0.0f;                                                                                      \
                Policy::SumStereo(read, sum_l, sum_r);                                                                 \
                f32 wet_l = st.m_wet_hpf_l.Process((sum_l + er_l * kVelvetGain) * kOutputGain);                        \
                f32 wet_r = st.m_wet_hpf_r.Process((sum_r + er_r * kVelvetGain) * kOutputGain);                        \
                if (st.m_tail_ducker.IsActive() || st.m_tail_duck_target < 1.0f || st.m_tail_duck_gain < 0.9999f) {    \
                    const f32 env_duck = st.m_tail_ducker.Step();                                                      \
                    st.m_tail_duck_gain =                                                                              \
                        FlushDenormalScalar(st.m_tail_duck_target +                                                    \
                                            (st.m_tail_duck_gain - st.m_tail_duck_target) * st.m_tail_duck_smooth);    \
                    const f32 tail_scale = std::min(env_duck, st.m_tail_duck_gain);                                    \
                    wet_l *= tail_scale;                                                                               \
                    wet_r *= tail_scale;                                                                               \
                }                                                                                                      \
                out_l[pos + k] = Clamp16(static_cast<i32>(wet_l * kInt16Scale));                                       \
                out_r[pos + k] = Clamp16(static_cast<i32>(wet_r * kInt16Scale));                                       \
            }                                                                                                          \
            for (usize ch = 0u; ch < kFdnCh; ++ch) {                                                                   \
                const usize next = st.m_write_pos[ch] + safe;                                                          \
                st.m_write_pos[ch] = (next >= kDelayLens[ch]) ? 0u : next;                                             \
            }                                                                                                          \
            pos += safe;                                                                                               \
            flush_rem -= safe;                                                                                         \
            if (flush_rem == 0u) {                                                                                     \
                damp_state = Policy::FlushDenormal(damp_state, c);                                                     \
                velvet_lp = FlushDenormalScalar(velvet_lp);                                                            \
                flush_rem = kDenormFlushPeriod;                                                                        \
            }                                                                                                          \
        }                                                                                                              \
        damp_state = Policy::FlushDenormal(damp_state, c);                                                             \
        Policy::StoreState(st.m_damp_state.data(), damp_state);                                                        \
        st.m_velvet_lp = FlushDenormalScalar(velvet_lp);                                                               \
        st.m_velvet_pos = velvet_pos;                                                                                  \
    }

struct StudioHdSimdOps {
#define BOF3_HD_TARGET_ATTR
    BOF3_HD_DEFINE_EXECUTORS(StepBody, BlockBody)
#undef BOF3_HD_TARGET_ATTR
#if BOF3_HD_SIMD_X86_ATTR
  #define BOF3_HD_TARGET_ATTR __attribute__((target("sse2")))
    BOF3_HD_DEFINE_EXECUTORS(StepBodySse2, BlockBodySse2)
  #undef BOF3_HD_TARGET_ATTR
  #define BOF3_HD_TARGET_ATTR __attribute__((target("avx2")))
    BOF3_HD_DEFINE_EXECUTORS(StepBodyAvx2, BlockBodyAvx2)
  #undef BOF3_HD_TARGET_ATTR
#endif
};

#undef BOF3_HD_DEFINE_EXECUTORS

namespace {

using StepFn = void (*)(StudioHdReverb&, f32, f32, f32, f32, f32&, f32&) noexcept;
using BlockFn = void (*)(StudioHdReverb&, const i16*, const i16*, i32*, i32*, u32, i16, i16) noexcept;

struct StudioHdDispatch {
    StepFn step;
    BlockFn block;
    cstr name;
};

StudioHdDispatch SelectStudioHdDispatch() noexcept {
#if BOF3_HD_SIMD_X86_ATTR
    const ::core::CpuCapabilities& caps = ::core::CpuFeatures();
    if (caps.has_avx2) {
        return {&StudioHdSimdOps::StepBodyAvx2<Avx2Policy>, &StudioHdSimdOps::BlockBodyAvx2<Avx2Policy>, "CPU/AVX2"};
    }
    if (caps.has_sse2) {
        return {&StudioHdSimdOps::StepBodySse2<Sse2Policy>, &StudioHdSimdOps::BlockBodySse2<Sse2Policy>, "CPU/SSE2"};
    }
#elif BOF3_HD_SIMD_MSVC
    const ::core::CpuCapabilities& caps = ::core::CpuFeatures();
    if (caps.has_avx2) {
        return {&StudioHdSimdOps::StepBody<Avx2Policy>, &StudioHdSimdOps::BlockBody<Avx2Policy>, "CPU/AVX2"};
    }
    if (caps.has_sse2) {
        return {&StudioHdSimdOps::StepBody<Sse2Policy>, &StudioHdSimdOps::BlockBody<Sse2Policy>, "CPU/SSE2"};
    }
#elif BOF3_HD_SIMD_NEON
    return {&StudioHdSimdOps::StepBody<NeonPolicy>, &StudioHdSimdOps::BlockBody<NeonPolicy>, "CPU/NEON"};
#elif BOF3_HD_SIMD_WASM
    return {&StudioHdSimdOps::StepBody<WasmPolicy>, &StudioHdSimdOps::BlockBody<WasmPolicy>, "WASM/SIMD128"};
#endif
    return {&StudioHdSimdOps::StepBody<ScalarPolicy>, &StudioHdSimdOps::BlockBody<ScalarPolicy>, "Portable"};
}

const StudioHdDispatch& ActiveDispatch() noexcept {
    static const StudioHdDispatch k_dispatch = SelectStudioHdDispatch();
    return k_dispatch;
}

} // namespace

void PriorityDuckingEnvelope::Configure(f32 sample_rate_hz) noexcept {
    constexpr f32 kMsToSec = 0.001f;
    m_sample_rate_hz = std::max(sample_rate_hz, 1.0f);
    m_high_attack_coeff = ::core::dsp::dsp_internal::ComputeExpCoeff(kHighAttackMs, m_sample_rate_hz);
    m_high_release_coeff = ::core::dsp::dsp_internal::ComputeExpCoeff(kHighReleaseMs, m_sample_rate_hz);
    m_normal_attack_coeff = ::core::dsp::dsp_internal::ComputeExpCoeff(kNormalAttackMs, m_sample_rate_hz);
    m_normal_release_coeff = ::core::dsp::dsp_internal::ComputeExpCoeff(kNormalReleaseMs, m_sample_rate_hz);
    m_high_hold_frames = static_cast<u32>(std::max(1.0f, std::round(m_sample_rate_hz * (kHighHoldMs * kMsToSec))));
    m_normal_hold_frames = static_cast<u32>(std::max(1.0f, std::round(m_sample_rate_hz * (kNormalHoldMs * kMsToSec))));
    if (m_attack_coeff <= 0.0f) m_attack_coeff = m_high_attack_coeff;
    if (m_release_coeff <= 0.0f) m_release_coeff = m_high_release_coeff;
}

void PriorityDuckingEnvelope::Reset() noexcept {
    m_gain = 1.0f;
    m_target_gain = 1.0f;
    m_hold_frames = 0u;
    m_attack_coeff = m_high_attack_coeff;
    m_release_coeff = m_high_release_coeff;
}

void PriorityDuckingEnvelope::Trigger(AudioCuePriority priority) noexcept {
    if (priority == AudioCuePriority::Low || priority == AudioCuePriority::Cull) return;
    if (priority == AudioCuePriority::High) {
        m_target_gain = std::min(m_target_gain, kHighDuckGain);
        m_attack_coeff = m_high_attack_coeff;
        m_release_coeff = m_high_release_coeff;
        m_hold_frames = std::max(m_hold_frames, m_high_hold_frames);
        return;
    }
    if (m_hold_frames == 0u || m_target_gain > kNormalDuckGain) {
        m_target_gain = kNormalDuckGain;
        m_attack_coeff = m_normal_attack_coeff;
        m_release_coeff = m_normal_release_coeff;
    }
    m_hold_frames = std::max(m_hold_frames, m_normal_hold_frames);
}

f32 PriorityDuckingEnvelope::Step() noexcept {
    if (m_hold_frames > 0u) {
        m_gain = FlushDenormalScalar(m_target_gain + (m_gain - m_target_gain) * m_attack_coeff);
        --m_hold_frames;
        if (m_hold_frames == 0u) m_target_gain = 1.0f;
    } else {
        m_gain = FlushDenormalScalar(1.0f + (m_gain - 1.0f) * m_release_coeff);
        if (m_gain >= 0.9999f) m_gain = 1.0f;
    }
    return m_gain;
}

void StudioHdReverb::Configure(f32 sample_rate_hz, f32 wet_highpass_hz) noexcept {
    constexpr f32 kTailSmoothMs = 25.0f;
    m_sample_rate_hz = std::max(sample_rate_hz, 1.0f);
    m_wet_hpf_hz = std::clamp(wet_highpass_hz, kMinWetHighPassHz, kMaxWetHighPassHz);
    m_wet_hpf_l.Configure(m_wet_hpf_hz, m_sample_rate_hz);
    m_wet_hpf_r.Configure(m_wet_hpf_hz, m_sample_rate_hz);
    m_tail_ducker.Configure(m_sample_rate_hz);
    m_tail_duck_smooth = ::core::dsp::dsp_internal::ComputeExpCoeff(kTailSmoothMs, m_sample_rate_hz);
}

void StudioHdReverb::Reset() noexcept {
    for (auto& buf : m_delay_buf) buf.fill(0.0f);
    m_write_pos.fill(0u);
    m_damp_state.fill(0.0f);
    m_velvet_buf.fill(0.0f);
    m_velvet_pos = 0u;
    m_velvet_lp = 0.0f;
    m_tail_duck_gain = 1.0f;
    m_tail_duck_target = 1.0f;
    Configure(m_sample_rate_hz, m_wet_hpf_hz);
    m_wet_hpf_l.Reset();
    m_wet_hpf_r.Reset();
    m_tail_ducker.Reset();
}

void StudioHdReverb::SetTailDuckGain(f32 target_gain) noexcept {
    m_tail_duck_target = std::clamp(target_gain, kMinTailDuckGain, 1.0f);
}

void StudioHdReverb::TriggerTailDuck(AudioCuePriority priority) noexcept {
    m_tail_ducker.Trigger(priority);
}

void StudioHdReverb::StepStereoScalar(f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l, f32& out_r) noexcept {
    StudioHdSimdOps::StepBody<ScalarPolicy>(*this, in_l, in_r, feedback, damp, out_l, out_r);
    out_l = m_wet_hpf_l.Process(out_l);
    out_r = m_wet_hpf_r.Process(out_r);
}

void StudioHdReverb::StepStereoSimd(f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l, f32& out_r) noexcept {
    ActiveDispatch().step(*this, in_l, in_r, feedback, damp, out_l, out_r);
    out_l = m_wet_hpf_l.Process(out_l);
    out_r = m_wet_hpf_r.Process(out_r);
}

void StudioHdReverb::ProcessBlock(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames, i16 v_wall,
                                  i16 v_iir) noexcept {
    ActiveDispatch().block(*this, in_l, in_r, out_l, out_r, frames, v_wall, v_iir);
}

void StudioHdReverb::ProcessBlockF32(const f32* in_l, const f32* in_r, f32* out_l, f32* out_r, u32 frames, f32 feedback,
                                     f32 damp) noexcept {
    if (in_l == nullptr || in_r == nullptr || out_l == nullptr || out_r == nullptr || frames == 0u) return;
    const f32 clamped_fb = std::clamp(feedback, kHdFeedbackMin, kHdFeedbackMax);
    const f32 clamped_damp = std::clamp(damp, kHdDampMin, kHdDampMax);
    const auto& dispatch = ActiveDispatch();
    for (u32 i = 0u; i < frames; ++i) {
        f32 wet_l = 0.0f;
        f32 wet_r = 0.0f;
        dispatch.step(*this, in_l[i], in_r[i], clamped_fb, clamped_damp, wet_l, wet_r);
        wet_l = m_wet_hpf_l.Process(wet_l);
        wet_r = m_wet_hpf_r.Process(wet_r);
        if (m_tail_ducker.IsActive() || m_tail_duck_target < 1.0f || m_tail_duck_gain < 0.9999f) {
            const f32 env_duck = m_tail_ducker.Step();
            m_tail_duck_gain =
                FlushDenormalScalar(m_tail_duck_target + (m_tail_duck_gain - m_tail_duck_target) * m_tail_duck_smooth);
            const f32 tail_scale = std::min(env_duck, m_tail_duck_gain);
            wet_l *= tail_scale;
            wet_r *= tail_scale;
        }
        out_l[i] = wet_l;
        out_r[i] = wet_r;
    }
}

cstr StudioHdReverb::SimdTargetName() noexcept {
    return ActiveDispatch().name;
}

} // namespace bof3::extras
