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

constexpr usize kAlign16 = 16u;
constexpr usize kAlign32 = 32u;
constexpr usize kFdnCh = 8u;
constexpr usize kSseHalfCh = 4u;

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

constexpr std::array<usize, StudioHdReverb::kLines> kDelayLens = {
    1187u, 1399u, 1621u, 1877u, 2143u, 2447u, 2791u, 3169u,
};
constexpr std::array<usize, StudioHdReverb::kVelvetTaps> kVelvetOffsets = {
    37u, 113u, 229u, 389u, 571u, 769u, 991u, 1237u,
};
alignas(32) constexpr std::array<f32, StudioHdReverb::kVelvetTaps> kVelvetSigns = {
    1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, -1.0f, 1.0f,
};

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return ::core::ClampTo<i16>(value, kI16Min, kI16Max);
}

[[nodiscard]] inline f32 FlushDenormal(f32 x) noexcept {
    return (std::bit_cast<u32>(x) & kFloatExpMask) == 0u ? 0.0f : x;
}

void ComputeParams(i16 v_wall, i16 v_iir, f32& feedback, f32& damp) noexcept {
    const f32 wall = std::min(1.0f, static_cast<f32>(std::abs(static_cast<i32>(v_wall))) * kInvInt16);
    const f32 iir = std::min(1.0f, static_cast<f32>(std::abs(static_cast<i32>(v_iir))) * kInvInt16);
    feedback = std::clamp(kBaseFeedback * (0.5f + 0.5f * wall), kHdFeedbackMin, kHdFeedbackMax);
    damp = std::clamp(kBaseDamp + kHdDampScale * (1.0f - iir), kHdDampMin, kHdDampMax);
}

void Hadamard8Scalar(std::array<f32, StudioHdReverb::kLines>& v) noexcept {
    for (usize step = 1u; step < StudioHdReverb::kLines; step <<= 1u) {
        for (usize i = 0u; i < StudioHdReverb::kLines; i += step * 2u) {
            for (usize j = 0u; j < step; ++j) {
                const f32 a = v[i + j];
                const f32 b = v[i + j + step];
                v[i + j] = a + b;
                v[i + j + step] = a - b;
            }
        }
    }
    for (f32& x : v) x *= kHadamardNorm;
}

} // namespace

struct StudioHdSimdOps {
    static void DiffuserVelvet(StudioHdReverb& st, f32 in_l, f32 in_r, f32 damp, f32& er_l, f32& er_r) noexcept {
        constexpr usize kMask = StudioHdReverb::kMaxDelay - 1u;
        const f32 mono_in = 0.5f * (in_l + in_r);
        st.m_velvet_lp = FlushDenormal(st.m_velvet_lp * damp + mono_in * (1.0f - damp));
        st.m_velvet_buf[st.m_velvet_pos] = st.m_velvet_lp;
        er_l = 0.0f;
        er_r = 0.0f;
        for (usize t = 0u; t < StudioHdReverb::kVelvetTaps; t += 2u) {
            const usize i0 = (st.m_velvet_pos + StudioHdReverb::kMaxDelay - kVelvetOffsets[t]) & kMask;
            const usize i1 = (st.m_velvet_pos + StudioHdReverb::kMaxDelay - kVelvetOffsets[t + 1u]) & kMask;
            er_l += st.m_velvet_buf[i0] * kVelvetSigns[t];
            er_r += st.m_velvet_buf[i1] * kVelvetSigns[t + 1u];
        }
        st.m_velvet_pos = (st.m_velvet_pos + 1u) & kMask;
    }

    static void AdvanceDelayPointers(StudioHdReverb& st, const std::array<f32, kFdnCh>& write_vals) noexcept {
        for (usize i = 0u; i < StudioHdReverb::kLines; ++i) {
            const usize pos = st.m_write_pos[i];
            st.m_delay_buf[i][pos] = write_vals[i];
            const usize next = pos + 1u;
            st.m_write_pos[i] = (next >= kDelayLens[i]) ? 0u : next;
        }
    }

    static void ReadDelayLines(const StudioHdReverb& st, std::array<f32, kFdnCh>& read) noexcept {
        for (usize i = 0u; i < StudioHdReverb::kLines; ++i) {
            read[i] = st.m_delay_buf[i][st.m_write_pos[i]];
        }
    }

    static void StepScalar(StudioHdReverb& st, f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l,
                           f32& out_r) noexcept {
        f32 er_l = 0.0f;
        f32 er_r = 0.0f;
        DiffuserVelvet(st, in_l, in_r, damp, er_l, er_r);
        std::array<f32, kFdnCh> read{};
        ReadDelayLines(st, read);
        std::array<f32, kFdnCh> mixed = read;
        Hadamard8Scalar(mixed);
        const f32 damp_inv = 1.0f - damp;
        const f32 inj_l = in_l + er_l * kVelvetGain;
        const f32 inj_r = in_r + er_r * kVelvetGain;
        std::array<f32, kFdnCh> write_vals{};
        for (usize i = 0u; i < StudioHdReverb::kLines; ++i) {
            const f32 inject = ((i & 1u) == 0u) ? inj_l : inj_r;
            const f32 damped = FlushDenormal(mixed[i] * damp_inv + st.m_damp_state[i] * damp);
            st.m_damp_state[i] = damped;
            write_vals[i] = FlushDenormal(inject + damped * feedback);
        }
        AdvanceDelayPointers(st, write_vals);
        const f32 sum_l = read[0] + read[2] + read[4] + read[6];
        const f32 sum_r = read[1] + read[3] + read[5] + read[7];
        out_l = (sum_l + er_l * kVelvetGain) * kOutputGain;
        out_r = (sum_r + er_r * kVelvetGain) * kOutputGain;
    }

#if BOF3_HD_SIMD_X86_ATTR || BOF3_HD_SIMD_MSVC
  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2")))
  #endif
    static __m128 FlushDenormalSse2(__m128 v) noexcept {
        const __m128i mask = _mm_set1_epi32(static_cast<i32>(kFloatExpMask));
        const __m128i exp_bits = _mm_and_si128(_mm_castps_si128(v), mask);
        const __m128i is_zero = _mm_cmpeq_epi32(exp_bits, _mm_setzero_si128());
        return _mm_andnot_ps(_mm_castsi128_ps(is_zero), v);
    }

  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("sse2")))
  #endif
    static void StepSse2(StudioHdReverb& st, f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l,
                         f32& out_r) noexcept {
        f32 er_l = 0.0f;
        f32 er_r = 0.0f;
        DiffuserVelvet(st, in_l, in_r, damp, er_l, er_r);
        alignas(kAlign16) std::array<f32, kFdnCh> read{};
        ReadDelayLines(st, read);

        const __m128 r0 = _mm_load_ps(read.data());
        const __m128 r1 = _mm_load_ps(read.data() + kSseHalfCh);
        // Step 1: pairs (0,1), (2,3) and (4,5), (6,7).
        const __m128 p0_a = _mm_shuffle_ps(r0, r0, _MM_SHUFFLE(2, 2, 0, 0));
        const __m128 p0_b = _mm_shuffle_ps(r0, r0, _MM_SHUFFLE(3, 3, 1, 1));
        const __m128 s1_0 = _mm_add_ps(p0_a, _mm_mul_ps(p0_b, _mm_setr_ps(1.0f, -1.0f, 1.0f, -1.0f)));
        const __m128 p1_a = _mm_shuffle_ps(r1, r1, _MM_SHUFFLE(2, 2, 0, 0));
        const __m128 p1_b = _mm_shuffle_ps(r1, r1, _MM_SHUFFLE(3, 3, 1, 1));
        const __m128 s1_1 = _mm_add_ps(p1_a, _mm_mul_ps(p1_b, _mm_setr_ps(1.0f, -1.0f, 1.0f, -1.0f)));
        // Step 2: quads (0,2), (1,3) and (4,6), (5,7).
        const __m128 q0_a = _mm_shuffle_ps(s1_0, s1_0, _MM_SHUFFLE(1, 0, 1, 0));
        const __m128 q0_b = _mm_shuffle_ps(s1_0, s1_0, _MM_SHUFFLE(3, 2, 3, 2));
        const __m128 s2_0 = _mm_add_ps(q0_a, _mm_mul_ps(q0_b, _mm_setr_ps(1.0f, 1.0f, -1.0f, -1.0f)));
        const __m128 q1_a = _mm_shuffle_ps(s1_1, s1_1, _MM_SHUFFLE(1, 0, 1, 0));
        const __m128 q1_b = _mm_shuffle_ps(s1_1, s1_1, _MM_SHUFFLE(3, 2, 3, 2));
        const __m128 s2_1 = _mm_add_ps(q1_a, _mm_mul_ps(q1_b, _mm_setr_ps(1.0f, 1.0f, -1.0f, -1.0f)));
        // Step 3: octets + norm.
        const __m128 norm = _mm_set1_ps(kHadamardNorm);
        const __m128 m0 = _mm_mul_ps(_mm_add_ps(s2_0, s2_1), norm);
        const __m128 m1 = _mm_mul_ps(_mm_sub_ps(s2_0, s2_1), norm);

        const __m128 v_damp = _mm_set1_ps(damp);
        const __m128 v_dinv = _mm_set1_ps(1.0f - damp);
        const __m128 v_fb = _mm_set1_ps(feedback);
        const __m128 inj = _mm_setr_ps(in_l + er_l * kVelvetGain, in_r + er_r * kVelvetGain, in_l + er_l * kVelvetGain,
                                       in_r + er_r * kVelvetGain);

        const __m128 d0 = FlushDenormalSse2(
            _mm_add_ps(_mm_mul_ps(m0, v_dinv), _mm_mul_ps(_mm_load_ps(st.m_damp_state.data()), v_damp)));
        const __m128 d1 = FlushDenormalSse2(
            _mm_add_ps(_mm_mul_ps(m1, v_dinv), _mm_mul_ps(_mm_load_ps(st.m_damp_state.data() + kSseHalfCh), v_damp)));
        _mm_store_ps(st.m_damp_state.data(), d0);
        _mm_store_ps(st.m_damp_state.data() + kSseHalfCh, d1);

        alignas(kAlign16) std::array<f32, kFdnCh> write_vals{};
        _mm_store_ps(write_vals.data(), FlushDenormalSse2(_mm_add_ps(inj, _mm_mul_ps(d0, v_fb))));
        _mm_store_ps(write_vals.data() + kSseHalfCh, FlushDenormalSse2(_mm_add_ps(inj, _mm_mul_ps(d1, v_fb))));
        AdvanceDelayPointers(st, write_vals);

        const __m128 sum = _mm_add_ps(r0, r1);
        const __m128 pair_sum = _mm_add_ps(sum, _mm_movehl_ps(sum, sum));
        out_l = (_mm_cvtss_f32(pair_sum) + er_l * kVelvetGain) * kOutputGain;
        out_r = (_mm_cvtss_f32(_mm_shuffle_ps(pair_sum, pair_sum, _MM_SHUFFLE(1, 1, 1, 1))) + er_r * kVelvetGain) *
                kOutputGain;
    }

  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("avx2")))
  #endif
    static __m256 FlushDenormalAvx2(__m256 v) noexcept {
        const __m256i mask = _mm256_set1_epi32(static_cast<i32>(kFloatExpMask));
        const __m256i exp_bits = _mm256_and_si256(_mm256_castps_si256(v), mask);
        const __m256i is_zero = _mm256_cmpeq_epi32(exp_bits, _mm256_setzero_si256());
        return _mm256_andnot_ps(_mm256_castsi256_ps(is_zero), v);
    }

  #if BOF3_HD_SIMD_X86_ATTR
    __attribute__((target("avx2")))
  #endif
    static void StepAvx2(StudioHdReverb& st, f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l,
                         f32& out_r) noexcept {
        f32 er_l = 0.0f;
        f32 er_r = 0.0f;
        DiffuserVelvet(st, in_l, in_r, damp, er_l, er_r);
        alignas(kAlign32) std::array<f32, kFdnCh> read{};
        ReadDelayLines(st, read);

        const __m256 r = _mm256_load_ps(read.data());
        // Step 1: pairs within each 128-bit lane.
        const __m256 s1 = _mm256_add_ps(
            _mm256_moveldup_ps(r),
            _mm256_mul_ps(_mm256_movehdup_ps(r), _mm256_setr_ps(1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f)));
        // Step 2: quads within each 128-bit lane.
        const __m256 s2_a = _mm256_permute_ps(s1, _MM_SHUFFLE(1, 0, 1, 0));
        const __m256 s2_b = _mm256_permute_ps(s1, _MM_SHUFFLE(3, 2, 3, 2));
        const __m256 s2 = _mm256_add_ps(
            s2_a, _mm256_mul_ps(s2_b, _mm256_setr_ps(1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f)));
        // Step 3: cross-lane butterfly + norm.
        const __m256 lo = _mm256_permute2f128_ps(s2, s2, 0x00);
        const __m256 hi = _mm256_permute2f128_ps(s2, s2, 0x11);
        const __m256 mixed = _mm256_mul_ps(
            _mm256_add_ps(lo, _mm256_mul_ps(hi, _mm256_setr_ps(1.0f, 1.0f, 1.0f, 1.0f, -1.0f, -1.0f, -1.0f, -1.0f))),
            _mm256_set1_ps(kHadamardNorm));

        const f32 il = in_l + er_l * kVelvetGain;
        const f32 ir = in_r + er_r * kVelvetGain;
        const __m256 inj = _mm256_setr_ps(il, ir, il, ir, il, ir, il, ir);
        const __m256 damp_state = _mm256_load_ps(st.m_damp_state.data());
        const __m256 damped = FlushDenormalAvx2(_mm256_add_ps(_mm256_mul_ps(mixed, _mm256_set1_ps(1.0f - damp)),
                                                              _mm256_mul_ps(damp_state, _mm256_set1_ps(damp))));
        _mm256_store_ps(st.m_damp_state.data(), damped);

        alignas(kAlign32) std::array<f32, kFdnCh> write_vals{};
        _mm256_store_ps(write_vals.data(),
                        FlushDenormalAvx2(_mm256_add_ps(inj, _mm256_mul_ps(damped, _mm256_set1_ps(feedback)))));
        AdvanceDelayPointers(st, write_vals);

        const __m128 sum4 = _mm_add_ps(_mm256_castps256_ps128(r), _mm256_extractf128_ps(r, 1));
        const __m128 sum2 = _mm_add_ps(sum4, _mm_movehl_ps(sum4, sum4));
        out_l = (_mm_cvtss_f32(sum2) + er_l * kVelvetGain) * kOutputGain;
        out_r = (_mm_cvtss_f32(_mm_shuffle_ps(sum2, sum2, _MM_SHUFFLE(1, 1, 1, 1))) + er_r * kVelvetGain) * kOutputGain;
    }
#endif

#if BOF3_HD_SIMD_NEON
    static float32x4_t FlushDenormalNeon(float32x4_t v) noexcept {
        const uint32x4_t exp_bits = vandq_u32(vreinterpretq_u32_f32(v), vdupq_n_u32(kFloatExpMask));
        const uint32x4_t non_zero = vmvnq_u32(vceqq_u32(exp_bits, vdupq_n_u32(0u)));
        return vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(v), non_zero));
    }

    static void StepNeon(StudioHdReverb& st, f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l,
                         f32& out_r) noexcept {
        f32 er_l = 0.0f;
        f32 er_r = 0.0f;
        DiffuserVelvet(st, in_l, in_r, damp, er_l, er_r);
        alignas(kAlign16) std::array<f32, kFdnCh> read{};
        ReadDelayLines(st, read);
        std::array<f32, kFdnCh> mixed = read;
        Hadamard8Scalar(mixed);

        const float32x4_t m0 = vld1q_f32(mixed.data());
        const float32x4_t m1 = vld1q_f32(mixed.data() + kSseHalfCh);
        const float32x4_t v_dinv = vdupq_n_f32(1.0f - damp);
        const float32x4_t v_damp = vdupq_n_f32(damp);
        const float32x4_t v_fb = vdupq_n_f32(feedback);
        const f32 il = in_l + er_l * kVelvetGain;
        const f32 ir = in_r + er_r * kVelvetGain;
        const f32 inj_arr[4] = {il, ir, il, ir};
        const float32x4_t inj = vld1q_f32(inj_arr);

        const float32x4_t d0 =
            FlushDenormalNeon(vmlaq_f32(vmulq_f32(m0, v_dinv), vld1q_f32(st.m_damp_state.data()), v_damp));
        const float32x4_t d1 =
            FlushDenormalNeon(vmlaq_f32(vmulq_f32(m1, v_dinv), vld1q_f32(st.m_damp_state.data() + kSseHalfCh), v_damp));
        vst1q_f32(st.m_damp_state.data(), d0);
        vst1q_f32(st.m_damp_state.data() + kSseHalfCh, d1);

        alignas(kAlign16) std::array<f32, kFdnCh> write_vals{};
        vst1q_f32(write_vals.data(), FlushDenormalNeon(vmlaq_f32(inj, d0, v_fb)));
        vst1q_f32(write_vals.data() + kSseHalfCh, FlushDenormalNeon(vmlaq_f32(inj, d1, v_fb)));
        AdvanceDelayPointers(st, write_vals);

        const f32 sum_l = read[0] + read[2] + read[4] + read[6];
        const f32 sum_r = read[1] + read[3] + read[5] + read[7];
        out_l = (sum_l + er_l * kVelvetGain) * kOutputGain;
        out_r = (sum_r + er_r * kVelvetGain) * kOutputGain;
    }
#endif

#if BOF3_HD_SIMD_WASM
    static v128_t FlushDenormalWasm(v128_t v) noexcept {
        const v128_t exp_bits = wasm_v128_and(v, wasm_u32x4_splat(kFloatExpMask));
        const v128_t is_zero = wasm_i32x4_eq(exp_bits, wasm_i32x4_splat(0));
        return wasm_v128_andnot(v, is_zero);
    }

    static void StepWasm(StudioHdReverb& st, f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l,
                         f32& out_r) noexcept {
        f32 er_l = 0.0f;
        f32 er_r = 0.0f;
        DiffuserVelvet(st, in_l, in_r, damp, er_l, er_r);
        alignas(kAlign16) std::array<f32, kFdnCh> read{};
        ReadDelayLines(st, read);
        std::array<f32, kFdnCh> mixed = read;
        Hadamard8Scalar(mixed);

        const v128_t v_dinv = wasm_f32x4_splat(1.0f - damp);
        const v128_t v_damp = wasm_f32x4_splat(damp);
        const v128_t v_fb = wasm_f32x4_splat(feedback);
        const f32 il = in_l + er_l * kVelvetGain;
        const f32 ir = in_r + er_r * kVelvetGain;
        const v128_t inj = wasm_f32x4_make(il, ir, il, ir);

        const v128_t d0 =
            FlushDenormalWasm(wasm_f32x4_add(wasm_f32x4_mul(wasm_v128_load(mixed.data()), v_dinv),
                                             wasm_f32x4_mul(wasm_v128_load(st.m_damp_state.data()), v_damp)));
        const v128_t d1 = FlushDenormalWasm(
            wasm_f32x4_add(wasm_f32x4_mul(wasm_v128_load(mixed.data() + kSseHalfCh), v_dinv),
                           wasm_f32x4_mul(wasm_v128_load(st.m_damp_state.data() + kSseHalfCh), v_damp)));
        wasm_v128_store(st.m_damp_state.data(), d0);
        wasm_v128_store(st.m_damp_state.data() + kSseHalfCh, d1);

        alignas(kAlign16) std::array<f32, kFdnCh> write_vals{};
        wasm_v128_store(write_vals.data(), FlushDenormalWasm(wasm_f32x4_add(inj, wasm_f32x4_mul(d0, v_fb))));
        wasm_v128_store(write_vals.data() + kSseHalfCh,
                        FlushDenormalWasm(wasm_f32x4_add(inj, wasm_f32x4_mul(d1, v_fb))));
        AdvanceDelayPointers(st, write_vals);

        const f32 sum_l = read[0] + read[2] + read[4] + read[6];
        const f32 sum_r = read[1] + read[3] + read[5] + read[7];
        out_l = (sum_l + er_l * kVelvetGain) * kOutputGain;
        out_r = (sum_r + er_r * kVelvetGain) * kOutputGain;
    }
#endif
};

namespace {

using StepFn = void (*)(StudioHdReverb&, f32, f32, f32, f32, f32&, f32&) noexcept;
using BlockFn = void (*)(StudioHdReverb&, const i16*, const i16*, i32*, i32*, u32, i16, i16) noexcept;

struct StudioHdDispatch {
    StepFn step;
    BlockFn block;
    cstr name;
};

void ProcessBlockScalar(StudioHdReverb& st, const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames,
                        i16 v_wall, i16 v_iir) noexcept {
    f32 feedback = 0.0f;
    f32 damp = 0.0f;
    ComputeParams(v_wall, v_iir, feedback, damp);
    for (u32 i = 0u; i < frames; ++i) {
        f32 ol = 0.0f;
        f32 or_val = 0.0f;
        StudioHdSimdOps::StepScalar(st, static_cast<f32>(in_l[i]) * kInvInt16, static_cast<f32>(in_r[i]) * kInvInt16,
                                    feedback, damp, ol, or_val);
        out_l[i] = Clamp16(static_cast<i32>(ol * kInt16Scale));
        out_r[i] = Clamp16(static_cast<i32>(or_val * kInt16Scale));
    }
}

#if BOF3_HD_SIMD_X86_ATTR || BOF3_HD_SIMD_MSVC
  #if BOF3_HD_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void ProcessBlockSse2(StudioHdReverb& st, const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames,
                      i16 v_wall, i16 v_iir) noexcept {
    f32 feedback = 0.0f;
    f32 damp = 0.0f;
    ComputeParams(v_wall, v_iir, feedback, damp);
    for (u32 i = 0u; i < frames; ++i) {
        f32 ol = 0.0f;
        f32 or_val = 0.0f;
        StudioHdSimdOps::StepSse2(st, static_cast<f32>(in_l[i]) * kInvInt16, static_cast<f32>(in_r[i]) * kInvInt16,
                                  feedback, damp, ol, or_val);
        out_l[i] = Clamp16(static_cast<i32>(ol * kInt16Scale));
        out_r[i] = Clamp16(static_cast<i32>(or_val * kInt16Scale));
    }
}

  #if BOF3_HD_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void ProcessBlockAvx2(StudioHdReverb& st, const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames,
                      i16 v_wall, i16 v_iir) noexcept {
    f32 feedback = 0.0f;
    f32 damp = 0.0f;
    ComputeParams(v_wall, v_iir, feedback, damp);
    for (u32 i = 0u; i < frames; ++i) {
        f32 ol = 0.0f;
        f32 or_val = 0.0f;
        StudioHdSimdOps::StepAvx2(st, static_cast<f32>(in_l[i]) * kInvInt16, static_cast<f32>(in_r[i]) * kInvInt16,
                                  feedback, damp, ol, or_val);
        out_l[i] = Clamp16(static_cast<i32>(ol * kInt16Scale));
        out_r[i] = Clamp16(static_cast<i32>(or_val * kInt16Scale));
    }
}
#endif

#if BOF3_HD_SIMD_NEON
void ProcessBlockNeon(StudioHdReverb& st, const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames,
                      i16 v_wall, i16 v_iir) noexcept {
    f32 feedback = 0.0f;
    f32 damp = 0.0f;
    ComputeParams(v_wall, v_iir, feedback, damp);
    for (u32 i = 0u; i < frames; ++i) {
        f32 ol = 0.0f;
        f32 or_val = 0.0f;
        StudioHdSimdOps::StepNeon(st, static_cast<f32>(in_l[i]) * kInvInt16, static_cast<f32>(in_r[i]) * kInvInt16,
                                  feedback, damp, ol, or_val);
        out_l[i] = Clamp16(static_cast<i32>(ol * kInt16Scale));
        out_r[i] = Clamp16(static_cast<i32>(or_val * kInt16Scale));
    }
}
#endif

#if BOF3_HD_SIMD_WASM
void ProcessBlockWasm(StudioHdReverb& st, const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames,
                      i16 v_wall, i16 v_iir) noexcept {
    f32 feedback = 0.0f;
    f32 damp = 0.0f;
    ComputeParams(v_wall, v_iir, feedback, damp);
    for (u32 i = 0u; i < frames; ++i) {
        f32 ol = 0.0f;
        f32 or_val = 0.0f;
        StudioHdSimdOps::StepWasm(st, static_cast<f32>(in_l[i]) * kInvInt16, static_cast<f32>(in_r[i]) * kInvInt16,
                                  feedback, damp, ol, or_val);
        out_l[i] = Clamp16(static_cast<i32>(ol * kInt16Scale));
        out_r[i] = Clamp16(static_cast<i32>(or_val * kInt16Scale));
    }
}
#endif

StudioHdDispatch SelectStudioHdDispatch() noexcept {
#if BOF3_HD_SIMD_X86_ATTR || BOF3_HD_SIMD_MSVC
    const ::core::CpuCapabilities& caps = ::core::CpuFeatures();
    if (caps.has_avx2) return {&StudioHdSimdOps::StepAvx2, &ProcessBlockAvx2, "CPU/AVX2"};
    if (caps.has_sse2) return {&StudioHdSimdOps::StepSse2, &ProcessBlockSse2, "CPU/SSE2"};
#elif BOF3_HD_SIMD_NEON
    return {&StudioHdSimdOps::StepNeon, &ProcessBlockNeon, "CPU/NEON"};
#elif BOF3_HD_SIMD_WASM
    return {&StudioHdSimdOps::StepWasm, &ProcessBlockWasm, "WASM/SIMD128"};
#endif
    return {&StudioHdSimdOps::StepScalar, &ProcessBlockScalar, "Portable"};
}

const StudioHdDispatch& ActiveDispatch() noexcept {
    static const StudioHdDispatch k_dispatch = SelectStudioHdDispatch();
    return k_dispatch;
}

} // namespace

void StudioHdReverb::Reset() noexcept {
    for (auto& buf : m_delay_buf) buf.fill(0.0f);
    m_write_pos.fill(0u);
    m_damp_state.fill(0.0f);
    m_velvet_buf.fill(0.0f);
    m_velvet_pos = 0u;
    m_velvet_lp = 0.0f;
}

void StudioHdReverb::StepStereoScalar(f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l, f32& out_r) noexcept {
    StudioHdSimdOps::StepScalar(*this, in_l, in_r, feedback, damp, out_l, out_r);
}

void StudioHdReverb::StepStereoSimd(f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l, f32& out_r) noexcept {
    ActiveDispatch().step(*this, in_l, in_r, feedback, damp, out_l, out_r);
}

void StudioHdReverb::ProcessBlock(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames, i16 v_wall,
                                  i16 v_iir) noexcept {
    ActiveDispatch().block(*this, in_l, in_r, out_l, out_r, frames, v_wall, v_iir);
}

cstr StudioHdReverb::SimdTargetName() noexcept {
    return ActiveDispatch().name;
}

} // namespace bof3::extras
