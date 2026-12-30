#include "compat/bus/arena.h"
#include "compat/bus/console.h"
#include "compat/cdrom/disc.h"
#include "compat/compat_platform.hpp"
#include "compat/psyq/_backend.h"
#include "compat/spu/spu_internal.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>
#include <utility>

namespace psx {
using namespace detail;

namespace {
constexpr u32 kDmaBlockBytes = 64U;
static_assert(kSectorSize % kDmaBlockBytes == 0U);
static_assert(static_cast<u8>(VoiceInterpolation::Gaussian) == 0U);
static_assert(static_cast<u8>(VoiceInterpolation::CubicHermite) == 1U);
static_assert(static_cast<u8>(VoiceInterpolation::Sinc8) == 2U);
static_assert(static_cast<u8>(MixQuality::Hardware16) == 0U);
static_assert(static_cast<u8>(MixQuality::StudioFloat32) == 1U);

struct SPUReverbSnapshot {
    u32 cursor = 0U;
    std::array<std::array<i32, 2>, kReverbInSize> input_ring{};
    std::array<std::array<i16, kReverbOutSize>, 2> output_ring{};
    std::array<u32, 2> output_ticks{};
};

constexpr usize kSnapshotVoiceMaskCount = 3U;

struct SPUSnapshotPod {
    std::array<SPUVoice, kSPUNumVoices> voices{};
    VolumeSweep main_vol_l{};
    VolumeSweep main_vol_r{};
    u32 active_mask = 0U;
    u32 music_voice_mask = 0U;
    u32 next_keyon_music_mask = 0U;
    u32 transfer_addr = 0U;
    u32 ticks = 0U;
    i32 noise_timer = 0;
    SPUReverbSnapshot reverb{};
    u16 capture_pos = 0U;
    i16 noise_level = 1;
    std::array<u16, kSPURegHalfwords> regs{};
    std::array<u8, kSPURamSize> ram{};
};

SPUWriteObserver s_write_observer = nullptr;
void* s_write_observer_user = nullptr;
std::atomic<SPUDrainFn> s_spu_drain_fn{nullptr};

} // namespace

SPU::SPU() : m_block_cache(std::make_unique<DecodedBlockCache>()) {}

SPU::~SPU() = default;

void SPU::Init() {
    if (m_initialized) {
        return;
    }
    Reset(false);
    SetRegRaw(kRegSPUCnt, kCntSPUEnable | kCntMuteSPU | kCntCdEnable);
    SetRegRaw(kRegMainVolL, kBootMainVol);
    SetRegRaw(kRegMainVolR, kBootMainVol);
    SetRegRaw(kRegCdVolL, kBootCdVol);
    SetRegRaw(kRegCdVolR, kBootCdVol);
    m_main_vol_l.current = FixedVolume(kBootMainVol);
    m_main_vol_r.current = FixedVolume(kBootMainVol);
    SetRegRaw(kRegMainVolCurL, static_cast<u16>(m_main_vol_l.current));
    SetRegRaw(kRegMainVolCurR, static_cast<u16>(m_main_vol_r.current));
    WarmSpuVoiceTables();
    WarmSpuReverbTables();
    m_initialized = true;
}

void SPU::Reset(bool hot) {
    if (!hot) {
        m_ram.fill(0U);
        m_block_cache->Clear();
        ResetReverbCaches(0U, kReverbInSize, true, true);
    } else {
        ResetReverbCaches(static_cast<u32>(kSPURamSize), kReverbInSize, true, false);
    }
    m_voices = {};
    m_voice_window = {};
    m_regs.fill(0U);
    m_active_mask = 0U;
    m_transfer_addr = 0U;
    m_ticks = 0U;
    m_capture_pos = 0U;
    m_noise_level = 1;
    m_noise_timer = 0;
    m_main_vol_l = {};
    m_main_vol_r = {};
    m_reverb = {};
    m_music_voice_mask = 0U;
    m_next_keyon_music_mask = 0U;
    m_dc_x_prev = {};
    m_dc_y_prev = {};
    m_initialized = true;
    SyncExternalRegs();
}

void SPU::BindExternalRegs(u16* regs) {
    m_external_regs = regs;
    SyncExternalRegs();
}

void SPU::SetRegRaw(usize index, u16 value) {
    m_regs[index] = value;
    if (m_external_regs != nullptr) {
        m_external_regs[index] = value;
    }
}

void SPU::SyncExternalRegs() const {
    if (m_external_regs != nullptr) {
        psx::compat::MemoryCopy(m_external_regs, m_regs.data(), kSPURegBytes);
    }
}

void SPU::SetTransferAddr(u32 addr) {
    m_transfer_addr = addr & kRamMask;
}

void SPU::InvalidateReverbZero(u32 offset, u32 size) noexcept {
    if (size == 0U || m_reverb_zero_base >= kSPURamSize) {
        return;
    }
    const u32 pos = offset & kRamMask;
    if (size > kSPURamSize - pos || pos + size > m_reverb_zero_base) {
        m_reverb_zero_base = static_cast<u32>(kSPURamSize);
        m_reverb_ram_scanned = false;
    }
}

void SPU::FifoWrite(u16 word) {
    constexpr u16 kSpuByteMask = 0xFFU;
    constexpr unsigned kSpuByteShift = 8U;
    InvalidateReverbZero(m_transfer_addr, 2U);
    m_block_cache->InvalidateRange(m_transfer_addr, 2U);
    m_ram[m_transfer_addr] = static_cast<u8>(word & kSpuByteMask);
    m_ram[(m_transfer_addr + 1U) & kRamMask] = static_cast<u8>((word >> kSpuByteShift) & kSpuByteMask);
    m_transfer_addr = (m_transfer_addr + 2U) & kRamMask;
}

void SPU::MemRead(u32 offset, void* dst, u32 size) const {
    auto* out = static_cast<u8*>(dst);
    u32 pos = offset & kRamMask;
    u32 remaining = size;
    while (remaining > 0U) {
        const u32 chunk = std::min<u32>(remaining, static_cast<u32>(kSPURamSize) - pos);
        psx::compat::MemoryCopy(out, &m_ram[pos], chunk);
        out += chunk;
        pos = (pos + chunk) & kRamMask;
        remaining -= chunk;
    }
}

void SPU::MemWrite(u32 offset, const void* src, u32 size) {
    InvalidateReverbZero(offset, size);
    m_block_cache->InvalidateRange(offset, size);
    const auto* in = static_cast<const u8*>(src);
    u32 pos = offset & kRamMask;
    u32 remaining = size;
    while (remaining > 0U) {
        const u32 chunk = std::min<u32>(remaining, static_cast<u32>(kSPURamSize) - pos);
        psx::compat::MemoryCopy(&m_ram[pos], in, chunk);
        in += chunk;
        pos = (pos + chunk) & kRamMask;
        remaining -= chunk;
    }
}

void SPU::WriteControlReg(usize idx, u16 value) {
    switch (idx) {
    case kRegMainVolL:
        if ((value & kVolSweepBit) == 0U) {
            m_main_vol_l.current = FixedVolume(value);
            SetRegRaw(kRegMainVolCurL, static_cast<u16>(m_main_vol_l.current));
        }
        break;
    case kRegMainVolR:
        if ((value & kVolSweepBit) == 0U) {
            m_main_vol_r.current = FixedVolume(value);
            SetRegRaw(kRegMainVolCurR, static_cast<u16>(m_main_vol_r.current));
        }
        break;
    case kRegKeyOnLo:
        ApplyVoiceMask(0U, kLoVoiceCount, value, true);
        break;
    case kRegKeyOnHi:
        ApplyVoiceMask(kLoVoiceCount, kHiVoiceCount, value, true);
        break;
    case kRegKeyOffLo:
        ApplyVoiceMask(0U, kLoVoiceCount, value, false);
        break;
    case kRegKeyOffHi:
        ApplyVoiceMask(kLoVoiceCount, kHiVoiceCount, value, false);
        break;
    case kRegTransAddr:
        SetTransferAddr(static_cast<u32>(value) << kAddrShift);
        break;
    case kRegRevBase:
        m_reverb.cursor = ReverbBase();
        if (m_reverb.cursor < m_reverb_zero_base) {
            m_reverb_ram_scanned = false;
        }
        break;
    case kRegTransFifo:
        FifoWrite(value);
        break;
    default:
        break;
    }
}

void SPU::WriteReg(u32 reg_offset, u16 value) {
    if (reg_offset >= kSPURegBytes || (reg_offset & 1U) != 0U) {
        return;
    }
    const usize idx = reg_offset >> 1U;
    if (idx == kRegSPUStat || idx == kRegEndxLo || idx == kRegEndxHi) {
        return;
    }
    SetRegRaw(idx, value);
    if (reg_offset < kVoiceTableEnd) {
        WriteVoiceReg(reg_offset / kVoiceRegBytes, idx % kVoiceRegStride, idx, value);
        return;
    }
    WriteControlReg(idx, value);
}

u16 SPU::ReadReg(u32 reg_offset) const {
    if ((reg_offset & 1U) != 0U) {
        return 0U;
    }
    constexpr u32 kVoiceCurVolBase = 0x200U;
    constexpr u32 kVoiceCurVolEnd = kVoiceCurVolBase + (kSPUNumVoices * 4U);
    if (reg_offset >= kVoiceCurVolBase && reg_offset < kVoiceCurVolEnd) {
        const usize voice = (reg_offset - kVoiceCurVolBase) >> 2U;
        const i16 cur = (reg_offset & 2U) == 0U ? m_voices[voice].vol_l.current : m_voices[voice].vol_r.current;
        return static_cast<u16>(cur);
    }
    if (reg_offset >= kSPURegBytes) {
        return 0U;
    }
    const usize idx = reg_offset >> 1U;
    if (idx == kRegTransAddr) {
        return static_cast<u16>((m_transfer_addr >> kAddrShift) & kU16Mask);
    }
    if (idx == kRegSPUStat) {
        return static_cast<u16>((m_regs[kRegSPUCnt] & kStatModeMask) | (m_regs[kRegSPUStat] & kStatCaptureHalf));
    }
    return m_regs[idx];
}

namespace {
i32 VolumeToQ8(float volume) noexcept {
    const float clamped = psx::compat::Clamp(volume, 0.0F, 1.0F);
    return psx::compat::RoundAwayFromZero(clamped * static_cast<float>(kMixGainUnityQ8));
}
} // namespace

void SPU::SetMusicVolume(float volume) noexcept {
    m_music_gain_q8 = VolumeToQ8(volume);
}

void SPU::SetSfxVolume(float volume) noexcept {
    m_sfx_gain_q8 = VolumeToQ8(volume);
}

void SPU::SetMusicVoiceMask(u32 mask) noexcept {
    m_music_voice_mask = mask;
}

void SPU::MarkNextKeyOnMusic(usize voice) noexcept {
    if (voice < kSPUNumVoices) {
        m_next_keyon_music_mask |= (1U << voice);
    }
}

void SPU::SetReverbQuality(ReverbQuality quality) noexcept {
    if (m_reverb_quality == quality) {
        return;
    }
    m_reverb_quality = quality;
    if (quality == ReverbQuality::StudioHd) {
        if (m_studio_hd == nullptr) {
            m_studio_hd.reset(new (std::nothrow) StudioHdReverbState());
        }
        if (m_studio_hd != nullptr) {
            m_studio_hd->Reset();
        }
    }
}

void SPU::SetVoiceInterpolation(VoiceInterpolation mode) noexcept {
    m_voice_interpolation = mode;
}

void SPU::SetMixQuality(MixQuality quality) noexcept {
    if (m_mix_quality == quality) {
        return;
    }
    m_mix_quality = quality;
    m_dc_x_prev = {};
    m_dc_y_prev = {};
}

void SPU::SetStereoWidth(float width) noexcept {
    m_stereo_width = psx::compat::Clamp(width, kStereoWidthMin, kStereoWidthMax);
}

struct SPU::MixBlockParams {
    bool unmuted = false;
    bool cd_enable = false;
    bool cd_reverb = false;
    bool fixed_ml = false;
    bool fixed_mr = false;
    bool reverb_active = false;
    u16 reg_cd_l = 0U;
    u16 reg_cd_r = 0U;
    u16 reg_rev_l = 0U;
    u16 reg_rev_r = 0U;
    u16 reg_main_l = 0U;
    u16 reg_main_r = 0U;
    i16 fixed_ml_val = 0;
    i16 fixed_mr_val = 0;
    i32 music_gain_q8 = kMixGainUnityQ8;
};

void SPU::MixOneFrame(i16* out, usize idx, const MixBlockParams& p, const ReverbBlockParams& rp, i32 dl, i32 dr, i32 rl,
                      i32 rr, i16 cd_l, i16 cd_r, i16 cap_v1, i16 cap_v3) {
    if (p.cd_enable) {
        i32 cm_l = Mul15(cd_l, p.reg_cd_l);
        i32 cm_r = Mul15(cd_r, p.reg_cd_r);
        if (p.music_gain_q8 != kMixGainUnityQ8) {
            cm_l = (cm_l * p.music_gain_q8) >> kMixGainShiftQ8;
            cm_r = (cm_r * p.music_gain_q8) >> kMixGainShiftQ8;
        }
        dl += cm_l;
        dr += cm_r;
        if (p.cd_reverb) {
            rl += cm_l;
            rr += cm_r;
        }
    }
    const auto [ro_l, ro_r] =
        p.reverb_active ? ReverbTick(psx::compat::Clamp16(rl), psx::compat::Clamp16(rr), rp) : std::pair{0, 0};
    const i32 ml_cur = StepSweepAndCurrent(m_main_vol_l, p.reg_main_l, p.fixed_ml, p.fixed_ml_val);
    const i32 mr_cur = StepSweepAndCurrent(m_main_vol_r, p.reg_main_r, p.fixed_mr, p.fixed_mr_val);
    out[idx * 2U] =
        psx::compat::Clamp16(((psx::compat::Clamp16(dl) * ml_cur) >> kFractionBits) + Mul15(ro_l, p.reg_rev_l));
    out[(idx * 2U) + 1U] =
        psx::compat::Clamp16(((psx::compat::Clamp16(dr) * mr_cur) >> kFractionBits) + Mul15(ro_r, p.reg_rev_r));
    WriteCapture(0U, cd_l);
    WriteCapture(1U, cd_r);
    WriteCapture(2U, cap_v1);
    WriteCapture(kCaptureSlotV3, cap_v3);
    m_capture_pos = static_cast<u16>((m_capture_pos + 2U) & kCaptureMask);
    ++m_ticks;
}

SPU::MixBlockParams SPU::BuildMixBlockParams() const noexcept {
    const u16 spucnt = m_regs[kRegSPUCnt];
    const u16 reg_rev_l = m_regs[kRegRevVolL];
    const u16 reg_rev_r = m_regs[kRegRevVolR];
    const u16 reg_main_l = m_regs[kRegMainVolL];
    const u16 reg_main_r = m_regs[kRegMainVolR];
    const bool fixed_ml = (reg_main_l & kVolSweepBit) == 0U;
    const bool fixed_mr = (reg_main_r & kVolSweepBit) == 0U;
    return MixBlockParams{
        .unmuted = (spucnt & kCntMuteSPU) != 0U,
        .cd_enable = (spucnt & kCntCdEnable) != 0U,
        .cd_reverb = (spucnt & kCntCdReverb) != 0U,
        .fixed_ml = fixed_ml,
        .fixed_mr = fixed_mr,
        .reverb_active = (spucnt & kCntRevMasterEnable) != 0U || reg_rev_l != 0U || reg_rev_r != 0U,
        .reg_cd_l = m_regs[kRegCdVolL],
        .reg_cd_r = m_regs[kRegCdVolR],
        .reg_rev_l = reg_rev_l,
        .reg_rev_r = reg_rev_r,
        .reg_main_l = reg_main_l,
        .reg_main_r = reg_main_r,
        .fixed_ml_val = fixed_ml ? FixedVolume(reg_main_l) : i16{0},
        .fixed_mr_val = fixed_mr ? FixedVolume(reg_main_r) : i16{0},
        .music_gain_q8 = m_music_gain_q8,
    };
}

void SPU::MixBlockPrepareReverbInputs(int block, const MixBlockParams& params, const i32* dry_l, const i32* dry_r,
                                      const i32* rev_l, const i32* rev_r, const i16* cd_pcm, i32* mix_dl, i32* mix_dr,
                                      i16* rev_in_l, i16* rev_in_r) noexcept {
    const i32 mute_mask = params.unmuted ? -1 : 0;
    for (int i = 0; i < block; ++i) {
        const auto idx = static_cast<usize>(i);
        i32 dl = dry_l[idx] & mute_mask;
        i32 dr = dry_r[idx] & mute_mask;
        i32 rl = rev_l[idx] & mute_mask;
        i32 rr = rev_r[idx] & mute_mask;
        if (params.cd_enable) {
            i32 cm_l = Mul15(cd_pcm[idx * 2U], params.reg_cd_l);
            i32 cm_r = Mul15(cd_pcm[(idx * 2U) + 1U], params.reg_cd_r);
            if (params.music_gain_q8 != kMixGainUnityQ8) {
                cm_l = (cm_l * params.music_gain_q8) >> kMixGainShiftQ8;
                cm_r = (cm_r * params.music_gain_q8) >> kMixGainShiftQ8;
            }
            dl += cm_l;
            dr += cm_r;
            if (params.cd_reverb) {
                rl += cm_l;
                rr += cm_r;
            }
        }
        mix_dl[idx] = dl;
        mix_dr[idx] = dr;
        rev_in_l[idx] = psx::compat::Clamp16(rl);
        rev_in_r[idx] = psx::compat::Clamp16(rr);
    }
}

void SPU::MixBlockWithReverb(i16* out, int block, const MixBlockParams& params, const ReverbBlockParams& rp,
                             const i32* dry_l, const i32* dry_r, const i32* rev_l, const i32* rev_r, const i16* cd_pcm,
                             const i16* cap_v1, const i16* cap_v3) {
    std::array<i32, kBlockMaxFrames> mix_dl;
    std::array<i32, kBlockMaxFrames> mix_dr;
    std::array<i16, kBlockMaxFrames> rev_in_l;
    std::array<i16, kBlockMaxFrames> rev_in_r;
    std::array<i32, kBlockMaxFrames> rev_out_l;
    std::array<i32, kBlockMaxFrames> rev_out_r;
    MixBlockPrepareReverbInputs(block, params, dry_l, dry_r, rev_l, rev_r, cd_pcm, mix_dl.data(), mix_dr.data(),
                                rev_in_l.data(), rev_in_r.data());
    ReverbProcessBlock(rev_in_l.data(), rev_in_r.data(), rev_out_l.data(), rev_out_r.data(), block, rp);
    for (int i = 0; i < block; ++i) {
        const auto idx = static_cast<usize>(i);
        const i32 ml_cur = StepSweepAndCurrent(m_main_vol_l, params.reg_main_l, params.fixed_ml, params.fixed_ml_val);
        const i32 mr_cur = StepSweepAndCurrent(m_main_vol_r, params.reg_main_r, params.fixed_mr, params.fixed_mr_val);
        out[idx * 2U] = psx::compat::Clamp16(((psx::compat::Clamp16(mix_dl[idx]) * ml_cur) >> kFractionBits) +
                                             Mul15(rev_out_l[idx], params.reg_rev_l));
        out[(idx * 2U) + 1U] = psx::compat::Clamp16(((psx::compat::Clamp16(mix_dr[idx]) * mr_cur) >> kFractionBits) +
                                                    Mul15(rev_out_r[idx], params.reg_rev_r));
        WriteCapture(0U, cd_pcm[idx * 2U]);
        WriteCapture(1U, cd_pcm[(idx * 2U) + 1U]);
        WriteCapture(2U, cap_v1[idx]);
        WriteCapture(kCaptureSlotV3, cap_v3[idx]);
        m_capture_pos = static_cast<u16>((m_capture_pos + 2U) & kCaptureMask);
    }
}

void SPU::MixBlockOutput(i16* out, int block, const i32* dry_l, const i32* dry_r, const i32* rev_l, const i32* rev_r,
                         const i16* cd_pcm, const i16* cap_v1, const i16* cap_v3) {
    const MixBlockParams params = BuildMixBlockParams();
    const ReverbBlockParams rp = params.reverb_active ? BuildReverbBlockParams() : ReverbBlockParams{};
    if (params.reverb_active && rp.base >= kCaptureAreaEnd) {
        MixBlockWithReverb(out, block, params, rp, dry_l, dry_r, rev_l, rev_r, cd_pcm, cap_v1, cap_v3);
    } else {
        const i32 mute_mask = params.unmuted ? -1 : 0;
        for (int i = 0; i < block; ++i) {
            const auto idx = static_cast<usize>(i);
            MixOneFrame(out, idx, params, rp, dry_l[idx] & mute_mask, dry_r[idx] & mute_mask, rev_l[idx] & mute_mask,
                        rev_r[idx] & mute_mask, cd_pcm[idx * 2U], cd_pcm[(idx * 2U) + 1U], cap_v1[idx], cap_v3[idx]);
        }
    }
    const u16 half = (m_capture_pos & kCaptureHalfBit) != 0U ? kStatCaptureHalf : 0U;
    SetRegRaw(kRegSPUStat, static_cast<u16>((m_regs[kRegSPUStat] & ~kStatCaptureHalf) | half));
    SetRegRaw(kRegMainVolCurL, static_cast<u16>(m_main_vol_l.current));
    SetRegRaw(kRegMainVolCurR, static_cast<u16>(m_main_vol_r.current));
}

void SPU::FillNoiseBuffer(int block, u32 noise_mask, i16* noise_buf) {
    if ((noise_mask & m_active_mask) == 0U) {
        AdvanceNoiseSilent(block);
        return;
    }
    for (int i = 0; i < block; ++i) {
        noise_buf[i] = StepNoise();
    }
}

template <typename SampleT, typename Ctx>
void SPU::RenderActiveVoicesImpl(int block, SampleT* dry_l, SampleT* dry_r, SampleT* rev_l, SampleT* rev_r,
                                 VoiceCaptureBufs cap) {
    std::array<i16, kBlockMaxFrames> prev_voice{};
    std::array<i16, kBlockMaxFrames> noise_buf{};
    const auto mask32 = [&](usize lo, usize hi) {
        return static_cast<u32>(m_regs[lo]) | (static_cast<u32>(m_regs[hi]) << kHalfwordBits);
    };
    const u32 pmon_mask = mask32(kRegPmonLo, kRegPmonHi);
    const u32 noise_mask = mask32(kRegNonLo, kRegNonHi);
    const u32 rev_mask = mask32(kRegEonLo, kRegEonHi);
    FillNoiseBuffer(block, noise_mask, noise_buf.data());
    u32 active = m_active_mask;
    usize last_recorded = kSPUNumVoices;
    while (active != 0U) {
        const auto voice = static_cast<usize>(std::countr_zero(active));
        active &= (active - 1U);
        const bool use_pmon = (voice > 0U) && ((pmon_mask & (1U << voice)) != 0U);
        if (use_pmon && last_recorded != voice - 1U) {
            prev_voice.fill(0);
        }
        const bool record_prev = (voice + 1U < kSPUNumVoices) && ((pmon_mask & (1U << (voice + 1U))) != 0U);
        const Ctx ctx{
            .use_noise = (noise_mask & (1U << voice)) != 0U,
            .use_pmon = use_pmon,
            .record_prev = record_prev,
            .reverb_send = (rev_mask & (1U << voice)) != 0U,
            .noise_buf = noise_buf.data(),
            .prev_voice_buf = prev_voice.data(),
            .dry_l = dry_l,
            .dry_r = dry_r,
            .rev_l = rev_l,
            .rev_r = rev_r,
            .cap_v1 = cap.v1,
            .cap_v3 = cap.v3,
        };
        if constexpr (std::is_same_v<Ctx, VoiceBlockCtx>) {
            RenderVoiceBlock(voice, block, ctx);
        } else {
            RenderVoiceBlockFloat(voice, block, ctx);
        }
        last_recorded = record_prev ? voice : last_recorded;
    }
}

void SPU::RenderActiveVoices(int block, i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r, i16* cap_v1, i16* cap_v3) {
    RenderActiveVoicesImpl<i32, VoiceBlockCtx>(block, dry_l, dry_r, rev_l, rev_r, {.v1 = cap_v1, .v3 = cap_v3});
}

template <typename OutSample> void SPU::RenderBlockImpl(OutSample* out, int block, SPUCdPullFn cd_pull) {
    constexpr bool kIsFloat = std::same_as<OutSample, float>;
    using WorkSample = std::conditional_t<kIsFloat, float, i32>;
    const auto block_u = static_cast<usize>(block);
    std::array<WorkSample, kBlockMaxFrames> dry_l{};
    std::array<WorkSample, kBlockMaxFrames> dry_r{};
    std::array<WorkSample, kBlockMaxFrames> rev_l{};
    std::array<WorkSample, kBlockMaxFrames> rev_r{};
    std::array<i16, kBlockMaxFrames> cap_v1{};
    std::array<i16, kBlockMaxFrames> cap_v3{};
    std::array<i16, kBlockMaxFrames * 2U> cd_pcm{};

    const usize cd_got = (cd_pull != nullptr) ? cd_pull(cd_pcm.data(), block_u) : 0U;
    if (cd_got < block_u) {
        psx::compat::MemorySet(&cd_pcm[cd_got * 2U], 0, (block_u - cd_got) * 2U * sizeof(i16));
    }
    if constexpr (kIsFloat) {
        RenderActiveVoicesFloat(block, dry_l.data(), dry_r.data(), rev_l.data(), rev_r.data(), cap_v1.data(),
                                cap_v3.data());
        MixBlockOutputFloat(out, block, dry_l.data(), dry_r.data(), rev_l.data(), rev_r.data(), cd_pcm.data(),
                            cap_v1.data(), cap_v3.data());
    } else {
        RenderActiveVoices(block, dry_l.data(), dry_r.data(), rev_l.data(), rev_r.data(), cap_v1.data(), cap_v3.data());
        MixBlockOutput(out, block, dry_l.data(), dry_r.data(), rev_l.data(), rev_r.data(), cd_pcm.data(), cap_v1.data(),
                       cap_v3.data());
    }
}

void SPU::RenderBlock(i16* out, int block, SPUCdPullFn cd_pull) {
    RenderBlockImpl(out, block, cd_pull);
}

void SPU::RenderActiveVoicesFloat(int block, float* dry_l, float* dry_r, float* rev_l, float* rev_r, i16* cap_v1,
                                  i16* cap_v3) {
    RenderActiveVoicesImpl<float, VoiceBlockCtxFloat>(block, dry_l, dry_r, rev_l, rev_r, {.v1 = cap_v1, .v3 = cap_v3});
}

namespace {
[[nodiscard]] inline float CdGainFloat(bool enable, u16 reg, i32 music_gain_q8) noexcept {
    if (!enable) {
        return 0.0F;
    }
    const float bus = (music_gain_q8 == kMixGainUnityQ8) ? 1.0F : (static_cast<float>(music_gain_q8) * kInvQ8F);
    return static_cast<float>(static_cast<i16>(reg)) * kInvInt16F * kInvInt16F * bus;
}

inline void PrepareMixFloatInputs(int block, float mute_scale, bool cd_enable, bool cd_reverb, float cd_gain_l,
                                  float cd_gain_r, const float* dry_l, const float* dry_r, const float* rev_l,
                                  const float* rev_r, const i16* cd_pcm, float* mix_dl, float* mix_dr, float* rev_in_fl,
                                  float* rev_in_fr) noexcept {
    for (int i = 0; i < block; ++i) {
        const auto idx = static_cast<usize>(i);
        float dl = dry_l[idx] * mute_scale;
        float dr = dry_r[idx] * mute_scale;
        float rl = rev_l[idx] * mute_scale;
        float rr = rev_r[idx] * mute_scale;
        if (cd_enable) {
            const float cm_l = static_cast<float>(cd_pcm[idx * 2U]) * cd_gain_l;
            const float cm_r = static_cast<float>(cd_pcm[(idx * 2U) + 1U]) * cd_gain_r;
            dl += cm_l;
            dr += cm_r;
            rl += cd_reverb ? cm_l : 0.0F;
            rr += cd_reverb ? cm_r : 0.0F;
        }
        mix_dl[idx] = dl;
        mix_dr[idx] = dr;
        rev_in_fl[idx] = rl;
        rev_in_fr[idx] = rr;
    }
}
} // namespace

void SPU::MixBlockRunReverbFloat(int block, bool reverb_active, const ReverbBlockParams& rp, const float* rev_in_fl,
                                 const float* rev_in_fr, float* rev_out_fl, float* rev_out_fr) {
    if (!reverb_active) {
        m_ticks += static_cast<u32>(block);
        return;
    }
    if (m_reverb_quality == ReverbQuality::StudioHd) {
        ReverbProcessStudioHdFloat(rev_in_fl, rev_in_fr, rev_out_fl, rev_out_fr, block, rp);
        return;
    }
    std::array<i16, kBlockMaxFrames> rev_in_l{};
    std::array<i16, kBlockMaxFrames> rev_in_r{};
    std::array<i32, kBlockMaxFrames> rev_out_l{};
    std::array<i32, kBlockMaxFrames> rev_out_r{};
    for (int i = 0; i < block; ++i) {
        const auto idx = static_cast<usize>(i);
        rev_in_l[idx] = FloatToS16(rev_in_fl[idx] * kInt16ScaleF);
        rev_in_r[idx] = FloatToS16(rev_in_fr[idx] * kInt16ScaleF);
    }
    ReverbProcessHardware(rev_in_l.data(), rev_in_r.data(), rev_out_l.data(), rev_out_r.data(), block, rp);
    for (int i = 0; i < block; ++i) {
        const auto idx = static_cast<usize>(i);
        rev_out_fl[idx] = static_cast<float>(rev_out_l[idx]) * kInvInt16F;
        rev_out_fr[idx] = static_cast<float>(rev_out_r[idx]) * kInvInt16F;
    }
}

void SPU::MixBlockOutputFloat(float* out, int block, const float* dry_l, const float* dry_r, const float* rev_l,
                              const float* rev_r, const i16* cd_pcm, const i16* cap_v1, const i16* cap_v3) {
    const MixBlockParams params = BuildMixBlockParams();
    const ReverbBlockParams rp = params.reverb_active ? BuildReverbBlockParams() : ReverbBlockParams{};
    const float rev_vol_l = static_cast<float>(static_cast<i16>(params.reg_rev_l)) * kInvInt16F;
    const float rev_vol_r = static_cast<float>(static_cast<i16>(params.reg_rev_r)) * kInvInt16F;

    std::array<float, kBlockMaxFrames> mix_dl{};
    std::array<float, kBlockMaxFrames> mix_dr{};
    std::array<float, kBlockMaxFrames> rev_in_fl{};
    std::array<float, kBlockMaxFrames> rev_in_fr{};
    std::array<float, kBlockMaxFrames> rev_out_fl{};
    std::array<float, kBlockMaxFrames> rev_out_fr{};

    PrepareMixFloatInputs(block, params.unmuted ? 1.0F : 0.0F, params.cd_enable, params.cd_reverb,
                          CdGainFloat(params.cd_enable, params.reg_cd_l, params.music_gain_q8),
                          CdGainFloat(params.cd_enable, params.reg_cd_r, params.music_gain_q8), dry_l, dry_r, rev_l,
                          rev_r, cd_pcm, mix_dl.data(), mix_dr.data(), rev_in_fl.data(), rev_in_fr.data());
    MixBlockRunReverbFloat(block, params.reverb_active, rp, rev_in_fl.data(), rev_in_fr.data(), rev_out_fl.data(),
                           rev_out_fr.data());

    for (int i = 0; i < block; ++i) {
        const auto idx = static_cast<usize>(i);
        const float ml_f = static_cast<float>(StepSweepAndCurrent(m_main_vol_l, params.reg_main_l, params.fixed_ml,
                                                                  params.fixed_ml_val)) *
                           kInvInt16F;
        const float mr_f = static_cast<float>(StepSweepAndCurrent(m_main_vol_r, params.reg_main_r, params.fixed_mr,
                                                                  params.fixed_mr_val)) *
                           kInvInt16F;
        out[idx * 2U] = (mix_dl[idx] * ml_f) + (rev_out_fl[idx] * rev_vol_l);
        out[(idx * 2U) + 1U] = (mix_dr[idx] * mr_f) + (rev_out_fr[idx] * rev_vol_r);
        WriteCapture(0U, cd_pcm[idx * 2U]);
        WriteCapture(1U, cd_pcm[(idx * 2U) + 1U]);
        WriteCapture(2U, cap_v1[idx]);
        WriteCapture(kCaptureSlotV3, cap_v3[idx]);
        m_capture_pos = static_cast<u16>((m_capture_pos + 2U) & kCaptureMask);
    }

    ApplyMasteringFloat(out, block);
    const u16 half = (m_capture_pos & kCaptureHalfBit) != 0U ? kStatCaptureHalf : 0U;
    SetRegRaw(kRegSPUStat, static_cast<u16>((m_regs[kRegSPUStat] & ~kStatCaptureHalf) | half));
    SetRegRaw(kRegMainVolCurL, static_cast<u16>(m_main_vol_l.current));
    SetRegRaw(kRegMainVolCurR, static_cast<u16>(m_main_vol_r.current));
}

void SPU::RenderBlockFloat(float* out, int block, SPUCdPullFn cd_pull) {
    RenderBlockImpl(out, block, cd_pull);
}

template <typename OutSample> void SPU::PullSamplesImpl(OutSample* out, int frames, SPUCdPullFn cd_pull) {
    if (frames <= 0) {
        return;
    }
    if (!m_initialized) {
        std::fill_n(out, static_cast<usize>(frames) * 2U, OutSample{0});
        return;
    }
    constexpr bool kIsFloatOut = std::same_as<OutSample, float>;
    const bool want_float_path = (m_mix_quality == MixQuality::StudioFloat32);
    if (want_float_path == kIsFloatOut) {
        int done = 0;
        while (done < frames) {
            const int block = std::min(frames - done, static_cast<int>(kBlockMaxFrames));
            RenderBlockImpl(out + (static_cast<usize>(done) * 2U), block, cd_pull);
            done += block;
        }
        return;
    }
    using ScratchSample = std::conditional_t<kIsFloatOut, i16, float>;
    std::array<ScratchSample, kBlockMaxFrames * 2U> scratch{};
    int done = 0;
    while (done < frames) {
        const int block = std::min(frames - done, static_cast<int>(kBlockMaxFrames));
        RenderBlockImpl(scratch.data(), block, cd_pull);
        const auto base = static_cast<usize>(done) * 2U;
        const auto count = static_cast<usize>(block) * 2U;
        for (usize i = 0U; i < count; ++i) {
            if constexpr (kIsFloatOut) {
                out[base + i] = static_cast<float>(scratch[i]) * kInvInt16F;
            } else {
                out[base + i] = FloatToS16(scratch[i] * kInt16ScaleF);
            }
        }
        done += block;
    }
}

void SPU::PullSamples(i16* out, int frames, SPUCdPullFn cd_pull) {
    PullSamplesImpl(out, frames, cd_pull);
}

void SPU::PullSamplesFloat(float* out, int frames, SPUCdPullFn cd_pull) {
    PullSamplesImpl(out, frames, cd_pull);
}

u32 SPU::ActiveVoiceCount() const {
    return m_initialized ? static_cast<u32>(std::popcount(m_active_mask)) : 0U;
}

usize SPU::SnapshotSize() {
    return sizeof(SPUSnapshotPod);
}

namespace {
void CaptureReverbSnapshot(const SPUReverbState& src, SPUReverbSnapshot& dst) noexcept {
    dst.cursor = src.cursor;
    dst.output_ticks = src.output_ticks;
    for (usize idx = 0U; idx < kReverbInSize; ++idx) {
        dst.input_ring[idx][0] = src.input_half[0][idx & 1U][idx >> 1U];
        dst.input_ring[idx][1] = src.input_half[1][idx & 1U][idx >> 1U];
    }
    for (usize c = 0U; c < 2U; ++c) {
        for (usize idx = 0U; idx < kReverbOutSize; ++idx) {
            dst.output_ring[c][idx] = src.output_ring[c][idx];
        }
    }
}

void RestoreReverbSnapshot(const SPUReverbSnapshot& src, SPUReverbState& dst, u32 base) noexcept {
    dst.cursor = src.cursor;
    dst.output_ticks = src.output_ticks;
    for (usize idx = 0U; idx < kReverbInSize; ++idx) {
        const auto s0 = static_cast<i16>(src.input_ring[idx][0]);
        const auto s1 = static_cast<i16>(src.input_ring[idx][1]);
        const usize p = idx & 1U;
        const usize h = idx >> 1U;
        dst.input_half[0][p][h] = s0;
        dst.input_half[0][p][h + kReverbHalfSize] = s0;
        dst.input_half[1][p][h] = s1;
        dst.input_half[1][p][h + kReverbHalfSize] = s1;
    }
    for (usize c = 0U; c < 2U; ++c) {
        for (usize idx = 0U; idx < kReverbOutSize; ++idx) {
            const i16 val = src.output_ring[c][idx];
            dst.output_ring[c][idx] = val;
            dst.output_ring[c][idx + kReverbOutSize] = val;
        }
    }
    if (dst.cursor < base || dst.cursor >= kSPURamSize) {
        dst.cursor = base;
    }
    dst.cursor &= ~1U;
}
} // namespace

bool SPU::CaptureSnapshot(void* dst, usize size) const {
    if (!m_initialized || dst == nullptr || size != sizeof(SPUSnapshotPod)) {
        return false;
    }
    static_assert(std::is_standard_layout_v<SPUSnapshotPod>);
    auto* const out = static_cast<u8*>(dst);
    psx::compat::MemorySet(out, 0, offsetof(SPUSnapshotPod, ram));
    std::array<SPUVoice, kSPUNumVoices> voices = m_voices;
    for (usize v = 0U; v < kSPUNumVoices; ++v) {
        const auto& w = m_voice_window[v];
        psx::compat::MemoryCopy(voices[v].samples.data(), w.data() + kVoiceWindowPrefix,
                                kAdpcmBlockSamples * sizeof(i16));
        if (voices[v].pushed > 0U && voices[v].pushed <= kAdpcmBlockSamples) {
            const usize idx = kVoiceWindowGaussOffset + static_cast<usize>(voices[v].pushed) - 1U;
            voices[v].history[0] = w[idx];
            voices[v].history[1] = w[idx + 1U];
            voices[v].history[2] = w[idx + 2U];
            voices[v].history[kGaussLastTap] = w[idx + kGaussLastTap];
        }
    }
    SPUReverbSnapshot reverb{};
    CaptureReverbSnapshot(m_reverb, reverb);
    const auto put = [out](usize off, const auto& val) noexcept {
        psx::compat::MemoryCopy(out + off, &val, sizeof(val));
    };
    put(offsetof(SPUSnapshotPod, voices), voices);
    put(offsetof(SPUSnapshotPod, main_vol_l), m_main_vol_l);
    put(offsetof(SPUSnapshotPod, main_vol_r), m_main_vol_r);
    put(offsetof(SPUSnapshotPod, active_mask), m_active_mask);
    put(offsetof(SPUSnapshotPod, music_voice_mask), m_music_voice_mask);
    put(offsetof(SPUSnapshotPod, next_keyon_music_mask), m_next_keyon_music_mask);
    put(offsetof(SPUSnapshotPod, transfer_addr), m_transfer_addr);
    put(offsetof(SPUSnapshotPod, ticks), m_ticks);
    put(offsetof(SPUSnapshotPod, noise_timer), m_noise_timer);
    put(offsetof(SPUSnapshotPod, reverb), reverb);
    put(offsetof(SPUSnapshotPod, capture_pos), m_capture_pos);
    put(offsetof(SPUSnapshotPod, noise_level), m_noise_level);
    put(offsetof(SPUSnapshotPod, regs), m_regs);
    put(offsetof(SPUSnapshotPod, ram), m_ram);
    return true;
}

bool SPU::RestoreSnapshot(const void* src, usize size) {
    if (src == nullptr || size != sizeof(SPUSnapshotPod)) {
        return false;
    }
    static_assert(std::is_standard_layout_v<SPUSnapshotPod>);
    const auto* const in = static_cast<const u8*>(src);
    if (!m_initialized) {
        Init();
    }
    const auto get = [in](usize off, auto& val) noexcept { psx::compat::MemoryCopy(&val, in + off, sizeof(val)); };
    SPUReverbSnapshot reverb{};
    std::array<u32, kSnapshotVoiceMaskCount> voice_masks{};
    u32 transfer_addr = 0U;
    u16 capture_pos = 0U;
    get(offsetof(SPUSnapshotPod, voices), m_voices);
    get(offsetof(SPUSnapshotPod, main_vol_l), m_main_vol_l);
    get(offsetof(SPUSnapshotPod, main_vol_r), m_main_vol_r);
    get(offsetof(SPUSnapshotPod, active_mask), voice_masks[0]);
    get(offsetof(SPUSnapshotPod, music_voice_mask), voice_masks[1]);
    get(offsetof(SPUSnapshotPod, next_keyon_music_mask), voice_masks[2]);
    get(offsetof(SPUSnapshotPod, transfer_addr), transfer_addr);
    get(offsetof(SPUSnapshotPod, ticks), m_ticks);
    get(offsetof(SPUSnapshotPod, noise_timer), m_noise_timer);
    get(offsetof(SPUSnapshotPod, reverb), reverb);
    get(offsetof(SPUSnapshotPod, capture_pos), capture_pos);
    get(offsetof(SPUSnapshotPod, noise_level), m_noise_level);
    get(offsetof(SPUSnapshotPod, regs), m_regs);
    get(offsetof(SPUSnapshotPod, ram), m_ram);
    const u32 voice_mask = (1U << kSPUNumVoices) - 1U;
    m_active_mask = voice_masks[0] & voice_mask;
    m_music_voice_mask = voice_masks[1] & voice_mask;
    m_next_keyon_music_mask = voice_masks[2] & voice_mask;
    m_transfer_addr = transfer_addr & kRamMask;
    m_capture_pos = static_cast<u16>(capture_pos & kCaptureMask);
    for (usize v = 0U; v < kSPUNumVoices; ++v) {
        RebuildVoiceWindow(v);
    }
    m_block_cache->Clear();
    RestoreReverbSnapshot(reverb, m_reverb, ReverbBase());
    ResetReverbCaches(static_cast<u32>(kSPURamSize), 0U, false, false);
    SyncExternalRegs();
    return true;
}

SPU& GlobalSPU() {
    return ActiveConsole()->spu;
}

void SetGlobalSPUWriteObserver(SPUWriteObserver observer, void* user) {
    s_write_observer = observer;
    s_write_observer_user = user;
}

void SetSPUWorkerDrainFn(SPUDrainFn fn) noexcept {
    s_spu_drain_fn.store(fn, std::memory_order_release);
}

void DrainSPUWorker() noexcept {
    if (const SPUDrainFn fn = s_spu_drain_fn.load(std::memory_order_acquire); fn != nullptr) {
        fn();
    }
}
} // namespace psx

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
void PsxBackend_SpuBindExternalRegs(unsigned short* regs) {
    psx::DrainSPUWorker();
    psx::GlobalSPU().BindExternalRegs(regs);
}

void PsxBackend_SpuWrite(unsigned int reg_offset, unsigned short value) {
    psx::DrainSPUWorker();
    if (psx::s_write_observer != nullptr) {
        psx::s_write_observer(reg_offset, value, psx::s_write_observer_user);
    }
    psx::GlobalSPU().WriteReg(reg_offset, value);
}

unsigned short PsxBackend_SpuRead(unsigned int reg_offset) {
    psx::DrainSPUWorker();
    return psx::GlobalSPU().ReadReg(reg_offset);
}

void PsxBackend_SpuMemRead(unsigned int offset, void* dst, unsigned int size) {
    psx::DrainSPUWorker();
    psx::GlobalSPU().MemRead(offset, dst, size);
}

void PsxBackend_SpuMemWrite(unsigned int offset, const void* src, unsigned int size) {
    psx::DrainSPUWorker();
    psx::GlobalSPU().MemWrite(offset, src, size);
}

void PsxBackend_SpuDmaWrite(unsigned int offset, const void* src, unsigned int size) {
    psx::DrainSPUWorker();
    if (size <= psx::kSectorSize && size % psx::kDmaBlockBytes != 0U) {
        // EMI fills each nonzero AreaWork ring slot with a whole sector, including padding.
        constexpr auto kAreaWork = psx::kArenaTable[static_cast<usize>(psx::ArenaID::AreaWork)];
        auto& arenas = *psx::ActiveArenas();
        const auto address = arenas.GuestAddress(src);
        const auto slot_offset = address - kAreaWork.ps1_base;
        if (address > kAreaWork.ps1_base && slot_offset % psx::kSectorSize == 0U) {
            const auto ref = arenas.Reference(kAreaWork.id, address, psx::kSectorSize);
            const auto sector = arenas.Borrow(ref);
            if (!sector.Bytes().empty()) {
                psx::GlobalSPU().MemWrite(offset, sector.Bytes().data(),
                                          psx::compat::AlignUp(size, psx::kDmaBlockBytes));
                return;
            }
        }
    }
    psx::GlobalSPU().MemWrite(offset, src, size);
}

void Psx_SpuSetMusicVoiceMask(u32 mask) {
    psx::DrainSPUWorker();
    psx::GlobalSPU().SetMusicVoiceMask(mask);
}

void Psx_SpuMarkNextKeyOnMusic(int voice) {
    psx::DrainSPUWorker();
    if (voice >= 0) {
        psx::GlobalSPU().MarkNextKeyOnMusic(static_cast<usize>(voice));
    }
}
}
// NOLINTEND(readability-identifier-naming)
