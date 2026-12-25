// [bof3:spu-synth] PS1 SPU voice engine, SampleBank, and stereo mixer.
#include <bof3/render/audio/spu_synth.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace bof3::audio {
namespace {

constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;
constexpr u32 kSpuRamMask = static_cast<u32>(kSpuRamBytes - 1u);
constexpr u32 kAddrShift = 3u;
constexpr u32 kPitchMax = 0x3FFFu;
constexpr u32 kPitchShift = 4u;
constexpr u32 kSposUnit = 0x10000u;
constexpr u32 kGaussFracShift = 8u;
constexpr u32 kGaussFracMask = 0xFFu;
constexpr u8 kAdpcmFlagEnd = 0x01u;
constexpr u8 kAdpcmFlagRepeat = 0x02u;
constexpr u8 kAdpcmFlagLoopStart = 0x04u;
constexpr u8 kAdpcmEndSampleCutoff = 20u;
constexpr u32 kGaussWinMask = 3u;
constexpr u32 kGaussWinSize = 4u;

constexpr i32 kEnvMax = 0x7FFF;
constexpr i32 kEnvExpKnee = 0x6000;
constexpr i32 kEnvRateThreshold = 48;
constexpr i32 kEnvRatePivot = 11;
constexpr i32 kEnvExpPenalty = 8;
constexpr u32 kEnvShift15 = 15u;
constexpr u32 kVolShift14 = 14u;
constexpr u32 kVolShift15 = 15u;
constexpr u32 kEonMask24 = 0x00FFFFFFu;
constexpr f32 kInvInt16F = 1.0f / 32768.0f;
constexpr usize kRenderChunkFrames = 256u;
constexpr u8 kDefaultChanVol = 100u;
constexpr u8 kDefaultChanPan = 64u;
constexpr u32 kAdsrAttackRateShift = 8u;
constexpr u32 kAdsrDecayRateShift = 4u;
constexpr u32 kAdsrSustainLevelShift = 11u;
constexpr u32 kAdsrSustainRateShift = 6u;
constexpr u16 kAdsrExpMask = 0x8000u;
constexpr u16 kAdsrDecMask = 0x4000u;
constexpr u16 kAdsrRelExpMask = 0x0020u;
constexpr u16 kAdsrRelRateMask = 0x1Fu;
constexpr u16 kAdsrRate7Mask = 0x7Fu;
constexpr u16 kAdsrNibbleMask = 0x0Fu;
constexpr i32 kAdsrRateScale4 = 4;

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return static_cast<i16>(std::clamp(value, kI16Min, kI16Max));
}

[[nodiscard]] constexpr u32 AdsrDenominator(i32 rate) noexcept {
    return rate < kEnvRateThreshold ? 1u : (1u << ((rate >> 2) - kEnvRatePivot));
}

[[nodiscard]] constexpr i32 AdsrIncreaseStep(i32 rate) noexcept {
    const i32 base = 7 - (rate & 3);
    return rate < kEnvRateThreshold ? (base << (kEnvRatePivot - (rate >> 2))) : base;
}

[[nodiscard]] constexpr i32 AdsrDecreaseStep(i32 rate) noexcept {
    const i32 base = -8 + (rate & 3);
    return rate < kEnvRateThreshold ? (base * (1 << (kEnvRatePivot - (rate >> 2)))) : base;
}

[[nodiscard]] constexpr bool AdsrFires(u32 clock, i32 rate) noexcept {
    const u32 den = AdsrDenominator(rate);
    return (clock & (den - 1u)) == (den >> 1u);
}

void AdvanceSpuReverbCursor(u32& cursor, u16 work_addr, u32 ticks, u32 frames) noexcept {
    const u32 base = (static_cast<u32>(work_addr) << kAddrShift) & kSpuRamMask;
    const u32 span = static_cast<u32>(kSpuRamBytes) - base;
    if (span == 0u) return;
    const u32 pairs = ((ticks & 1u) + frames) >> 1u;
    const u32 rel = (cursor >= base) ? (cursor - base) : 0u;
    const u32 adv = (pairs * 2u) % span;
    const u32 next = rel + adv;
    cursor = base + ((next >= span) ? (next - span) : next);
}

constexpr u32 kHdDecayFrames = 4096u;
constexpr u32 kHwDecayMarginFrames = 64u;

} // namespace

SampleBank::SampleBank() : m_bytes(kSpuRamBytes, 0u) {}

void SampleBank::Reset() noexcept {
    std::ranges::fill(m_bytes, static_cast<u8>(0u));
    m_next_append_addr = static_cast<u32>(kSpuRamBytes);
}

void SampleBank::Upload(u32 byte_addr, ByteSpan data) {
    if (data.empty()) return;
    constexpr u64 kMaxBankBytes = u64{256} * 1024u * 1024u;
    const u64 end = static_cast<u64>(byte_addr) + static_cast<u64>(data.size());
    if (end > kMaxBankBytes) return;
    if (end > m_bytes.size()) {
        const u64 aligned_end = (end + kAdpcmBlockBytes - 1u) & ~(static_cast<u64>(kAdpcmBlockBytes) - 1u);
        m_bytes.resize(static_cast<usize>(aligned_end), 0u);
    }
    std::memcpy(m_bytes.data() + byte_addr, data.data(), data.size());
    if (end > m_next_append_addr) {
        const u64 aligned_next = (end + kAdpcmBlockBytes - 1u) & ~(static_cast<u64>(kAdpcmBlockBytes) - 1u);
        m_next_append_addr = static_cast<u32>(aligned_next);
    }
}

u32 SampleBank::AddSample(ByteSpan adpcm_bytes) {
    const u32 addr = m_next_append_addr;
    if (!adpcm_bytes.empty()) {
        Upload(addr, adpcm_bytes);
    }
    return addr;
}

void SampleBank::ReadBlock(u32 byte_addr, u8 out[kAdpcmBlockBytes]) const noexcept {
    std::memset(out, 0, kAdpcmBlockBytes);
    const u64 sz = m_bytes.size();
    const u64 start = static_cast<u64>(byte_addr);
    if (start >= sz) return;
    const u64 avail = std::min<u64>(static_cast<u64>(kAdpcmBlockBytes), sz - start);
    std::memcpy(out, m_bytes.data() + static_cast<usize>(start), static_cast<usize>(avail));
}

ByteSpan SampleBank::Bytes() const noexcept {
    return std::as_bytes(std::span<const u8>{m_bytes});
}

void SPUSynth::ResetUnlocked() noexcept {
    m_sample_bank.Reset();
    for (auto& v : m_voices) v = Voice{};
    std::ranges::fill(m_voice_eon, static_cast<u8>(0u));
    m_hw = SpuHardwareSnapshot{};
    m_rev.ClearState();
    m_seq.playing = false;
    m_seq.cursor = 0u;
    m_seq.pending_delta_ticks = 0u;
    m_seq.tick_accum = 0.0;
    m_seq.running_status = 0u;
    m_seq.chan_program.fill(0u);
    m_seq.chan_vol.fill(kDefaultChanVol);
    m_seq.chan_pan.fill(kDefaultChanPan);
    m_seq.chan_reverb.fill(false);
    m_seq.voice_for_note.fill(-1);
    ClearXaStream();
    m_cb_resample_pos = 0.0;
    m_cb_seeded = false;
    ResetStudioHd();
}

void SPUSynth::Reset() noexcept {
    RtSpinLock lock{m_rt_lock};
    ResetUnlocked();
}

void SPUSynth::UploadRam(u32 byte_addr, ByteSpan data) {
    RtSpinLock lock{m_rt_lock};
    m_sample_bank.Upload(byte_addr, data);
}

u32 SPUSynth::AddSample(ByteSpan adpcm_bytes) {
    RtSpinLock lock{m_rt_lock};
    return m_sample_bank.AddSample(adpcm_bytes);
}

ByteSpan SPUSynth::Ram() const noexcept {
    return m_sample_bank.Bytes();
}

void SPUSynth::ReserveVoices(usize count) {
    RtSpinLock lock{m_rt_lock};
    const usize target = std::max(count, kSpuVoiceCount);
    if (target > m_voices.size()) {
        m_voices.resize(target);
        m_voice_eon.resize(target, 0u);
    }
}

void SPUSynth::KeyOnUnlocked(u32 voice, const VoiceParams& params) noexcept {
    if (voice >= m_voices.size()) return;
    Voice& v = m_voices[voice];
    v = Voice{};
    v.active = true;
    v.cur_addr = params.start_addr;
    v.loop_addr = params.loop_addr;
    v.pitch = params.pitch;
    v.vol_left = params.vol_left;
    v.vol_right = params.vol_right;
    v.adsr1 = params.adsr1;
    v.adsr2 = params.adsr2;
    v.sample_idx = static_cast<u8>(kAdpcmBlockSamples);
    v.needs_decode = true;
    v.env_stage = AdsrStage::Attack;
    v.env_vol = 0;
    v.env_counter = m_hw.ticks;
    for (u32 i = 0u; i < kGaussWinSize; ++i) DecodeVoiceSample(v);
}

void SPUSynth::KeyOn(u32 voice, const VoiceParams& params) noexcept {
    RtSpinLock lock{m_rt_lock};
    KeyOnUnlocked(voice, params);
}

void SPUSynth::KeyOffUnlocked(u32 voice) noexcept {
    if (voice >= m_voices.size()) return;
    m_voices[voice].key_off = true;
}

void SPUSynth::KeyOff(u32 voice) noexcept {
    RtSpinLock lock{m_rt_lock};
    KeyOffUnlocked(voice);
}

void SPUSynth::SetVoiceVolume(u32 voice, i16 vol_left, i16 vol_right) noexcept {
    RtSpinLock lock{m_rt_lock};
    if (voice >= m_voices.size()) return;
    m_voices[voice].vol_left = vol_left;
    m_voices[voice].vol_right = vol_right;
}

void SPUSynth::SetVoicePitch(u32 voice, u16 pitch) noexcept {
    RtSpinLock lock{m_rt_lock};
    if (voice >= m_voices.size()) return;
    m_voices[voice].pitch = pitch;
}

void SPUSynth::SetVoiceReverbUnlocked(u32 voice, bool enabled) noexcept {
    if (voice >= m_voice_eon.size()) return;
    m_voice_eon[voice] = enabled ? 1u : 0u;
    if (voice < kSpuVoiceCount) {
        if (enabled) {
            m_hw.eon_mask |= (1u << voice);
        } else {
            m_hw.eon_mask &= ~(1u << voice);
        }
    }
}

void SPUSynth::SetVoiceReverb(u32 voice, bool enabled) noexcept {
    RtSpinLock lock{m_rt_lock};
    SetVoiceReverbUnlocked(voice, enabled);
}

bool SPUSynth::IsVoiceActive(u32 voice) const noexcept {
    return voice < m_voices.size() && m_voices[voice].active;
}

i32 SPUSynth::VoiceEnvelopeLevel(u32 voice) const noexcept {
    return voice < m_voices.size() ? m_voices[voice].env_vol : 0;
}

void SPUSynth::SetMainVolume(i16 left, i16 right) noexcept {
    RtSpinLock lock{m_rt_lock};
    m_hw.main_vol_l = left;
    m_hw.main_vol_r = right;
}

void SPUSynth::SetReverbVolume(i16 left, i16 right) noexcept {
    RtSpinLock lock{m_rt_lock};
    m_hw.rev_vol_l = left;
    m_hw.rev_vol_r = right;
}

void SPUSynth::SetEonMask(u32 mask_24bit) noexcept {
    RtSpinLock lock{m_rt_lock};
    m_hw.eon_mask = mask_24bit & kEonMask24;
    const usize n = std::min(kSpuVoiceCount, m_voice_eon.size());
    for (usize i = 0u; i < n; ++i) {
        m_voice_eon[i] = ((m_hw.eon_mask & (1u << i)) != 0u) ? 1u : 0u;
    }
}

void SPUSynth::SetReverbPreset(ReverbPreset preset) noexcept {
    SetReverbRegisters(GetReverbPreset(preset));
}

void SPUSynth::SetReverbRegistersUnlocked(const ReverbRegisterSet& regs) noexcept {
    m_hw.reverb_work_addr = regs.work_addr;
    m_hw.reverb_regs = regs.regs;
    m_hw.reverb_cursor = (static_cast<u32>(regs.work_addr) << kAddrShift) & kSpuRamMask;
    m_rev.ClearState();
}

void SPUSynth::SetReverbRegisters(const ReverbRegisterSet& regs) noexcept {
    RtSpinLock lock{m_rt_lock};
    SetReverbRegistersUnlocked(regs);
}

void SPUSynth::SetReverbMasterEnable(bool enabled) noexcept {
    RtSpinLock lock{m_rt_lock};
    m_hw.reverb_master_enable = enabled;
}

void SPUSynth::DecodeVoiceSample(Voice& v) noexcept {
    if (v.sample_idx >= kAdpcmBlockSamples) {
        if (!v.needs_decode && (v.block_flags & kAdpcmFlagEnd) != 0u) v.cur_addr = v.loop_addr;
        v.needs_decode = true;
        v.sample_idx = 0u;
    }
    if (v.needs_decode) {
        const ByteSpan ram = m_sample_bank.Bytes();
        const usize bank_sz = std::max<usize>(ram.size(), kAdpcmBlockBytes);
        if (static_cast<u64>(v.cur_addr) + kAdpcmBlockBytes <= ram.size()) {
            const auto* raw = reinterpret_cast<const u8*>(ram.data()) + v.cur_addr;
            v.block_flags = raw[1];
            DecodeAdpcmBlock(raw, v.hist1, v.hist2, v.samples.data());
        } else {
            std::array<u8, kAdpcmBlockBytes> block{};
            m_sample_bank.ReadBlock(v.cur_addr, block.data());
            v.block_flags = block[1];
            DecodeAdpcmBlock(block.data(), v.hist1, v.hist2, v.samples.data());
        }
        if ((v.block_flags & kAdpcmFlagLoopStart) != 0u) v.loop_addr = v.cur_addr;
        const u32 next_addr = v.cur_addr + static_cast<u32>(kAdpcmBlockBytes);
        v.cur_addr = (next_addr < bank_sz) ? next_addr : static_cast<u32>(next_addr % bank_sz);
        v.needs_decode = false;
    }
    v.gauss_win[v.gauss_pos] = v.samples[v.sample_idx++];
    v.gauss_pos = static_cast<u8>((v.gauss_pos + 1u) & kGaussWinMask);
}

i16 SPUSynth::StepVoiceSample(Voice& v) noexcept {
    if ((v.block_flags & (kAdpcmFlagEnd | kAdpcmFlagRepeat)) == kAdpcmFlagEnd &&
        v.sample_idx >= kAdpcmEndSampleCutoff) {
        v.active = false;
        v.env_vol = 0;
        v.env_stage = AdsrStage::Off;
        return 0;
    }

    const u32 pitch = std::min<u32>(v.pitch, kPitchMax);
    while (v.pitch_pos >= kSposUnit) {
        DecodeVoiceSample(v);
        v.pitch_pos -= kSposUnit;
    }

    const u32 frac = (v.pitch_pos >> kGaussFracShift) & kGaussFracMask;
    const i16 s0 = v.gauss_win[v.gauss_pos & kGaussWinMask];
    const i16 s1 = v.gauss_win[(v.gauss_pos + 1u) & kGaussWinMask];
    const i16 s2 = v.gauss_win[(v.gauss_pos + 2u) & kGaussWinMask];
    const i16 s3 = v.gauss_win[(v.gauss_pos + 3u) & kGaussWinMask];
    v.pitch_pos += pitch << kPitchShift;
    return GaussInterpolate(frac, s0, s1, s2, s3);
}

i32 SPUSynth::StepEnvelopeAttackDecay(Voice& v, u32 ctr) noexcept {
    if (v.env_stage == AdsrStage::Attack) {
        i32 rate = static_cast<i32>((v.adsr1 >> kAdsrAttackRateShift) & kAdsrRate7Mask);
        if ((v.adsr1 & kAdsrExpMask) != 0u && v.env_vol >= kEnvExpKnee) rate += kEnvExpPenalty;
        if (AdsrFires(ctr, rate)) {
            v.env_vol += AdsrIncreaseStep(rate);
            if (v.env_vol >= kEnvMax) {
                v.env_vol = kEnvMax;
                v.env_stage = AdsrStage::Decay;
            }
        }
        return v.env_vol;
    }
    const i32 rate = static_cast<i32>((v.adsr1 >> kAdsrDecayRateShift) & kAdsrNibbleMask) * kAdsrRateScale4;
    if (AdsrFires(ctr, rate)) {
        v.env_vol = std::max(0, v.env_vol + ((AdsrDecreaseStep(rate) * v.env_vol) >> kEnvShift15));
        const i32 sustain_lvl = static_cast<i32>(v.adsr1 & kAdsrNibbleMask);
        if (((v.env_vol >> kAdsrSustainLevelShift) & static_cast<i32>(kAdsrNibbleMask)) <= sustain_lvl) {
            v.env_stage = AdsrStage::Sustain;
        }
    }
    return v.env_vol;
}

i32 SPUSynth::StepEnvelopeSustainRelease(Voice& v, u32 ctr) noexcept {
    if (v.env_stage == AdsrStage::Sustain) {
        i32 rate = static_cast<i32>((v.adsr2 >> kAdsrSustainRateShift) & kAdsrRate7Mask);
        const bool dec = (v.adsr2 & kAdsrDecMask) != 0u;
        const bool exp_mode = (v.adsr2 & kAdsrExpMask) != 0u;
        if (!dec && exp_mode && v.env_vol >= kEnvExpKnee) rate += kEnvExpPenalty;
        if (AdsrFires(ctr, rate)) {
            if (!dec) {
                v.env_vol = std::min(kEnvMax, v.env_vol + AdsrIncreaseStep(rate));
            } else {
                const i32 step = AdsrDecreaseStep(rate);
                v.env_vol = std::max(0, v.env_vol + (exp_mode ? ((step * v.env_vol) >> kEnvShift15) : step));
            }
        }
        return v.env_vol;
    }
    const i32 rate = static_cast<i32>(v.adsr2 & kAdsrRelRateMask) * kAdsrRateScale4;
    const bool exp_mode = (v.adsr2 & kAdsrRelExpMask) != 0u;
    if (AdsrFires(ctr, rate)) {
        const i32 step = AdsrDecreaseStep(rate);
        v.env_vol += exp_mode ? ((step * v.env_vol) >> kEnvShift15) : step;
        if (v.env_vol <= 0) {
            v.env_vol = 0;
            v.env_stage = AdsrStage::Off;
            v.active = false;
        }
    }
    return v.env_vol;
}

i32 SPUSynth::StepVoiceEnvelope(Voice& v) noexcept {
    const u32 ctr = v.env_counter++;
    if (v.key_off && v.env_stage != AdsrStage::Off) v.env_stage = AdsrStage::Release;
    if (v.env_stage == AdsrStage::Attack || v.env_stage == AdsrStage::Decay) return StepEnvelopeAttackDecay(v, ctr);
    if (v.env_stage == AdsrStage::Sustain || v.env_stage == AdsrStage::Release) {
        return StepEnvelopeSustainRelease(v, ctr);
    }
    v.active = false;
    return 0;
}

bool SPUSynth::IsFullyIdle() const noexcept {
    if (m_seq.playing || m_rev.dirty) return false;
    if (m_xa.pcm_count != 0u || m_xa.sector_ring.size() != 0u) return false;
    for (const auto& v : m_voices) {
        if (v.active) return false;
    }
    return true;
}

void SPUSynth::AdvanceIdleFrames(u32 frames) noexcept {
    if (m_reverb_quality != ReverbQuality::StudioHd) {
        AdvanceSpuReverbCursor(m_hw.reverb_cursor, m_hw.reverb_work_addr, m_hw.ticks, frames);
    }
    m_hw.ticks += frames;
    m_xa.seeded = false;
    m_xa.resample_pos = 0.0;
}

namespace {

struct SustainParams {
    i32 rate = 0;
    u32 mask = 0u;
    u32 half = 0u;
    i32 inc = 0;
    i32 dec_step = 0;
    bool dec = false;
    bool exp_mode = false;
};

[[nodiscard]] SustainParams MakeSustainParams(u16 adsr2) noexcept {
    const i32 rate = static_cast<i32>((adsr2 >> kAdsrSustainRateShift) & kAdsrRate7Mask);
    const u32 den = AdsrDenominator(rate);
    return SustainParams{
        .rate = rate,
        .mask = den - 1u,
        .half = den >> 1u,
        .inc = AdsrIncreaseStep(rate),
        .dec_step = AdsrDecreaseStep(rate),
        .dec = (adsr2 & kAdsrDecMask) != 0u,
        .exp_mode = (adsr2 & kAdsrExpMask) != 0u,
    };
}

[[nodiscard]] inline i32 StepSustainFast(i32 env, u32 ctr, const SustainParams& sp) noexcept {
    if (!sp.dec && sp.exp_mode && env >= kEnvExpKnee) {
        const i32 adj = sp.rate + kEnvExpPenalty;
        return AdsrFires(ctr, adj) ? std::min(kEnvMax, env + AdsrIncreaseStep(adj)) : env;
    }
    if ((ctr & sp.mask) != sp.half) return env;
    if (!sp.dec) return std::min(kEnvMax, env + sp.inc);
    return std::max(0, env + (sp.exp_mode ? ((sp.dec_step * env) >> kEnvShift15) : sp.dec_step));
}

} // namespace

void SPUSynth::MixActiveVoicesChunk(i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r, u32 chunk,
                                    bool& any_reverb) noexcept {
    const usize voice_count = m_voices.size();
    for (usize v = 0u; v < voice_count; ++v) {
        Voice& voice = m_voices[v];
        if (!voice.active) continue;
        const bool eon = (v < m_voice_eon.size()) && (m_voice_eon[v] != 0u);
        if (eon) any_reverb = true;
        const i32 vol_l = static_cast<i32>(voice.vol_left);
        const i32 vol_r = static_cast<i32>(voice.vol_right);
        const u32 pitch_step = std::min<u32>(voice.pitch, kPitchMax) << kPitchShift;
        const SustainParams sp = MakeSustainParams(voice.adsr2);
        u32 pitch_pos = voice.pitch_pos;
        u8 gauss_pos = voice.gauss_pos;
        i32 env = voice.env_vol;
        u32 env_ctr = voice.env_counter;
        for (u32 i = 0u; i < chunk; ++i) {
            if ((voice.block_flags & (kAdpcmFlagEnd | kAdpcmFlagRepeat)) == kAdpcmFlagEnd &&
                voice.sample_idx >= kAdpcmEndSampleCutoff) {
                voice.active = false;
                voice.env_vol = 0;
                voice.env_stage = AdsrStage::Off;
                env = 0;
                break;
            }
            while (pitch_pos >= kSposUnit) {
                voice.gauss_pos = gauss_pos;
                DecodeVoiceSample(voice);
                gauss_pos = voice.gauss_pos;
                pitch_pos -= kSposUnit;
            }
            const u32 frac = (pitch_pos >> kGaussFracShift) & kGaussFracMask;
            i16 sample = GaussInterpolate(
                frac, voice.gauss_win[gauss_pos & kGaussWinMask], voice.gauss_win[(gauss_pos + 1u) & kGaussWinMask],
                voice.gauss_win[(gauss_pos + 2u) & kGaussWinMask], voice.gauss_win[(gauss_pos + 3u) & kGaussWinMask]);
            pitch_pos += pitch_step;
            if (!voice.key_off && voice.env_stage == AdsrStage::Sustain) {
                env = StepSustainFast(env, env_ctr++, sp);
            } else {
                voice.env_vol = env;
                voice.env_counter = env_ctr;
                env = StepVoiceEnvelope(voice);
                env_ctr = voice.env_counter;
                if (!voice.active) break;
            }
            sample = static_cast<i16>((static_cast<i32>(sample) * env) >> kEnvShift15);
            const i32 vl = (static_cast<i32>(sample) * vol_l) >> kVolShift14;
            const i32 vr = (static_cast<i32>(sample) * vol_r) >> kVolShift14;
            dry_l[i] += vl;
            dry_r[i] += vr;
            if (eon) {
                rev_l[i] += vl;
                rev_r[i] += vr;
            }
        }
        voice.pitch_pos = pitch_pos;
        voice.gauss_pos = gauss_pos;
        voice.env_vol = env;
        voice.env_counter = env_ctr;
    }
}

void SPUSynth::FinishChunkReverb(const i32* dry_l, const i32* dry_r, const i32* rev_acc_l, const i32* rev_acc_r,
                                 i16* out_chunk, u32 chunk, bool any_reverb) noexcept {
    const i32 main_l = static_cast<i32>(m_hw.main_vol_l);
    const i32 main_r = static_cast<i32>(m_hw.main_vol_r);
    if (!any_reverb && !m_rev.dirty) {
        if (m_reverb_quality != ReverbQuality::StudioHd) {
            AdvanceSpuReverbCursor(m_hw.reverb_cursor, m_hw.reverb_work_addr, m_hw.ticks, chunk);
        }
        m_hw.ticks += chunk;
        for (u32 i = 0u; i < chunk; ++i) {
            const i32 mix_l = Clamp16(dry_l[i] >> 1);
            const i32 mix_r = Clamp16(dry_r[i] >> 1);
            out_chunk[static_cast<usize>(i) * 2u] = Clamp16((mix_l * main_l) >> kVolShift15);
            out_chunk[static_cast<usize>(i) * 2u + 1u] = Clamp16((mix_r * main_r) >> kVolShift15);
        }
        return;
    }

    std::array<i16, kRenderChunkFrames> rev_in_l;
    std::array<i16, kRenderChunkFrames> rev_in_r;
    std::array<i32, kRenderChunkFrames> rev_out_l;
    std::array<i32, kRenderChunkFrames> rev_out_r;
    i32 in_or = 0;
    for (u32 i = 0u; i < chunk; ++i) {
        const i16 rl = Clamp16(rev_acc_l[i] >> 1);
        const i16 rr = Clamp16(rev_acc_r[i] >> 1);
        rev_in_l[i] = rl;
        rev_in_r[i] = rr;
        in_or |= static_cast<i32>(rl) | static_cast<i32>(rr);
    }
    if (in_or != 0) {
        m_rev.dirty = true;
        m_rev.silent_frames = 0u;
    }

    if (m_reverb_quality == ReverbQuality::StudioHd) {
        ProcessReverbStudioHd(rev_in_l.data(), rev_in_r.data(), rev_out_l.data(), rev_out_r.data(), chunk);
    } else {
        ProcessHardwareReverbBlock(rev_in_l.data(), rev_in_r.data(), rev_out_l.data(), rev_out_r.data(), chunk);
    }

    const i32 rev_l = static_cast<i32>(m_hw.rev_vol_l);
    const i32 rev_r = static_cast<i32>(m_hw.rev_vol_r);
    i32 out_or = 0;
    for (u32 i = 0u; i < chunk; ++i) {
        out_or |= rev_out_l[i] | rev_out_r[i];
        const i32 wet_l = (rev_out_l[i] * rev_l) >> kVolShift14;
        const i32 wet_r = (rev_out_r[i] * rev_r) >> kVolShift14;
        const i32 mix_l = Clamp16((dry_l[i] + wet_l) >> 1);
        const i32 mix_r = Clamp16((dry_r[i] + wet_r) >> 1);
        out_chunk[static_cast<usize>(i) * 2u] = Clamp16((mix_l * main_l) >> kVolShift15);
        out_chunk[static_cast<usize>(i) * 2u + 1u] = Clamp16((mix_r * main_r) >> kVolShift15);
    }

    if (in_or == 0 && out_or == 0) {
        m_rev.silent_frames += chunk;
        const u32 base = (static_cast<u32>(m_hw.reverb_work_addr) << kAddrShift) & kSpuRamMask;
        const u32 decay_limit = (m_reverb_quality == ReverbQuality::StudioHd)
                                    ? kHdDecayFrames
                                    : ((static_cast<u32>(kSpuRamBytes) - base) + kHwDecayMarginFrames);
        if (m_rev.silent_frames >= decay_limit) {
            m_rev.dirty = false;
            m_rev.silent_frames = 0u;
        }
    } else {
        m_rev.silent_frames = 0u;
    }
}

void SPUSynth::RenderStereoI16(i16* out_interleaved, u32 frames) noexcept {
    if (out_interleaved == nullptr || frames == 0u) return;

    if (IsFullyIdle()) {
        std::fill_n(out_interleaved, static_cast<usize>(frames) * 2u, static_cast<i16>(0));
        AdvanceIdleFrames(frames);
        return;
    }

    std::array<i32, kRenderChunkFrames> dry_l;
    std::array<i32, kRenderChunkFrames> dry_r;
    std::array<i32, kRenderChunkFrames> rev_acc_l;
    std::array<i32, kRenderChunkFrames> rev_acc_r;

    u32 offset = 0u;
    while (offset < frames) {
        const u32 chunk = static_cast<u32>(std::min<usize>(kRenderChunkFrames, static_cast<usize>(frames - offset)));
        StepSequencerFrames(chunk);
        PumpXaSectorsRt();

        std::fill_n(dry_l.data(), chunk, 0);
        std::fill_n(dry_r.data(), chunk, 0);
        std::fill_n(rev_acc_l.data(), chunk, 0);
        std::fill_n(rev_acc_r.data(), chunk, 0);

        bool any_reverb = false;
        MixActiveVoicesChunk(dry_l.data(), dry_r.data(), rev_acc_l.data(), rev_acc_r.data(), chunk, any_reverb);

        if (m_xa.pcm_count != 0u || m_xa.seeded) {
            const i32 xa_vol_l = static_cast<i32>(m_xa.vol_left);
            const i32 xa_vol_r = static_cast<i32>(m_xa.vol_right);
            for (u32 i = 0u; i < chunk; ++i) {
                i32 xa_l = 0;
                i32 xa_r = 0;
                PullXaSampleRt(xa_l, xa_r);
                dry_l[i] += (xa_l * xa_vol_l) >> kVolShift14;
                dry_r[i] += (xa_r * xa_vol_r) >> kVolShift14;
            }
        }

        FinishChunkReverb(dry_l.data(), dry_r.data(), rev_acc_l.data(), rev_acc_r.data(),
                          out_interleaved + static_cast<usize>(offset) * 2u, chunk, any_reverb);
        offset += chunk;
    }
}

void SPUSynth::RenderStereoF32(f32* out_interleaved, u32 frames) noexcept {
    if (out_interleaved == nullptr || frames == 0u) return;
    if (IsFullyIdle()) {
        std::fill_n(out_interleaved, static_cast<usize>(frames) * 2u, 0.0f);
        AdvanceIdleFrames(frames);
        return;
    }
    std::array<i16, kRenderChunkFrames * 2u> tmp;
    u32 offset = 0u;
    while (offset < frames) {
        const u32 chunk = static_cast<u32>(std::min<usize>(kRenderChunkFrames, static_cast<usize>(frames - offset)));
        RenderStereoI16(tmp.data(), chunk);
        const usize samples = static_cast<usize>(chunk) * 2u;
        f32* dst = out_interleaved + static_cast<usize>(offset) * 2u;
        for (usize i = 0u; i < samples; ++i) dst[i] = static_cast<f32>(tmp[i]) * kInvInt16F;
        offset += chunk;
    }
}

void SPUSynth::SynthRenderCallback(void* userdata, f32* out_interleaved, u32 frames, u32 channels,
                                   u32 sample_rate) noexcept {
    auto* self = static_cast<SPUSynth*>(userdata);
    if (self == nullptr || out_interleaved == nullptr || frames == 0u || channels != 2u) return;

    // Non-blocking try-acquire: never block the RT audio thread; output silence if main thread is resizing.
    if (self->m_rt_lock.test_and_set(std::memory_order_acquire)) {
        std::fill_n(out_interleaved, static_cast<usize>(frames) * channels, 0.0f);
        return;
    }
    struct RtUnlock {
        std::atomic_flag& flag;
        ~RtUnlock() noexcept { flag.clear(std::memory_order_release); }
    } unlock{self->m_rt_lock};

    if (sample_rate == kSpuSampleRateHz || sample_rate == 0u) {
        self->RenderStereoF32(out_interleaved, frames);
        return;
    }

    const f64 step = static_cast<f64>(kSpuSampleRateHz) / static_cast<f64>(sample_rate);
    const bool idle_zero = self->IsFullyIdle() && self->m_cb_prev_l == 0 && self->m_cb_prev_r == 0 &&
                           self->m_cb_curr_l == 0 && self->m_cb_curr_r == 0;
    if (idle_zero) {
        std::fill_n(out_interleaved, static_cast<usize>(frames) * 2u, 0.0f);
        f64 pos = self->m_cb_resample_pos;
        u32 pulls = self->m_cb_seeded ? 0u : 2u;
        self->m_cb_seeded = true;
        const f64 last_pos = pos + static_cast<f64>(frames - 1u) * step;
        const u32 whole = static_cast<u32>(last_pos);
        pulls += whole;
        self->m_cb_resample_pos = (last_pos - static_cast<f64>(whole)) + step;
        if (pulls > 0u) self->AdvanceIdleFrames(pulls);
        return;
    }

    std::array<i16, kRenderChunkFrames * 2u> src_buf;
    usize src_pos = 0u;
    usize src_len = 0u;
    const auto refill = [&](u32 out_rem, u32 min_pull) noexcept {
        constexpr f64 kConservativeGuard = 1e-6;
        const f64 rem_est = std::floor(self->m_cb_resample_pos + static_cast<f64>(out_rem) * step - kConservativeGuard);
        const u32 want = static_cast<u32>(std::max<f64>(static_cast<f64>(min_pull), rem_est));
        const u32 count = std::min<u32>(static_cast<u32>(kRenderChunkFrames), want);
        self->RenderStereoI16(src_buf.data(), count);
        src_pos = 0u;
        src_len = count;
    };
    const auto pull_one = [&](u32 out_rem, i16& l, i16& r) noexcept {
        if (src_pos >= src_len) refill(out_rem, 1u);
        l = src_buf[src_pos * 2u];
        r = src_buf[src_pos * 2u + 1u];
        ++src_pos;
    };

    if (!self->m_cb_seeded) {
        refill(frames - 1u, 2u);
        pull_one(frames - 1u, self->m_cb_prev_l, self->m_cb_prev_r);
        pull_one(frames - 1u, self->m_cb_curr_l, self->m_cb_curr_r);
        self->m_cb_seeded = true;
    }
    f64 pos = self->m_cb_resample_pos;
    i16 prev_l = self->m_cb_prev_l;
    i16 prev_r = self->m_cb_prev_r;
    i16 curr_l = self->m_cb_curr_l;
    i16 curr_r = self->m_cb_curr_r;
    for (u32 i = 0u; i < frames; ++i) {
        while (pos >= 1.0) {
            prev_l = curr_l;
            prev_r = curr_r;
            pull_one(frames - 1u - i, curr_l, curr_r);
            pos -= 1.0;
        }
        const f32 t = static_cast<f32>(pos);
        const f32 l = static_cast<f32>(prev_l) + static_cast<f32>(curr_l - prev_l) * t;
        const f32 r = static_cast<f32>(prev_r) + static_cast<f32>(curr_r - prev_r) * t;
        out_interleaved[static_cast<usize>(i) * 2u] = l * kInvInt16F;
        out_interleaved[static_cast<usize>(i) * 2u + 1u] = r * kInvInt16F;
        pos += step;
    }
    self->m_cb_resample_pos = pos;
    self->m_cb_prev_l = prev_l;
    self->m_cb_prev_r = prev_r;
    self->m_cb_curr_l = curr_l;
    self->m_cb_curr_r = curr_r;
}

AudioSynthNode SPUSynth::AsSynthNode() noexcept {
    return AudioSynthNode{
        ENGINE_AUDIO_SYNTH_ABI_VERSION, static_cast<u32>(sizeof(AudioSynthNode)), "bof3.spu", this,
        &SPUSynth::SynthRenderCallback,
    };
}

} // namespace bof3::audio
