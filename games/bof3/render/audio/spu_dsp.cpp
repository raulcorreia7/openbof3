#include <bof3/assets/codecs/adpcm.hpp>
#include <bof3/render/audio/spu_synth.hpp>
#include <engine/core/hardware_caps.hpp>

#include <algorithm>
#include <array>
#include <span>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #define BOF3_MEDIA_X86_ATTR 1
  #include <immintrin.h>
#elif defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #define BOF3_MEDIA_MSVC_SSE2 1
  #include <emmintrin.h>
#elif defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
  #define BOF3_MEDIA_NEON 1
  #include <arm_neon.h>
#elif defined(__wasm_simd128__)
  #define BOF3_MEDIA_WASM_SIMD 1
  #include <wasm_simd128.h>
#endif

namespace bof3::audio {

namespace {

constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;
constexpr usize kGaussEntries = 256u;
constexpr usize kGaussRawSize = 512u;
constexpr usize kGaussTaps = 4u;
constexpr usize kGaussLastTap = 3u;
constexpr usize kGaussHalfMask = 0xFFu;
constexpr usize kGaussFullMask = 0x1FFu;
constexpr usize kGaussHalfOffset = 0x100u;
constexpr i32 kGaussFractionShift = 15;

alignas(64) constexpr std::array<i16, kReverbFirTapCount> kReverbFirTaps20 = {
    -2, 4, -20, 70, -206, 532, -1232, 2664, -5920, 20492, 20492, -5920, 2664, -1232, 532, -206, 70, -20, 4, -2,
};

// Exact 512-entry hardware Gaussian interpolation table.
constexpr std::array<i16, kGaussRawSize> kGaussRaw = {
    -1,    -1,    -1,    -1,    -1,    -1,    -1,    -1,    -1,    -1,    -1,    -1,    -1,    -1,    -1,    -1,
    0,     0,     0,     0,     0,     0,     0,     1,     1,     1,     1,     2,     2,     2,     3,     3,
    3,     4,     4,     5,     5,     6,     7,     7,     8,     9,     9,     10,    11,    12,    13,    14,
    15,    16,    17,    18,    19,    21,    22,    24,    25,    27,    28,    30,    32,    33,    35,    37,
    39,    41,    44,    46,    48,    51,    53,    56,    58,    61,    64,    67,    70,    73,    77,    80,
    84,    87,    91,    95,    99,    103,   107,   111,   116,   120,   125,   130,   135,   140,   145,   150,
    156,   161,   167,   173,   179,   186,   192,   199,   205,   212,   219,   227,   234,   242,   250,   257,
    266,   274,   283,   291,   300,   309,   319,   328,   338,   348,   358,   369,   379,   390,   401,   412,
    424,   436,   448,   460,   473,   485,   498,   512,   525,   539,   553,   567,   582,   597,   612,   627,
    643,   659,   675,   692,   708,   726,   743,   761,   779,   797,   816,   835,   854,   874,   894,   914,
    935,   956,   977,   999,   1020,  1043,  1066,  1089,  1112,  1136,  1160,  1184,  1209,  1234,  1260,  1286,
    1312,  1339,  1366,  1394,  1422,  1450,  1479,  1508,  1537,  1567,  1598,  1628,  1660,  1691,  1723,  1756,
    1789,  1822,  1856,  1890,  1924,  1959,  1995,  2031,  2067,  2104,  2141,  2179,  2217,  2256,  2295,  2334,
    2374,  2415,  2456,  2497,  2539,  2582,  2624,  2668,  2712,  2756,  2801,  2846,  2892,  2938,  2985,  3032,
    3079,  3128,  3176,  3225,  3275,  3325,  3376,  3427,  3479,  3531,  3584,  3637,  3691,  3745,  3799,  3855,
    3910,  3967,  4023,  4081,  4138,  4197,  4255,  4315,  4374,  4435,  4495,  4557,  4619,  4681,  4744,  4807,
    4871,  4935,  5000,  5065,  5131,  5197,  5264,  5332,  5399,  5468,  5536,  5606,  5676,  5746,  5817,  5888,
    5959,  6032,  6104,  6177,  6251,  6325,  6400,  6475,  6550,  6626,  6702,  6779,  6856,  6934,  7012,  7091,
    7170,  7249,  7329,  7409,  7490,  7571,  7653,  7735,  7817,  7900,  7983,  8066,  8150,  8234,  8319,  8404,
    8489,  8575,  8661,  8748,  8834,  8922,  9009,  9097,  9185,  9273,  9362,  9451,  9541,  9630,  9720,  9811,
    9901,  9992,  10083, 10174, 10266, 10358, 10450, 10542, 10635, 10727, 10820, 10913, 11007, 11100, 11194, 11288,
    11382, 11476, 11571, 11665, 11760, 11855, 11950, 12045, 12140, 12236, 12331, 12427, 12522, 12618, 12714, 12809,
    12905, 13001, 13097, 13193, 13289, 13385, 13481, 13577, 13673, 13769, 13865, 13961, 14056, 14152, 14248, 14343,
    14439, 14534, 14630, 14725, 14820, 14915, 15010, 15104, 15199, 15293, 15387, 15481, 15575, 15669, 15762, 15855,
    15948, 16041, 16133, 16226, 16317, 16409, 16500, 16592, 16682, 16773, 16863, 16953, 17042, 17131, 17220, 17308,
    17396, 17484, 17571, 17658, 17744, 17830, 17916, 18001, 18086, 18170, 18254, 18337, 18420, 18502, 18584, 18665,
    18746, 18826, 18905, 18985, 19063, 19141, 19219, 19295, 19372, 19447, 19522, 19597, 19671, 19744, 19816, 19888,
    19959, 20030, 20100, 20169, 20238, 20306, 20373, 20439, 20505, 20570, 20634, 20698, 20760, 20822, 20884, 20944,
    21004, 21063, 21121, 21178, 21235, 21290, 21345, 21399, 21452, 21505, 21556, 21607, 21657, 21706, 21754, 21801,
    21848, 21893, 21938, 21982, 22025, 22066, 22107, 22148, 22187, 22225, 22262, 22299, 22334, 22369, 22402, 22435,
    22467, 22498, 22527, 22556, 22584, 22611, 22637, 22662, 22686, 22709, 22731, 22752, 22772, 22791, 22809, 22826,
    22842, 22857, 22872, 22885, 22897, 22908, 22918, 22927, 22935, 22942, 22948, 22953, 22957, 22960, 22962, 22963,
};

consteval std::array<std::array<i16, kGaussTaps>, kGaussEntries> BuildGaussTable() {
    std::array<std::array<i16, kGaussTaps>, kGaussEntries> table{};
    for (usize frac = 0u; frac < kGaussEntries; ++frac) {
        table[frac][0] = kGaussRaw[kGaussHalfMask - frac];
        table[frac][1] = kGaussRaw[kGaussFullMask - frac];
        table[frac][2] = kGaussRaw[kGaussHalfOffset + frac];
        table[frac][kGaussLastTap] = kGaussRaw[frac];
    }
    return table;
}

alignas(64) constexpr auto kGauss = BuildGaussTable();

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return static_cast<i16>(std::clamp(value, kI16Min, kI16Max));
}

} // namespace

void DecodeAdpcmBlock(const u8 block[kAdpcmBlockBytes], i16& prev1, i16& prev2, i16 out[kAdpcmBlockSamples]) noexcept {
    assets::codecs::adpcm::PredictorState state{prev1, prev2};
    assets::codecs::adpcm::DecodeBlock(std::as_bytes(std::span<const u8, kAdpcmBlockBytes>{block, kAdpcmBlockBytes}),
                                       state, std::span<i16, kAdpcmBlockSamples>{out, kAdpcmBlockSamples});
    prev1 = state.prev1;
    prev2 = state.prev2;
}

i16 GaussInterpolate(u32 frac_index, i16 s0, i16 s1, i16 s2, i16 s3) noexcept {
    const auto& g = kGauss[frac_index & kGaussHalfMask];
    i32 acc = (static_cast<i32>(g[0]) * static_cast<i32>(s0)) >> kGaussFractionShift;
    acc += (static_cast<i32>(g[1]) * static_cast<i32>(s1)) >> kGaussFractionShift;
    acc += (static_cast<i32>(g[2]) * static_cast<i32>(s2)) >> kGaussFractionShift;
    acc += (static_cast<i32>(g[kGaussLastTap]) * static_cast<i32>(s3)) >> kGaussFractionShift;
    return Clamp16(acc);
}

const i16* SpuGaussTableData() noexcept {
    return &kGauss[0][0];
}

i32 ReverbFirDot20Scalar(const i16* samples) noexcept {
    constexpr usize kHalfTaps = kReverbFirTapCount / 2u;
    i32 acc = 0;
    for (usize i = 0u; i < kHalfTaps; ++i) {
        acc += static_cast<i32>(kReverbFirTaps20[i]) *
               (static_cast<i32>(samples[i]) + static_cast<i32>(samples[kReverbFirTapCount - 1u - i]));
    }
    return acc;
}

namespace {

using ReverbFirFn = i32 (*)(const i16*) noexcept;

#if defined(BOF3_MEDIA_X86_ATTR)
__attribute__((target("sse2"))) i32 ReverbFirDot20Sse2(const i16* samples) noexcept {
    constexpr usize kVecHalf = 8u;
    constexpr usize kVecTail = 16u;
    constexpr i32 kShuffleHiLo = _MM_SHUFFLE(1, 0, 3, 2);
    constexpr i32 kShufflePairs = _MM_SHUFFLE(2, 3, 0, 1);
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

__attribute__((target("avx2"))) i32 ReverbFirDot20Avx2(const i16* samples) noexcept {
    constexpr usize kVecTail = 16u;
    constexpr i32 kShuffleHiLo = _MM_SHUFFLE(1, 0, 3, 2);
    constexpr i32 kShufflePairs = _MM_SHUFFLE(2, 3, 0, 1);
    const __m256i s01 = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(samples));
    const __m256i t01 = _mm256_load_si256(reinterpret_cast<const __m256i*>(kReverbFirTaps20.data()));
    const __m256i prod = _mm256_madd_epi16(s01, t01);
    const __m128i lo = _mm256_castsi256_si128(prod);
    const __m128i hi = _mm256_extracti128_si256(prod, 1);
    const __m128i s2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(samples + kVecTail));
    const __m128i t2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(kReverbFirTaps20.data() + kVecTail));
    __m128i acc = _mm_add_epi32(_mm_add_epi32(lo, hi), _mm_madd_epi16(s2, t2));
    acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, kShuffleHiLo));
    acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, kShufflePairs));
    return _mm_cvtsi128_si32(acc);
}
#elif defined(BOF3_MEDIA_MSVC_SSE2)
i32 ReverbFirDot20Sse2(const i16* samples) noexcept {
    constexpr usize kVecHalf = 8u;
    constexpr usize kVecTail = 16u;
    constexpr i32 kShuffleHiLo = _MM_SHUFFLE(1, 0, 3, 2);
    constexpr i32 kShufflePairs = _MM_SHUFFLE(2, 3, 0, 1);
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
#elif defined(BOF3_MEDIA_NEON)
i32 ReverbFirDot20Neon(const i16* samples) noexcept {
    constexpr usize kVecHalf = 8u;
    constexpr usize kVecTail = 16u;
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
    const int32x2_t sum = vadd_s32(vget_low_s32(acc), vget_high_s32(acc));
    return vget_lane_s32(vpadd_s32(sum, sum), 0);
  #endif
}
#elif defined(BOF3_MEDIA_WASM_SIMD)
i32 ReverbFirDot20Wasm(const i16* samples) noexcept {
    constexpr usize kVecHalf = 8u;
    constexpr usize kVecTail = 16u;
    const v128_t s0 = wasm_v128_load(samples);
    const v128_t s1 = wasm_v128_load(samples + kVecHalf);
    const v128_t s2 = wasm_v128_load64_zero(samples + kVecTail);
    const v128_t t0 = wasm_v128_load(kReverbFirTaps20.data());
    const v128_t t1 = wasm_v128_load(kReverbFirTaps20.data() + kVecHalf);
    const v128_t t2 = wasm_v128_load64_zero(kReverbFirTaps20.data() + kVecTail);
    v128_t acc = wasm_i32x4_add(wasm_i32x4_dot_i16x8(s0, t0), wasm_i32x4_dot_i16x8(s1, t1));
    acc = wasm_i32x4_add(acc, wasm_i32x4_dot_i16x8(s2, t2));
    return wasm_i32x4_extract_lane(acc, 0) + wasm_i32x4_extract_lane(acc, 1) + wasm_i32x4_extract_lane(acc, 2) +
           wasm_i32x4_extract_lane(acc, 3);
}
#endif

ReverbFirFn SelectReverbFir() noexcept {
#if defined(BOF3_MEDIA_X86_ATTR)
    const ::core::CpuCapabilities& caps = ::core::CpuFeatures();
    if (caps.has_avx2) return &ReverbFirDot20Avx2;
    if (caps.has_sse2) return &ReverbFirDot20Sse2;
#elif defined(BOF3_MEDIA_MSVC_SSE2)
    return &ReverbFirDot20Sse2;
#elif defined(BOF3_MEDIA_NEON)
    return &ReverbFirDot20Neon;
#elif defined(BOF3_MEDIA_WASM_SIMD)
    return &ReverbFirDot20Wasm;
#endif
    return &ReverbFirDot20Scalar;
}

} // namespace

i32 ReverbFirDot20Simd(const i16* samples) noexcept {
    static const ReverbFirFn k_fn = SelectReverbFir();
    return k_fn(samples);
}

} // namespace bof3::audio
