#include <bof3/media/spu_synth.hpp>

#include <algorithm>
#include <array>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
  #define BOF3_MEDIA_SSE2 1
  #include <emmintrin.h>
#elif defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
  #define BOF3_MEDIA_NEON 1
  #include <arm_neon.h>
#endif

namespace bof3::media {

namespace {

constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;
constexpr usize kAdpcmDataBytes = 14u;
constexpr u8 kNibbleMask = 0x0Fu;
constexpr u32 kNibbleBits = 4u;
constexpr u32 kAdpcmNibbleShift = 12u;
constexpr i32 kMaxAdpcmShift = 12;
constexpr i32 kReservedAdpcmShift = 9;
constexpr i32 kMaxAdpcmFilter = 4;
constexpr i32 kAdpcmPredictorShift = 6;

constexpr usize kGaussEntries = 256u;
constexpr usize kGaussRawSize = 512u;
constexpr usize kGaussTaps = 4u;
constexpr usize kGaussLastTap = 3u;
constexpr usize kGaussHalfMask = 0xFFu;
constexpr usize kGaussFullMask = 0x1FFu;
constexpr usize kGaussHalfOffset = 0x100u;
constexpr i32 kGaussFractionShift = 15;

constexpr std::array<i32, 5> kAdpcmPos = {0, 60, 115, 98, 122};
constexpr std::array<i32, 5> kAdpcmNeg = {0, 0, -52, -55, -60};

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
    i32 shift = static_cast<i32>(block[0] & kNibbleMask);
    if (shift > kMaxAdpcmShift) shift = kReservedAdpcmShift;
    i32 filter = static_cast<i32>((block[0] >> kNibbleBits) & kNibbleMask);
    if (filter > kMaxAdpcmFilter) filter = 0;

    const i32 f0 = kAdpcmPos[static_cast<usize>(filter)];
    const i32 f1 = kAdpcmNeg[static_cast<usize>(filter)];
    i32 p1 = prev1;
    i32 p2 = prev2;

    for (usize i = 0u; i < kAdpcmDataBytes; ++i) {
        const u8 packed = block[2u + i];
        const auto lo = static_cast<u16>(packed & kNibbleMask);
        const i32 scaled0 = static_cast<i32>(static_cast<i16>(lo << kAdpcmNibbleShift)) >> shift;
        const i32 pred0 = ((p1 * f0) >> kAdpcmPredictorShift) + ((p2 * f1) >> kAdpcmPredictorShift);
        const i16 s0 = Clamp16(scaled0 + pred0);
        out[i * 2u] = s0;
        p2 = p1;
        p1 = s0;

        const auto hi = static_cast<u16>(packed >> kNibbleBits);
        const i32 scaled1 = static_cast<i32>(static_cast<i16>(hi << kAdpcmNibbleShift)) >> shift;
        const i32 pred1 = ((p1 * f0) >> kAdpcmPredictorShift) + ((p2 * f1) >> kAdpcmPredictorShift);
        const i16 s1 = Clamp16(scaled1 + pred1);
        out[i * 2u + 1u] = s1;
        p2 = p1;
        p1 = s1;
    }

    prev1 = static_cast<i16>(p1);
    prev2 = static_cast<i16>(p2);
}

i16 GaussInterpolate(u32 frac_index, i16 s0, i16 s1, i16 s2, i16 s3) noexcept {
    const auto& g = kGauss[frac_index & kGaussHalfMask];
    i32 acc = (static_cast<i32>(g[0]) * static_cast<i32>(s0)) >> kGaussFractionShift;
    acc += (static_cast<i32>(g[1]) * static_cast<i32>(s1)) >> kGaussFractionShift;
    acc += (static_cast<i32>(g[2]) * static_cast<i32>(s2)) >> kGaussFractionShift;
    acc += (static_cast<i32>(g[kGaussLastTap]) * static_cast<i32>(s3)) >> kGaussFractionShift;
    return Clamp16(acc);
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

i32 ReverbFirDot20Simd(const i16* samples) noexcept {
#if defined(BOF3_MEDIA_SSE2)
    constexpr usize kVecHalf = 8u;
    constexpr usize kVecTail = 16u;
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
#elif defined(BOF3_MEDIA_NEON)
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
    return vaddvq_s32(acc);
#else
    return ReverbFirDot20Scalar(samples);
#endif
}

} // namespace bof3::media
