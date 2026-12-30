#pragma once

#include "compat/compat_platform.hpp"
#include "compat/spu/audio.h"
#include "compat/spu/spu.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
  #define REVERB_ARCH_X86 1
  #if defined(__GNUC__) || defined(__clang__)
    #define REVERB_TARGET_SSE2 __attribute__((target("sse2")))
    #define REVERB_TARGET_AVX2 __attribute__((target("avx2")))
  #else
    #define REVERB_TARGET_SSE2
    #define REVERB_TARGET_AVX2
  #endif
#elif defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
  #define REVERB_ARCH_ARM 1
  #define REVERB_TARGET_SSE2
  #define REVERB_TARGET_AVX2
#else
  #define REVERB_TARGET_SSE2
  #define REVERB_TARGET_AVX2
#endif

namespace psx::detail {
inline constexpr u32 kRamMask = static_cast<u32>(kSPURamSize - 1U);
inline constexpr usize kVoiceWindowPrefix = 7U;
inline constexpr usize kVoiceWindowGaussOffset = kVoiceWindowPrefix - 3U;
inline constexpr usize kGaussHistoryPushedMax = 3U;
inline constexpr usize kSincTaps = 8U;
inline constexpr usize kSincPhases = 256U;
inline constexpr usize kSincTableEntries = kSincPhases + 1U;
inline constexpr usize kCubicTaps = 4U;
inline constexpr usize kCacheLineAlign = 64U;
[[maybe_unused]] inline constexpr usize kSseFloatLanes = 4U;
[[maybe_unused]] inline constexpr usize kAvxFloatLanes = 8U;
inline constexpr float kInvPitchFrac = 1.0F / 4096.0F;
inline constexpr float kInvInt16F = 1.0F / 32768.0F;
inline constexpr float kInt16ScaleF = 32768.0F;
inline constexpr float kInvQ8F = 1.0F / 256.0F;
inline constexpr float kHalfF = 0.5F;
inline constexpr float kCubicTwoF = 2.0F;
inline constexpr float kCubicThreeF = 3.0F;
inline constexpr float kCubicFourF = 4.0F;
inline constexpr float kCubicFiveF = 5.0F;
inline constexpr float kStereoWidthMin = 0.0F;
inline constexpr float kStereoWidthMax = 1.5F;
inline constexpr float kDcBlockCutoffHz = 12.0F;
inline constexpr float kLimiterThreshold = 0.84139514F;
inline constexpr float kLimiterHeadroom = 1.0F - kLimiterThreshold;
inline constexpr u32 kBlockCounterLimit = static_cast<u32>(kAdpcmBlockSamples) << 12U;
inline constexpr usize kAdpcmDataBytes = 14U;
inline constexpr usize kGaussEntries = 256U;
inline constexpr usize kGaussRawSize = 512U;
inline constexpr usize kGaussTaps = 4U;
inline constexpr usize kGaussLastTap = 3U;
inline constexpr usize kVoiceCapture3 = 3U;
inline constexpr u32 kCaptureSlotV3 = 3U;
inline constexpr u32 kU16Mask = 0xFFFFU;
inline constexpr usize kLoVoiceCount = 16U;
inline constexpr usize kHiVoiceCount = 8U;
inline constexpr unsigned kHalfwordBits = 16U;
inline constexpr usize kBlockMaxFrames = 256U;
inline constexpr usize kVoiceRegStride = 8U;
inline constexpr usize kVoiceRegBytes = 16U;
inline constexpr usize kVoiceTableEnd = kSPUNumVoices * kVoiceRegBytes;

inline constexpr u32 kAddrShift = 3U;
inline constexpr u32 kPitchShift = 12U;
inline constexpr u32 kPitchMax = 0x4000U;
inline constexpr u32 kGaussIndexShift = 4U;
inline constexpr u32 kGaussIndexMask = 0xFFU;
inline constexpr u32 kFractionBits = 15U;
inline constexpr i32 kLevelMax = 0x7FFF;
inline constexpr i32 kExpAttackKnee = 0x6000;
inline constexpr i32 kSustainLevelUnit = 0x800;
inline constexpr i32 kRatePivot = 11;
inline constexpr i32 kMaxWaitShift = 40;
inline constexpr i64 kExpSlowdown = 4;
inline constexpr i32 kPmonBias = 0x8000;

inline constexpr u8 kFlagEnd = 0x01U;
inline constexpr u8 kFlagRepeat = 0x02U;
inline constexpr u8 kFlagLoopStart = 0x04U;
inline constexpr int kMaxAdpcmShift = 12;
inline constexpr int kReservedAdpcmShift = 9;
inline constexpr int kMaxAdpcmFilter = 4;
inline constexpr int kAdpcmPredictorShift = 6;
inline constexpr unsigned kAdpcmNibbleShift = 12U;
inline constexpr unsigned kNibbleBits = 4U;
inline constexpr u8 kSpuNibbleMask = 0x0FU;

// Register halfword indices (byte offset >> 1).
inline constexpr usize kRegMainVolL = 0x180U >> 1U;
inline constexpr usize kRegMainVolR = 0x182U >> 1U;
inline constexpr usize kRegRevVolL = 0x184U >> 1U;
inline constexpr usize kRegRevVolR = 0x186U >> 1U;
inline constexpr usize kRegKeyOnLo = 0x188U >> 1U;
inline constexpr usize kRegKeyOnHi = 0x18AU >> 1U;
inline constexpr usize kRegKeyOffLo = 0x18CU >> 1U;
inline constexpr usize kRegKeyOffHi = 0x18EU >> 1U;
inline constexpr usize kRegPmonLo = 0x190U >> 1U;
inline constexpr usize kRegPmonHi = 0x192U >> 1U;
inline constexpr usize kRegNonLo = 0x194U >> 1U;
inline constexpr usize kRegNonHi = 0x196U >> 1U;
inline constexpr usize kRegEonLo = 0x198U >> 1U;
inline constexpr usize kRegEonHi = 0x19AU >> 1U;
inline constexpr usize kRegEndxLo = 0x19CU >> 1U;
inline constexpr usize kRegEndxHi = 0x19EU >> 1U;
inline constexpr usize kRegRevBase = 0x1A2U >> 1U;
inline constexpr usize kRegTransAddr = 0x1A6U >> 1U;
inline constexpr usize kRegTransFifo = 0x1A8U >> 1U;
inline constexpr usize kRegSPUCnt = 0x1AAU >> 1U;
inline constexpr usize kRegSPUStat = 0x1AEU >> 1U;
inline constexpr usize kRegCdVolL = 0x1B0U >> 1U;
inline constexpr usize kRegCdVolR = 0x1B2U >> 1U;
inline constexpr usize kRegMainVolCurL = 0x1B8U >> 1U;
inline constexpr usize kRegMainVolCurR = 0x1BAU >> 1U;
inline constexpr usize kRegRevBaseIdx = 0x1C0U >> 1U;

// Voice register offsets within a 16-byte voice slot (in halfwords).
inline constexpr usize kVoiceVolL = 0U;
inline constexpr usize kVoiceVolR = 1U;
inline constexpr usize kVoicePitch = 2U;
inline constexpr usize kVoiceAddr = 3U;
inline constexpr usize kVoiceAdsr1 = 4U;
inline constexpr usize kVoiceAdsr2 = 5U;
inline constexpr usize kVoiceEnvX = 6U;
inline constexpr usize kVoiceLoopAddr = 7U;

// SPUCNT / SPUSTAT bit masks.
inline constexpr u16 kCntCdEnable = 1U << 0U;
inline constexpr u16 kCntCdReverb = 1U << 2U;
inline constexpr u16 kCntRevMasterEnable = 1U << 7U;
inline constexpr u16 kCntMuteSPU = 1U << 14U;
inline constexpr u16 kCntSPUEnable = 1U << 15U;
inline constexpr u16 kStatModeMask = 0x003FU;
inline constexpr u16 kStatCaptureHalf = 1U << 11U;
inline constexpr u16 kBootMainVol = 0x3FFFU;
inline constexpr u16 kBootCdVol = 0x7FFFU;
inline constexpr u16 kVolSweepBit = 0x8000U;
inline constexpr u16 kVolExpBit = 0x4000U;
inline constexpr u16 kVolDecBit = 0x2000U;
inline constexpr u16 kVolNegBit = 0x1000U;
inline constexpr u16 kVolFixedMask = 0x7FFFU;

// Reverb register indices relative to 0x1C0.
inline constexpr usize kRevDApf1 = 0U;
inline constexpr usize kRevDApf2 = 1U;
inline constexpr usize kRevVIir = 2U;
inline constexpr usize kRevVComb1 = 3U;
inline constexpr usize kRevVComb2 = 4U;
inline constexpr usize kRevVComb3 = 5U;
inline constexpr usize kRevVComb4 = 6U;
inline constexpr usize kRevVWall = 7U;
inline constexpr usize kRevVApf1 = 8U;
inline constexpr usize kRevVApf2 = 9U;
inline constexpr usize kRevMLSame = 10U;
inline constexpr usize kRevMRSame = 11U;
inline constexpr usize kRevMLComb1 = 12U;
inline constexpr usize kRevMRComb1 = 13U;
inline constexpr usize kRevMLComb2 = 14U;
inline constexpr usize kRevMRComb2 = 15U;
inline constexpr usize kRevDLSame = 16U;
inline constexpr usize kRevDRSame = 17U;
inline constexpr usize kRevMLDiff = 18U;
inline constexpr usize kRevMRDiff = 19U;
inline constexpr usize kRevMLComb3 = 20U;
inline constexpr usize kRevMRComb3 = 21U;
inline constexpr usize kRevMLComb4 = 22U;
inline constexpr usize kRevMRComb4 = 23U;
inline constexpr usize kRevDLDiff = 24U;
inline constexpr usize kRevDRDiff = 25U;
inline constexpr usize kRevMLApf1 = 26U;
inline constexpr usize kRevMRApf1 = 27U;
inline constexpr usize kRevMLApf2 = 28U;
inline constexpr usize kRevMRApf2 = 29U;
inline constexpr usize kRevVLIn = 30U;
inline constexpr usize kRevVRIn = 31U;

inline constexpr u32 kCaptureStride = 0x400U;
inline constexpr u32 kCaptureSlotCount = 4U;
inline constexpr u32 kCaptureAreaEnd = kCaptureStride * kCaptureSlotCount;
inline constexpr u16 kCaptureMask = 0x3FFU;
inline constexpr u16 kCaptureHalfBit = 0x200U;
inline constexpr u32 kReverbInSize = 64U;
inline constexpr u32 kReverbInMask = kReverbInSize - 1U;
inline constexpr u32 kReverbHalfSize = 32U;
inline constexpr u32 kReverbHalfMask = kReverbHalfSize - 1U;
inline constexpr u32 kReverbOutSize = 32U;
inline constexpr u32 kReverbOutMask = kReverbOutSize - 1U;
inline constexpr u32 kReverbDownDelay = 19U;
inline constexpr u32 kReverbUpDelay = 10U;
inline constexpr int kReverbUpTaps = 20;
inline constexpr u8 kReverbScanDelayBlocks = 8U;
inline constexpr usize kReverbCombCount = 4U;
inline constexpr usize kReverbComb3Idx = 3U;
inline constexpr u32 kNoiseTimerBase = 0x20000U;
inline constexpr i32 kMixGainUnityQ8 = 256;
inline constexpr unsigned kMixGainShiftQ8 = 8U;
inline constexpr u16 kNoiseStepBias = 4U;
inline constexpr unsigned kNoiseStepShift = 8U;
inline constexpr unsigned kNoiseFreqShift = 10U;
inline constexpr u16 kNoiseStepMask = 3U;
inline constexpr u16 kNoiseShiftMask = 15U;

inline void WriteRamLe16(u8* ram, u32 addr, i16 value) noexcept {
    if constexpr (std::endian::native == std::endian::little) {
        psx::compat::MemoryCopy(&ram[addr], &value, sizeof(value));
    } else {
        psx::compat::WriteLe16(&ram[addr], static_cast<u16>(value));
    }
}

[[nodiscard]] inline i32 LoadRamLeS16Ptr(const u8* ptr) noexcept {
    if constexpr (std::endian::native == std::endian::little) {
        i16 val = 0;
        std::memcpy(&val, ptr, sizeof(val));
        return val;
    } else {
        return static_cast<i16>(psx::compat::ReadLe16(ptr));
    }
}

inline void StoreRamLeS16Ptr(u8* ptr, i32 value) noexcept {
    const i16 clamped = psx::compat::Clamp16(value);
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(ptr, &clamped, sizeof(clamped));
    } else {
        psx::compat::WriteLe16(ptr, static_cast<u16>(clamped));
    }
}

[[nodiscard]] inline i32 Mul15Coeff(i32 sample, i32 coeff) noexcept {
    const auto prod = static_cast<i32>(static_cast<u32>(sample) * static_cast<u32>(coeff));
    return prod >> kFractionBits;
}

[[nodiscard]] inline i16 FixedVolume(u16 reg) noexcept {
    return static_cast<i16>(static_cast<u16>(reg & kVolFixedMask) << 1U);
}

[[nodiscard]] inline i32 Mul15(i32 sample, u16 reg) noexcept {
    const auto coeff = static_cast<i32>(static_cast<i16>(reg));
    const auto prod = static_cast<i32>(static_cast<u32>(sample) * static_cast<u32>(coeff));
    return prod >> kFractionBits;
}

[[nodiscard]] inline float FlushDenormalF(float value) noexcept {
    constexpr float kDenormalThreshold = 1e-24F;
    return (value > -kDenormalThreshold && value < kDenormalThreshold) ? 0.0F : value;
}

[[nodiscard]] inline i32 RegBytes(u16 reg_val) noexcept {
    return static_cast<i32>(reg_val) << kAddrShift;
}

using ReverbFirDot20Fn = i32 (*)(const i16*) noexcept;
using Sinc8DotFn = float (*)(const i16*, const float*) noexcept;
using CubicHermiteDotFn = float (*)(const i16*, float) noexcept;
using StereoWidthFn = void (*)(float*, usize, float) noexcept;
using SoftLimiterFn = void (*)(float*, usize) noexcept;

struct SpuSimdOps {
    ReverbFirDot20Fn fir_dot20 = nullptr;
    Sinc8DotFn sinc8_dot = nullptr;
    CubicHermiteDotFn cubic_hermite_dot = nullptr;
    StereoWidthFn stereo_width = nullptr;
    SoftLimiterFn soft_limiter = nullptr;
};

[[nodiscard]] inline double Sinc(double x) noexcept {
    constexpr double kSincEpsilon = 1e-9;
    if (std::fabs(x) < kSincEpsilon) {
        return 1.0;
    }
    const double px = std::numbers::pi * x;
    return std::sin(px) / px;
}

[[nodiscard]] inline double BesselI0(double x) noexcept {
    constexpr int kBesselMaxTerms = 64;
    constexpr double kBesselEpsilon = 1e-16;
    const double y = (0.25 * x) * x;
    double sum = 1.0;
    double term = 1.0;
    for (int k = 1; k < kBesselMaxTerms; ++k) {
        term *= y / (static_cast<double>(k) * static_cast<double>(k));
        sum += term;
        if (term < kBesselEpsilon * sum) {
            break;
        }
    }
    return sum;
}

[[nodiscard]] inline i16 FloatToS16(float value) noexcept {
    const float clamped = psx::compat::Clamp(value, -32768.0F, 32767.0F);
    return static_cast<i16>(psx::compat::RoundAwayFromZero(clamped));
}

void WarmSpuVoiceTables() noexcept;
void WarmSpuReverbTables() noexcept;
[[nodiscard]] const SpuSimdOps& GetSpuSimdOps(ReverbSimdKernel kernel) noexcept;
void ApplyDcBlockerScalar(float* stereo, usize frames, std::array<float, 2>& x_prev,
                          std::array<float, 2>& y_prev) noexcept;
void StepVolumeSweepSlow(VolumeSweep& sweep, u16 reg);
i32 StepSweepAndCurrent(VolumeSweep& sweep, u16 reg, bool fixed, i16 fixed_val);
void DecodeAdpcmBlockDirect(const u8* block, i16& prev1, i16& prev2, i16* out) noexcept;
} // namespace psx::detail

namespace psx {

struct SPU::DecodedBlockCache {
    static constexpr usize kBlockCount = 256U;
    static constexpr usize kBlockMask = kBlockCount - 1U;

    struct alignas(detail::kCacheLineAlign) DecodedBlock {
        u64 raw0 = 0U;
        u64 raw1 = 0U;
        u32 prev_key = 0U;
        i16 out_prev1 = 0;
        i16 out_prev2 = 0;
        std::array<i16, kAdpcmBlockSamples> samples{};
        bool valid = false;
    };

    void Clear() noexcept;
    void InvalidateRange(u32 offset, u32 size) noexcept;
    void Decode(u32 addr, const u8* raw, i16& prev1, i16& prev2, i16* out) noexcept;

private:
    static constexpr unsigned kBlockAddrShift = 4U;
    std::array<DecodedBlock, kBlockCount> m_blocks{};
};

struct SPU::StudioHdReverbState {
    static constexpr usize kCombCount = 4U;
    static constexpr usize kAllpassCount = 2U;
    static constexpr usize kStereoSpread = 23U;
    static constexpr std::array<usize, kCombCount> kCombLensL = {1557U, 1617U, 1491U, 1422U};
    static constexpr std::array<usize, kCombCount> kCombLensR = {
        kCombLensL[0] + kStereoSpread,
        kCombLensL[1] + kStereoSpread,
        kCombLensL[2] + kStereoSpread,
        kCombLensL[3] + kStereoSpread,
    };
    static constexpr std::array<usize, kAllpassCount> kApfLensL = {556U, 441U};
    static constexpr std::array<usize, kAllpassCount> kApfLensR = {
        kApfLensL[0] + kStereoSpread,
        kApfLensL[1] + kStereoSpread,
    };
    static constexpr usize kMaxCombLen = 1700U;
    static constexpr usize kMaxApfLen = 640U;
    static constexpr float kAllpassGain = 0.5F;
    static constexpr float kInputScale = 0.015F;
    static constexpr float kOutputScale = 0.25F;
    static constexpr float kInvInt16 = 1.0F / 32768.0F;
    static constexpr float kInt16Scale = 32768.0F;
    static constexpr float kFeedbackBase = 0.55F;
    static constexpr float kFeedbackRange = 0.37F;
    static constexpr float kDampBase = 0.12F;
    static constexpr float kDampRange = 0.43F;

    std::array<std::array<std::array<float, kMaxCombLen>, kCombCount>, 2> comb_buf{};
    std::array<std::array<float, kCombCount>, 2> comb_lp{};
    std::array<std::array<usize, kCombCount>, 2> comb_pos{};
    std::array<std::array<std::array<float, kMaxApfLen>, kAllpassCount>, 2> apf_buf{};
    std::array<std::array<usize, kAllpassCount>, 2> apf_pos{};
    u32 quiet_samples = 0U;

    void Reset() noexcept;
    float StepChannel(usize ch, float input, float feedback, float damp, ReverbSimdKernel kernel) noexcept;
};

struct SPU::ReverbBlockParams {
    u32 base = 0U;
    i32 span = 0;
    bool write_enabled = false;
    ReverbSimdKernel simd_kernel = ReverbSimdKernel::Scalar;
    i32 v_wall = 0;
    i32 v_iir = 0;
    i32 v_comb1 = 0;
    i32 v_comb2 = 0;
    i32 v_comb3 = 0;
    i32 v_comb4 = 0;
    i32 v_apf1 = 0;
    i32 v_apf2 = 0;
    std::array<i32, 2> v_in{};
    std::array<i32, 2> m_same{};
    std::array<i32, 2> m_same_prev{};
    std::array<i32, 2> d_same{};
    std::array<i32, 2> m_diff{};
    std::array<i32, 2> m_diff_prev{};
    std::array<i32, 2> d_diff_other{};
    std::array<std::array<i32, detail::kReverbCombCount>, 2> m_comb{};
    std::array<i32, 2> m_apf1{};
    std::array<i32, 2> d_apf1{};
    std::array<i32, 2> m_apf2{};
    std::array<i32, 2> d_apf2{};
};

struct SPU::VoiceBlockCtx {
    bool use_noise = false;
    bool use_pmon = false;
    bool record_prev = false;
    bool reverb_send = false;
    const i16* noise_buf = nullptr;
    i16* prev_voice_buf = nullptr;
    i32* dry_l = nullptr;
    i32* dry_r = nullptr;
    i32* rev_l = nullptr;
    i32* rev_r = nullptr;
    i16* cap_v1 = nullptr;
    i16* cap_v3 = nullptr;
};

struct SPU::VoiceBlockParams {
    u16 reg_vl = 0U;
    u16 reg_vr = 0U;
    u32 pitch = 0U;
    u32 clamped_pitch = 0U;
    bool fixed_vl = false;
    bool fixed_vr = false;
    i16 fixed_vl_val = 0;
    i16 fixed_vr_val = 0;
    i32 bus_gain = detail::kMixGainUnityQ8;
};

struct SPU::VoiceBlockCtxFloat {
    bool use_noise = false;
    bool use_pmon = false;
    bool record_prev = false;
    bool reverb_send = false;
    const i16* noise_buf = nullptr;
    i16* prev_voice_buf = nullptr;
    float* dry_l = nullptr;
    float* dry_r = nullptr;
    float* rev_l = nullptr;
    float* rev_r = nullptr;
    i16* cap_v1 = nullptr;
    i16* cap_v3 = nullptr;
};

[[nodiscard]] bool IsReverbSimdKernelSupported(ReverbSimdKernel kernel) noexcept;
[[nodiscard]] i32 ReverbFirDot20ForTest(const i16* samples, ReverbSimdKernel kernel) noexcept;
[[nodiscard]] float Sinc8DotForTest(const i16* samples, const float* weights, ReverbSimdKernel kernel) noexcept;
[[nodiscard]] float CubicHermiteDotForTest(const i16* samples, float frac, ReverbSimdKernel kernel) noexcept;
void ApplyStereoWidthFloatForTest(float* interleaved_stereo, usize frames, float width,
                                  ReverbSimdKernel kernel) noexcept;
void ApplySoftLimiterFloatForTest(float* samples, usize count, ReverbSimdKernel kernel) noexcept;
void ApplyDcBlockerFloatForTest(float* interleaved_stereo, usize frames, std::array<float, 2>& x_prev,
                                std::array<float, 2>& y_prev) noexcept;

} // namespace psx
