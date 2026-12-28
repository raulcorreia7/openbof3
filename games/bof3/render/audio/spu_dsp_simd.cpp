// [bof3:spu-dsp-simd] Runtime-dispatched 0-LSB bit-exact SIMD micro-kernels for accurate PS1 SPU.
#include <bof3/render/audio/spu_synth.hpp>
#include <engine/core/hardware_caps.hpp>

#include <algorithm>
#include <array>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define BOF3_SPU_SIMD_X86_ATTR 1
#else
  #define BOF3_SPU_SIMD_X86_ATTR 0
#endif

#if defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #include <immintrin.h>
  #define BOF3_SPU_SIMD_MSVC 1
#else
  #define BOF3_SPU_SIMD_MSVC 0
#endif

#if defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
  #include <arm_neon.h>
  #define BOF3_SPU_SIMD_NEON 1
#else
  #define BOF3_SPU_SIMD_NEON 0
#endif

#if defined(__wasm_simd128__)
  #include <wasm_simd128.h>
  #define BOF3_SPU_SIMD_WASM 1
#else
  #define BOF3_SPU_SIMD_WASM 0
#endif

namespace bof3::audio {
namespace {

constexpr u32 kLanes4 = 4u;
constexpr u32 kLanes8 = 8u;
constexpr usize kLanes4Sz = 4u;
constexpr usize kLanes8Sz = 8u;
constexpr u32 kGaussTap3 = 3u;

constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;
constexpr u32 kSposShift = 16u;
constexpr u32 kGaussFracShift = 8u;
constexpr u32 kGaussFracMask = 0xFFu;
constexpr u32 kEnvShift = 15u;
constexpr u32 kVolShift = 14u;
constexpr u32 kMainShift = 15u;
constexpr f32 kInvInt16F = 1.0f / 32768.0f;

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return ::core::ClampTo<i16>(value, kI16Min, kI16Max);
}

#if BOF3_SPU_SIMD_X86_ATTR || BOF3_SPU_SIMD_MSVC

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
__m128i MulI16ToI32Sse2(__m128i a4_i16, __m128i b4_i16) noexcept {
    const __m128i lo = _mm_mullo_epi16(a4_i16, b4_i16);
    const __m128i hi = _mm_mulhi_epi16(a4_i16, b4_i16);
    return _mm_unpacklo_epi16(lo, hi);
}

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void MixVoiceBlockSse2(const SpuVoiceMixBlockParams& p, i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r) noexcept {
    const i16* const gauss = SpuGaussTableData();
    const __m128i ones = _mm_set1_epi16(1);
    const __m128i v_vol_l = _mm_set1_epi16(static_cast<i16>(p.vol_l));
    const __m128i v_vol_r = _mm_set1_epi16(static_cast<i16>(p.vol_r));
    u32 pos = p.pitch_pos;
    u32 i = 0u;
    for (; i + kLanes4 <= p.frames; i += kLanes4) {
        const u32 p0 = pos;
        const u32 p1 = p0 + p.pitch_step;
        const u32 p2 = p1 + p.pitch_step;
        const u32 p3 = p2 + p.pitch_step;
        pos = p3 + p.pitch_step;

        const __m128i s01 =
            _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(p.pcm + (p0 >> kSposShift))),
                               _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p.pcm + (p1 >> kSposShift))));
        const __m128i g01 = _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(
                                                   gauss + (((p0 >> kGaussFracShift) & kGaussFracMask) << 2u))),
                                               _mm_loadl_epi64(reinterpret_cast<const __m128i*>(
                                                   gauss + (((p1 >> kGaussFracShift) & kGaussFracMask) << 2u))));
        const __m128i s23 =
            _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(p.pcm + (p2 >> kSposShift))),
                               _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p.pcm + (p3 >> kSposShift))));
        const __m128i g23 = _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(
                                                   gauss + (((p2 >> kGaussFracShift) & kGaussFracMask) << 2u))),
                                               _mm_loadl_epi64(reinterpret_cast<const __m128i*>(
                                                   gauss + (((p3 >> kGaussFracShift) & kGaussFracMask) << 2u))));

        // Exact per-tap (i32(g)*i32(s)) >> 15 = (hi << 1) | (u16(lo) >> 15) — never overflows i16.
        const __m128i t01 =
            _mm_or_si128(_mm_slli_epi16(_mm_mulhi_epi16(g01, s01), 1), _mm_srli_epi16(_mm_mullo_epi16(g01, s01), 15));
        const __m128i t23 =
            _mm_or_si128(_mm_slli_epi16(_mm_mulhi_epi16(g23, s23), 1), _mm_srli_epi16(_mm_mullo_epi16(g23, s23), 15));
        const __m128i pair01 = _mm_madd_epi16(t01, ones);
        const __m128i pair23 = _mm_madd_epi16(t23, ones);
        const __m128i even = _mm_castps_si128(
            _mm_shuffle_ps(_mm_castsi128_ps(pair01), _mm_castsi128_ps(pair23), _MM_SHUFFLE(2, 0, 2, 0)));
        const __m128i odd = _mm_castps_si128(
            _mm_shuffle_ps(_mm_castsi128_ps(pair01), _mm_castsi128_ps(pair23), _MM_SHUFFLE(3, 1, 3, 1)));
        const __m128i sum4 = _mm_add_epi32(even, odd);
        const __m128i clamped = _mm_packs_epi32(sum4, sum4);

        const __m128i v_env = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p.env + i));
        const __m128i samp =
            _mm_packs_epi32(_mm_srai_epi32(MulI16ToI32Sse2(clamped, v_env), kEnvShift), _mm_setzero_si128());
        const __m128i vl = _mm_srai_epi32(MulI16ToI32Sse2(samp, v_vol_l), kVolShift);
        const __m128i vr = _mm_srai_epi32(MulI16ToI32Sse2(samp, v_vol_r), kVolShift);

        _mm_storeu_si128(reinterpret_cast<__m128i*>(dry_l + i),
                         _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(dry_l + i)), vl));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dry_r + i),
                         _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(dry_r + i)), vr));
        if (p.eon) {
            _mm_storeu_si128(reinterpret_cast<__m128i*>(rev_l + i),
                             _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(rev_l + i)), vl));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(rev_r + i),
                             _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(rev_r + i)), vr));
        }
    }
    if (i < p.frames) {
        SpuVoiceMixBlockParams tail = p;
        tail.env = p.env + i;
        tail.pitch_pos = pos;
        tail.frames = p.frames - i;
        SpuMixVoiceBlockScalar(tail, dry_l + i, dry_r + i, rev_l + i, rev_r + i);
    }
}

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void MixVoiceBlockAvx2(const SpuVoiceMixBlockParams& p, i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r) noexcept {
    const i16* const gauss = SpuGaussTableData();
    const __m256i ones = _mm256_set1_epi16(1);
    const __m128i v_vol_l = _mm_set1_epi32(p.vol_l);
    const __m128i v_vol_r = _mm_set1_epi32(p.vol_r);
    u32 pos = p.pitch_pos;
    u32 i = 0u;
    for (; i + kLanes4 <= p.frames; i += kLanes4) {
        const u32 p0 = pos;
        const u32 p1 = p0 + p.pitch_step;
        const u32 p2 = p1 + p.pitch_step;
        const u32 p3 = p2 + p.pitch_step;
        pos = p3 + p.pitch_step;

        const __m128i s01 =
            _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(p.pcm + (p0 >> kSposShift))),
                               _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p.pcm + (p1 >> kSposShift))));
        const __m128i s23 =
            _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(p.pcm + (p2 >> kSposShift))),
                               _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p.pcm + (p3 >> kSposShift))));
        const __m128i g01 = _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(
                                                   gauss + (((p0 >> kGaussFracShift) & kGaussFracMask) << 2u))),
                                               _mm_loadl_epi64(reinterpret_cast<const __m128i*>(
                                                   gauss + (((p1 >> kGaussFracShift) & kGaussFracMask) << 2u))));
        const __m128i g23 = _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(
                                                   gauss + (((p2 >> kGaussFracShift) & kGaussFracMask) << 2u))),
                                               _mm_loadl_epi64(reinterpret_cast<const __m128i*>(
                                                   gauss + (((p3 >> kGaussFracShift) & kGaussFracMask) << 2u))));

        const __m256i s = _mm256_inserti128_si256(_mm256_castsi128_si256(s01), s23, 1);
        const __m256i g = _mm256_inserti128_si256(_mm256_castsi128_si256(g01), g23, 1);
        const __m256i taps = _mm256_or_si256(_mm256_slli_epi16(_mm256_mulhi_epi16(g, s), 1),
                                             _mm256_srli_epi16(_mm256_mullo_epi16(g, s), 15));
        const __m256i pairs = _mm256_madd_epi16(taps, ones);
        const __m256i sums = _mm256_hadd_epi32(pairs, pairs);
        const __m128i lo_s = _mm256_castsi256_si128(sums);
        const __m128i hi_s = _mm256_extracti128_si256(sums, 1);
        const __m128i sum4 = _mm_unpacklo_epi64(lo_s, hi_s);
        const __m128i clamped_i32 = _mm_cvtepi16_epi32(_mm_packs_epi32(sum4, sum4));

        const __m128i v_env = _mm_cvtepi16_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(p.env + i)));
        const __m128i samp = _mm_srai_epi32(_mm_mullo_epi32(clamped_i32, v_env), kEnvShift);
        const __m128i vl = _mm_srai_epi32(_mm_mullo_epi32(samp, v_vol_l), kVolShift);
        const __m128i vr = _mm_srai_epi32(_mm_mullo_epi32(samp, v_vol_r), kVolShift);

        _mm_storeu_si128(reinterpret_cast<__m128i*>(dry_l + i),
                         _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(dry_l + i)), vl));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dry_r + i),
                         _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(dry_r + i)), vr));
        if (p.eon) {
            _mm_storeu_si128(reinterpret_cast<__m128i*>(rev_l + i),
                             _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(rev_l + i)), vl));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(rev_r + i),
                             _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(rev_r + i)), vr));
        }
    }
    if (i < p.frames) {
        SpuVoiceMixBlockParams tail = p;
        tail.env = p.env + i;
        tail.pitch_pos = pos;
        tail.frames = p.frames - i;
        SpuMixVoiceBlockScalar(tail, dry_l + i, dry_r + i, rev_l + i, rev_r + i);
    }
}

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
i32 ClampReverbInputSse2(const i32* rev_acc_l, const i32* rev_acc_r, i16* rev_in_l, i16* rev_in_r,
                         u32 frames) noexcept {
    __m128i acc_or = _mm_setzero_si128();
    u32 i = 0u;
    for (; i + kLanes8 <= frames; i += kLanes8) {
        const __m128i l0 = _mm_srai_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(rev_acc_l + i)), 1);
        const __m128i l1 = _mm_srai_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(rev_acc_l + i + 4u)), 1);
        const __m128i r0 = _mm_srai_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(rev_acc_r + i)), 1);
        const __m128i r1 = _mm_srai_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(rev_acc_r + i + 4u)), 1);
        const __m128i pl = _mm_packs_epi32(l0, l1);
        const __m128i pr = _mm_packs_epi32(r0, r1);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(rev_in_l + i), pl);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(rev_in_r + i), pr);
        acc_or = _mm_or_si128(acc_or, _mm_or_si128(pl, pr));
    }
    const i32 vec_nz = _mm_movemask_epi8(_mm_cmpeq_epi8(acc_or, _mm_setzero_si128())) != 0xFFFF ? 1 : 0;
    const i32 tail_or = SpuClampReverbInputScalar(rev_acc_l + i, rev_acc_r + i, rev_in_l + i, rev_in_r + i, frames - i);
    return vec_nz | tail_or;
}

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
i32 ClampReverbInputAvx2(const i32* rev_acc_l, const i32* rev_acc_r, i16* rev_in_l, i16* rev_in_r,
                         u32 frames) noexcept {
    __m256i acc_or = _mm256_setzero_si256();
    u32 i = 0u;
    for (; i + kLanes8 <= frames; i += kLanes8) {
        const __m256i l = _mm256_srai_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(rev_acc_l + i)), 1);
        const __m256i r = _mm256_srai_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(rev_acc_r + i)), 1);
        const __m256i lr = _mm256_permute4x64_epi64(_mm256_packs_epi32(l, r), 0xD8);
        const __m128i pl = _mm256_castsi256_si128(lr);
        const __m128i pr = _mm256_extracti128_si256(lr, 1);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(rev_in_l + i), pl);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(rev_in_r + i), pr);
        acc_or = _mm256_or_si256(acc_or, lr);
    }
    const i32 vec_nz = _mm256_testz_si256(acc_or, acc_or) == 0 ? 1 : 0;
    const i32 tail_or = SpuClampReverbInputScalar(rev_acc_l + i, rev_acc_r + i, rev_in_l + i, rev_in_r + i, frames - i);
    return vec_nz | tail_or;
}

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void FinalizeDryChunkSse2(const i32* dry_l, const i32* dry_r, i16* out_interleaved, u32 frames, i32 main_l,
                          i32 main_r) noexcept {
    const __m128i v_ml = _mm_set1_epi16(static_cast<i16>(main_l));
    const __m128i v_mr = _mm_set1_epi16(static_cast<i16>(main_r));
    u32 i = 0u;
    for (; i + kLanes4 <= frames; i += kLanes4) {
        const __m128i ml = _mm_packs_epi32(
            _mm_srai_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(dry_l + i)), 1), _mm_setzero_si128());
        const __m128i mr = _mm_packs_epi32(
            _mm_srai_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(dry_r + i)), 1), _mm_setzero_si128());
        const __m128i ol = _mm_packs_epi32(_mm_srai_epi32(MulI16ToI32Sse2(ml, v_ml), kMainShift), _mm_setzero_si128());
        const __m128i or_v =
            _mm_packs_epi32(_mm_srai_epi32(MulI16ToI32Sse2(mr, v_mr), kMainShift), _mm_setzero_si128());
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out_interleaved + static_cast<usize>(i) * 2u),
                         _mm_unpacklo_epi16(ol, or_v));
    }
    if (i < frames) {
        SpuFinalizeDryChunkScalar(dry_l + i, dry_r + i, out_interleaved + static_cast<usize>(i) * 2u, frames - i,
                                  main_l, main_r);
    }
}

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void FinalizeDryChunkAvx2(const i32* dry_l, const i32* dry_r, i16* out_interleaved, u32 frames, i32 main_l,
                          i32 main_r) noexcept {
    const __m256i v_ml = _mm256_set1_epi32(main_l);
    const __m256i v_mr = _mm256_set1_epi32(main_r);
    u32 i = 0u;
    for (; i + kLanes8 <= frames; i += kLanes8) {
        const __m256i dl = _mm256_srai_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(dry_l + i)), 1);
        const __m256i dr = _mm256_srai_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(dry_r + i)), 1);
        const __m256i min_v = _mm256_set1_epi32(kI16Min);
        const __m256i max_v = _mm256_set1_epi32(kI16Max);
        const __m256i ml = _mm256_min_epi32(_mm256_max_epi32(dl, min_v), max_v);
        const __m256i mr = _mm256_min_epi32(_mm256_max_epi32(dr, min_v), max_v);
        const __m256i ol = _mm256_srai_epi32(_mm256_mullo_epi32(ml, v_ml), kMainShift);
        const __m256i or_v = _mm256_srai_epi32(_mm256_mullo_epi32(mr, v_mr), kMainShift);
        const __m256i lo = _mm256_unpacklo_epi32(ol, or_v);
        const __m256i hi = _mm256_unpackhi_epi32(ol, or_v);
        const __m256i packed = _mm256_packs_epi32(lo, hi);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out_interleaved + static_cast<usize>(i) * 2u), packed);
    }
    if (i < frames) {
        SpuFinalizeDryChunkScalar(dry_l + i, dry_r + i, out_interleaved + static_cast<usize>(i) * 2u, frames - i,
                                  main_l, main_r);
    }
}

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
i32 FinalizeWetChunkSse2(const i32* dry_l, const i32* dry_r, const i32* rev_out_l, const i32* rev_out_r,
                         i16* out_interleaved, u32 frames, i32 rev_l, i32 rev_r, i32 main_l, i32 main_r) noexcept {
    const __m128i v_rl = _mm_set1_epi16(static_cast<i16>(rev_l));
    const __m128i v_rr = _mm_set1_epi16(static_cast<i16>(rev_r));
    const __m128i v_ml = _mm_set1_epi16(static_cast<i16>(main_l));
    const __m128i v_mr = _mm_set1_epi16(static_cast<i16>(main_r));
    __m128i out_or = _mm_setzero_si128();
    u32 i = 0u;
    for (; i + kLanes4 <= frames; i += kLanes4) {
        const __m128i rl32 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(rev_out_l + i));
        const __m128i rr32 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(rev_out_r + i));
        out_or = _mm_or_si128(out_or, _mm_or_si128(rl32, rr32));
        const __m128i rl16 = _mm_packs_epi32(rl32, _mm_setzero_si128());
        const __m128i rr16 = _mm_packs_epi32(rr32, _mm_setzero_si128());
        const __m128i wl = _mm_srai_epi32(MulI16ToI32Sse2(rl16, v_rl), kVolShift);
        const __m128i wr = _mm_srai_epi32(MulI16ToI32Sse2(rr16, v_rr), kVolShift);
        const __m128i ml = _mm_packs_epi32(
            _mm_srai_epi32(_mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(dry_l + i)), wl), 1),
            _mm_setzero_si128());
        const __m128i mr = _mm_packs_epi32(
            _mm_srai_epi32(_mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(dry_r + i)), wr), 1),
            _mm_setzero_si128());
        const __m128i ol = _mm_packs_epi32(_mm_srai_epi32(MulI16ToI32Sse2(ml, v_ml), kMainShift), _mm_setzero_si128());
        const __m128i or_v =
            _mm_packs_epi32(_mm_srai_epi32(MulI16ToI32Sse2(mr, v_mr), kMainShift), _mm_setzero_si128());
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out_interleaved + static_cast<usize>(i) * 2u),
                         _mm_unpacklo_epi16(ol, or_v));
    }
    const i32 vec_nz = _mm_movemask_epi8(_mm_cmpeq_epi8(out_or, _mm_setzero_si128())) != 0xFFFF ? 1 : 0;
    const i32 tail_or = SpuFinalizeWetChunkScalar(dry_l + i, dry_r + i, rev_out_l + i, rev_out_r + i,
                                                  out_interleaved + static_cast<usize>(i) * 2u, frames - i, rev_l,
                                                  rev_r, main_l, main_r);
    return vec_nz | tail_or;
}

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
i32 FinalizeWetChunkAvx2(const i32* dry_l, const i32* dry_r, const i32* rev_out_l, const i32* rev_out_r,
                         i16* out_interleaved, u32 frames, i32 rev_l, i32 rev_r, i32 main_l, i32 main_r) noexcept {
    const __m256i v_rl = _mm256_set1_epi32(rev_l);
    const __m256i v_rr = _mm256_set1_epi32(rev_r);
    const __m256i v_ml = _mm256_set1_epi32(main_l);
    const __m256i v_mr = _mm256_set1_epi32(main_r);
    const __m256i min_v = _mm256_set1_epi32(kI16Min);
    const __m256i max_v = _mm256_set1_epi32(kI16Max);
    __m256i out_or = _mm256_setzero_si256();
    u32 i = 0u;
    for (; i + kLanes8 <= frames; i += kLanes8) {
        const __m256i rl = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rev_out_l + i));
        const __m256i rr = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rev_out_r + i));
        out_or = _mm256_or_si256(out_or, _mm256_or_si256(rl, rr));
        const __m256i wl = _mm256_srai_epi32(_mm256_mullo_epi32(rl, v_rl), kVolShift);
        const __m256i wr = _mm256_srai_epi32(_mm256_mullo_epi32(rr, v_rr), kVolShift);
        const __m256i dl =
            _mm256_srai_epi32(_mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(dry_l + i)), wl), 1);
        const __m256i dr =
            _mm256_srai_epi32(_mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(dry_r + i)), wr), 1);
        const __m256i ml = _mm256_min_epi32(_mm256_max_epi32(dl, min_v), max_v);
        const __m256i mr = _mm256_min_epi32(_mm256_max_epi32(dr, min_v), max_v);
        const __m256i ol = _mm256_srai_epi32(_mm256_mullo_epi32(ml, v_ml), kMainShift);
        const __m256i or_v = _mm256_srai_epi32(_mm256_mullo_epi32(mr, v_mr), kMainShift);
        const __m256i lo = _mm256_unpacklo_epi32(ol, or_v);
        const __m256i hi = _mm256_unpackhi_epi32(ol, or_v);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out_interleaved + static_cast<usize>(i) * 2u),
                            _mm256_packs_epi32(lo, hi));
    }
    const i32 vec_nz = _mm256_testz_si256(out_or, out_or) == 0 ? 1 : 0;
    const i32 tail_or = SpuFinalizeWetChunkScalar(dry_l + i, dry_r + i, rev_out_l + i, rev_out_r + i,
                                                  out_interleaved + static_cast<usize>(i) * 2u, frames - i, rev_l,
                                                  rev_r, main_l, main_r);
    return vec_nz | tail_or;
}

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
void ConvertI16ToF32Sse2(const i16* src, f32* dst, usize samples) noexcept {
    const __m128 scale = _mm_set1_ps(kInvInt16F);
    usize i = 0u;
    for (; i + kLanes8Sz <= samples; i += kLanes8Sz) {
        const __m128i s = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i));
        const __m128i sign = _mm_cmpgt_epi16(_mm_setzero_si128(), s);
        const __m128 f0 = _mm_mul_ps(_mm_cvtepi32_ps(_mm_unpacklo_epi16(s, sign)), scale);
        const __m128 f1 = _mm_mul_ps(_mm_cvtepi32_ps(_mm_unpackhi_epi16(s, sign)), scale);
        _mm_storeu_ps(dst + i, f0);
        _mm_storeu_ps(dst + i + kLanes4Sz, f1);
    }
    if (i < samples) SpuConvertI16ToF32Scalar(src + i, dst + i, samples - i);
}

  #if BOF3_SPU_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
void ConvertI16ToF32Avx2(const i16* src, f32* dst, usize samples) noexcept {
    const __m256 scale = _mm256_set1_ps(kInvInt16F);
    usize i = 0u;
    for (; i + kLanes8Sz <= samples; i += kLanes8Sz) {
        const __m128i s = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i));
        const __m256 f = _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_cvtepi16_epi32(s)), scale);
        _mm256_storeu_ps(dst + i, f);
    }
    if (i < samples) SpuConvertI16ToF32Scalar(src + i, dst + i, samples - i);
}

#endif // BOF3_SPU_SIMD_X86_ATTR || BOF3_SPU_SIMD_MSVC

#if BOF3_SPU_SIMD_NEON
  #if defined(__aarch64__) || defined(_M_ARM64)
void MixVoiceBlockNeon(const SpuVoiceMixBlockParams& p, i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r) noexcept {
    const i16* const gauss = SpuGaussTableData();
    const int16x4_t v_vol_l = vdup_n_s16(static_cast<i16>(p.vol_l));
    const int16x4_t v_vol_r = vdup_n_s16(static_cast<i16>(p.vol_r));
    u32 pos = p.pitch_pos;
    u32 i = 0u;
    for (; i + kLanes4 <= p.frames; i += kLanes4) {
        const u32 p0 = pos;
        const u32 p1 = p0 + p.pitch_step;
        const u32 p2 = p1 + p.pitch_step;
        const u32 p3 = p2 + p.pitch_step;
        pos = p3 + p.pitch_step;

        const int32x4_t t0 = vshrq_n_s32(vmull_s16(vld1_s16(gauss + (((p0 >> kGaussFracShift) & kGaussFracMask) << 2u)),
                                                   vld1_s16(p.pcm + (p0 >> kSposShift))),
                                         kEnvShift);
        const int32x4_t t1 = vshrq_n_s32(vmull_s16(vld1_s16(gauss + (((p1 >> kGaussFracShift) & kGaussFracMask) << 2u)),
                                                   vld1_s16(p.pcm + (p1 >> kSposShift))),
                                         kEnvShift);
        const int32x4_t t2 = vshrq_n_s32(vmull_s16(vld1_s16(gauss + (((p2 >> kGaussFracShift) & kGaussFracMask) << 2u)),
                                                   vld1_s16(p.pcm + (p2 >> kSposShift))),
                                         kEnvShift);
        const int32x4_t t3 = vshrq_n_s32(vmull_s16(vld1_s16(gauss + (((p3 >> kGaussFracShift) & kGaussFracMask) << 2u)),
                                                   vld1_s16(p.pcm + (p3 >> kSposShift))),
                                         kEnvShift);

        const int32x4_t sum4 = vpaddq_s32(vpaddq_s32(t0, t1), vpaddq_s32(t2, t3));
        const int16x4_t clamped = vqmovn_s32(sum4);
        const int16x4_t v_env = vld1_s16(p.env + i);
        const int16x4_t samp = vqmovn_s32(vshrq_n_s32(vmull_s16(clamped, v_env), kEnvShift));
        const int32x4_t vl = vshrq_n_s32(vmull_s16(samp, v_vol_l), kVolShift);
        const int32x4_t vr = vshrq_n_s32(vmull_s16(samp, v_vol_r), kVolShift);

        vst1q_s32(dry_l + i, vaddq_s32(vld1q_s32(dry_l + i), vl));
        vst1q_s32(dry_r + i, vaddq_s32(vld1q_s32(dry_r + i), vr));
        if (p.eon) {
            vst1q_s32(rev_l + i, vaddq_s32(vld1q_s32(rev_l + i), vl));
            vst1q_s32(rev_r + i, vaddq_s32(vld1q_s32(rev_r + i), vr));
        }
    }
    if (i < p.frames) {
        SpuVoiceMixBlockParams tail = p;
        tail.env = p.env + i;
        tail.pitch_pos = pos;
        tail.frames = p.frames - i;
        SpuMixVoiceBlockScalar(tail, dry_l + i, dry_r + i, rev_l + i, rev_r + i);
    }
}

void FinalizeDryChunkNeon(const i32* dry_l, const i32* dry_r, i16* out_interleaved, u32 frames, i32 main_l,
                          i32 main_r) noexcept {
    const int16x4_t v_ml = vdup_n_s16(static_cast<i16>(main_l));
    const int16x4_t v_mr = vdup_n_s16(static_cast<i16>(main_r));
    u32 i = 0u;
    for (; i + kLanes8 <= frames; i += kLanes8) {
        const int16x4_t ml0 = vqmovn_s32(vshrq_n_s32(vld1q_s32(dry_l + i), 1));
        const int16x4_t ml1 = vqmovn_s32(vshrq_n_s32(vld1q_s32(dry_l + i + kLanes4), 1));
        const int16x4_t mr0 = vqmovn_s32(vshrq_n_s32(vld1q_s32(dry_r + i), 1));
        const int16x4_t mr1 = vqmovn_s32(vshrq_n_s32(vld1q_s32(dry_r + i + kLanes4), 1));
        const int16x4_t ol0 = vqmovn_s32(vshrq_n_s32(vmull_s16(ml0, v_ml), kMainShift));
        const int16x4_t ol1 = vqmovn_s32(vshrq_n_s32(vmull_s16(ml1, v_ml), kMainShift));
        const int16x4_t or0 = vqmovn_s32(vshrq_n_s32(vmull_s16(mr0, v_mr), kMainShift));
        const int16x4_t or1 = vqmovn_s32(vshrq_n_s32(vmull_s16(mr1, v_mr), kMainShift));
        const int16x8x2_t out_pair = {{vcombine_s16(ol0, ol1), vcombine_s16(or0, or1)}};
        vst2q_s16(out_interleaved + static_cast<usize>(i) * 2u, out_pair);
    }
    if (i < frames) {
        SpuFinalizeDryChunkScalar(dry_l + i, dry_r + i, out_interleaved + static_cast<usize>(i) * 2u, frames - i,
                                  main_l, main_r);
    }
}

i32 FinalizeWetChunkNeon(const i32* dry_l, const i32* dry_r, const i32* rev_out_l, const i32* rev_out_r,
                         i16* out_interleaved, u32 frames, i32 rev_l, i32 rev_r, i32 main_l, i32 main_r) noexcept {
    const int32x4_t v_rl = vdupq_n_s32(rev_l);
    const int32x4_t v_rr = vdupq_n_s32(rev_r);
    const int16x4_t v_ml = vdup_n_s16(static_cast<i16>(main_l));
    const int16x4_t v_mr = vdup_n_s16(static_cast<i16>(main_r));
    int32x4_t out_or = vdupq_n_s32(0);
    u32 i = 0u;
    for (; i + kLanes4 <= frames; i += kLanes4) {
        const int32x4_t rl = vld1q_s32(rev_out_l + i);
        const int32x4_t rr = vld1q_s32(rev_out_r + i);
        out_or = vorrq_s32(out_or, vorrq_s32(rl, rr));
        const int32x4_t wl = vshrq_n_s32(vmulq_s32(rl, v_rl), kVolShift);
        const int32x4_t wr = vshrq_n_s32(vmulq_s32(rr, v_rr), kVolShift);
        const int16x4_t ml = vqmovn_s32(vshrq_n_s32(vaddq_s32(vld1q_s32(dry_l + i), wl), 1));
        const int16x4_t mr = vqmovn_s32(vshrq_n_s32(vaddq_s32(vld1q_s32(dry_r + i), wr), 1));
        const int16x4_t ol = vqmovn_s32(vshrq_n_s32(vmull_s16(ml, v_ml), kMainShift));
        const int16x4_t or_v = vqmovn_s32(vshrq_n_s32(vmull_s16(mr, v_mr), kMainShift));
        const int16x4x2_t out_pair = {{ol, or_v}};
        vst2_s16(out_interleaved + static_cast<usize>(i) * 2u, out_pair);
    }
    const i32 vec_nz = vmaxvq_u32(vreinterpretq_u32_s32(out_or)) != 0u ? 1 : 0;
    const i32 tail_or = SpuFinalizeWetChunkScalar(dry_l + i, dry_r + i, rev_out_l + i, rev_out_r + i,
                                                  out_interleaved + static_cast<usize>(i) * 2u, frames - i, rev_l,
                                                  rev_r, main_l, main_r);
    return vec_nz | tail_or;
}
  #endif // defined(__aarch64__) || defined(_M_ARM64)

void ConvertI16ToF32Neon(const i16* src, f32* dst, usize samples) noexcept {
    const float32x4_t scale = vdupq_n_f32(kInvInt16F);
    usize i = 0u;
    for (; i + kLanes8Sz <= samples; i += kLanes8Sz) {
        const int16x8_t s = vld1q_s16(src + i);
        vst1q_f32(dst + i, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(s))), scale));
        vst1q_f32(dst + i + kLanes4Sz, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(s))), scale));
    }
    if (i < samples) SpuConvertI16ToF32Scalar(src + i, dst + i, samples - i);
}

i32 ClampReverbInputNeon(const i32* rev_acc_l, const i32* rev_acc_r, i16* rev_in_l, i16* rev_in_r,
                         u32 frames) noexcept {
    int16x8_t acc_or = vdupq_n_s16(0);
    u32 i = 0u;
    for (; i + kLanes8 <= frames; i += kLanes8) {
        const int16x8_t pl = vcombine_s16(vqmovn_s32(vshrq_n_s32(vld1q_s32(rev_acc_l + i), 1)),
                                          vqmovn_s32(vshrq_n_s32(vld1q_s32(rev_acc_l + i + 4u), 1)));
        const int16x8_t pr = vcombine_s16(vqmovn_s32(vshrq_n_s32(vld1q_s32(rev_acc_r + i), 1)),
                                          vqmovn_s32(vshrq_n_s32(vld1q_s32(rev_acc_r + i + 4u), 1)));
        vst1q_s16(rev_in_l + i, pl);
        vst1q_s16(rev_in_r + i, pr);
        acc_or = vorrq_s16(acc_or, vorrq_s16(pl, pr));
    }
    const uint64x2_t u64v = vreinterpretq_u64_s16(acc_or);
    const i32 vec_nz = ((vgetq_lane_u64(u64v, 0) | vgetq_lane_u64(u64v, 1)) != 0u) ? 1 : 0;
    return vec_nz | SpuClampReverbInputScalar(rev_acc_l + i, rev_acc_r + i, rev_in_l + i, rev_in_r + i, frames - i);
}
#endif

#if BOF3_SPU_SIMD_WASM
void ConvertI16ToF32Wasm(const i16* src, f32* dst, usize samples) noexcept {
    const v128_t scale = wasm_f32x4_splat(kInvInt16F);
    usize i = 0u;
    for (; i + kLanes8Sz <= samples; i += kLanes8Sz) {
        const v128_t s = wasm_v128_load(src + i);
        wasm_v128_store(dst + i, wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_low_i16x8(s)), scale));
        wasm_v128_store(dst + i + kLanes4Sz,
                        wasm_f32x4_mul(wasm_f32x4_convert_i32x4(wasm_i32x4_extend_high_i16x8(s)), scale));
    }
    if (i < samples) SpuConvertI16ToF32Scalar(src + i, dst + i, samples - i);
}
#endif

struct SpuSimdTable {
    void (*mix_voice)(const SpuVoiceMixBlockParams&, i32*, i32*, i32*, i32*) noexcept;
    i32 (*clamp_rev)(const i32*, const i32*, i16*, i16*, u32) noexcept;
    void (*finalize_dry)(const i32*, const i32*, i16*, u32, i32, i32) noexcept;
    i32 (*finalize_wet)(const i32*, const i32*, const i32*, const i32*, i16*, u32, i32, i32, i32, i32) noexcept;
    void (*i16_to_f32)(const i16*, f32*, usize) noexcept;
};

SpuSimdTable SelectSpuSimd() noexcept {
    SpuSimdTable t{
        &SpuMixVoiceBlockScalar,    &SpuClampReverbInputScalar, &SpuFinalizeDryChunkScalar,
        &SpuFinalizeWetChunkScalar, &SpuConvertI16ToF32Scalar,
    };
#if BOF3_SPU_SIMD_X86_ATTR || BOF3_SPU_SIMD_MSVC
    const ::core::CpuCapabilities& caps = ::core::CpuFeatures();
    if (caps.has_avx2) {
        t.mix_voice = &MixVoiceBlockAvx2;
        t.clamp_rev = &ClampReverbInputAvx2;
        t.finalize_dry = &FinalizeDryChunkAvx2;
        t.finalize_wet = &FinalizeWetChunkAvx2;
        t.i16_to_f32 = &ConvertI16ToF32Avx2;
        return t;
    }
    if (caps.has_sse2) {
        t.mix_voice = &MixVoiceBlockSse2;
        t.clamp_rev = &ClampReverbInputSse2;
        t.finalize_dry = &FinalizeDryChunkSse2;
        t.finalize_wet = &FinalizeWetChunkSse2;
        t.i16_to_f32 = &ConvertI16ToF32Sse2;
        return t;
    }
#elif BOF3_SPU_SIMD_NEON
  #if defined(__aarch64__) || defined(_M_ARM64)
    t.mix_voice = &MixVoiceBlockNeon;
    t.finalize_dry = &FinalizeDryChunkNeon;
    t.finalize_wet = &FinalizeWetChunkNeon;
  #endif
    t.clamp_rev = &ClampReverbInputNeon;
    t.i16_to_f32 = &ConvertI16ToF32Neon;
#elif BOF3_SPU_SIMD_WASM
    t.i16_to_f32 = &ConvertI16ToF32Wasm;
#endif
    return t;
}

const SpuSimdTable& ActiveSpuSimd() noexcept {
    static const SpuSimdTable k_table = SelectSpuSimd();
    return k_table;
}

} // namespace

void SpuMixVoiceBlockScalar(const SpuVoiceMixBlockParams& p, i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r) noexcept {
    u32 pos = p.pitch_pos;
    for (u32 i = 0u; i < p.frames; ++i) {
        const u32 base = pos >> kSposShift;
        const u32 frac = (pos >> kGaussFracShift) & kGaussFracMask;
        pos += p.pitch_step;
        i16 sample = GaussInterpolate(frac, p.pcm[base], p.pcm[base + 1u], p.pcm[base + 2u], p.pcm[base + kGaussTap3]);
        sample = static_cast<i16>((static_cast<i32>(sample) * static_cast<i32>(p.env[i])) >> kEnvShift);
        const i32 vl = (static_cast<i32>(sample) * p.vol_l) >> kVolShift;
        const i32 vr = (static_cast<i32>(sample) * p.vol_r) >> kVolShift;
        dry_l[i] += vl;
        dry_r[i] += vr;
        if (p.eon) {
            rev_l[i] += vl;
            rev_r[i] += vr;
        }
    }
}

void SpuMixVoiceBlockSimd(const SpuVoiceMixBlockParams& p, i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r) noexcept {
    ActiveSpuSimd().mix_voice(p, dry_l, dry_r, rev_l, rev_r);
}

i32 SpuClampReverbInputScalar(const i32* rev_acc_l, const i32* rev_acc_r, i16* rev_in_l, i16* rev_in_r,
                              u32 frames) noexcept {
    i32 in_or = 0;
    for (u32 i = 0u; i < frames; ++i) {
        const i16 rl = Clamp16(rev_acc_l[i] >> 1);
        const i16 rr = Clamp16(rev_acc_r[i] >> 1);
        rev_in_l[i] = rl;
        rev_in_r[i] = rr;
        in_or |= static_cast<i32>(rl) | static_cast<i32>(rr);
    }
    return in_or;
}

i32 SpuClampReverbInputSimd(const i32* rev_acc_l, const i32* rev_acc_r, i16* rev_in_l, i16* rev_in_r,
                            u32 frames) noexcept {
    return ActiveSpuSimd().clamp_rev(rev_acc_l, rev_acc_r, rev_in_l, rev_in_r, frames);
}

void SpuFinalizeDryChunkScalar(const i32* dry_l, const i32* dry_r, i16* out_interleaved, u32 frames, i32 main_l,
                               i32 main_r) noexcept {
    for (u32 i = 0u; i < frames; ++i) {
        const i32 mix_l = Clamp16(dry_l[i] >> 1);
        const i32 mix_r = Clamp16(dry_r[i] >> 1);
        out_interleaved[static_cast<usize>(i) * 2u] = Clamp16((mix_l * main_l) >> kMainShift);
        out_interleaved[static_cast<usize>(i) * 2u + 1u] = Clamp16((mix_r * main_r) >> kMainShift);
    }
}

void SpuFinalizeDryChunkSimd(const i32* dry_l, const i32* dry_r, i16* out_interleaved, u32 frames, i32 main_l,
                             i32 main_r) noexcept {
    ActiveSpuSimd().finalize_dry(dry_l, dry_r, out_interleaved, frames, main_l, main_r);
}

i32 SpuFinalizeWetChunkScalar(const i32* dry_l, const i32* dry_r, const i32* rev_out_l, const i32* rev_out_r,
                              i16* out_interleaved, u32 frames, i32 rev_l, i32 rev_r, i32 main_l, i32 main_r) noexcept {
    i32 out_or = 0;
    for (u32 i = 0u; i < frames; ++i) {
        out_or |= rev_out_l[i] | rev_out_r[i];
        const i32 wet_l = (rev_out_l[i] * rev_l) >> kVolShift;
        const i32 wet_r = (rev_out_r[i] * rev_r) >> kVolShift;
        const i32 mix_l = Clamp16((dry_l[i] + wet_l) >> 1);
        const i32 mix_r = Clamp16((dry_r[i] + wet_r) >> 1);
        out_interleaved[static_cast<usize>(i) * 2u] = Clamp16((mix_l * main_l) >> kMainShift);
        out_interleaved[static_cast<usize>(i) * 2u + 1u] = Clamp16((mix_r * main_r) >> kMainShift);
    }
    return out_or;
}

i32 SpuFinalizeWetChunkSimd(const i32* dry_l, const i32* dry_r, const i32* rev_out_l, const i32* rev_out_r,
                            i16* out_interleaved, u32 frames, i32 rev_l, i32 rev_r, i32 main_l, i32 main_r) noexcept {
    return ActiveSpuSimd().finalize_wet(dry_l, dry_r, rev_out_l, rev_out_r, out_interleaved, frames, rev_l, rev_r,
                                        main_l, main_r);
}

void SpuConvertI16ToF32Scalar(const i16* src, f32* dst, usize sample_count) noexcept {
    for (usize i = 0u; i < sample_count; ++i) dst[i] = static_cast<f32>(src[i]) * kInvInt16F;
}

void SpuConvertI16ToF32Simd(const i16* src, f32* dst, usize sample_count) noexcept {
    ActiveSpuSimd().i16_to_f32(src, dst, sample_count);
}

} // namespace bof3::audio
