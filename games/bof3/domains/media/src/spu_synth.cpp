#include <bof3/media/spu_synth.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace bof3::media {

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

// XA ADPCM constants.
constexpr usize kXaSubheaderBytes = 8u;
constexpr usize kXaSoundGroups = 18u;
constexpr usize kXaGroupBytes = 128u;
constexpr usize kXaUnitsPerGroup4Bit = 8u;
constexpr usize kXaSamplesPerUnit = 28u;
constexpr u8 kXaAudioFlag = 0x04u;
constexpr u8 kXaCodingStereoBit = 0x01u;
constexpr u8 kXaCodingHalfRateBit = 0x04u;
constexpr u8 kXaCoding8BitBit = 0x10u;
constexpr f64 kXaRateFullHz = 37800.0;
constexpr f64 kXaRateHalfHz = 18900.0;
constexpr std::array<i32, 4> kXaPos = {0, 60, 115, 98};
constexpr std::array<i32, 4> kXaNeg = {0, 0, -52, -55};
constexpr i32 kXaRoundBias = 32;
constexpr i32 kXaShiftBits = 6;
constexpr i32 kXaMaxShift = 12;
constexpr i32 kXaReservedShift = 9;

// SEP MIDI sequencer constants.
constexpr u8 kMidiNoteOff = 0x80u;
constexpr u8 kMidiNoteOn = 0x90u;
constexpr u8 kMidiControlChange = 0xB0u;
constexpr u8 kMidiProgramChange = 0xC0u;
constexpr u8 kMidiPitchBend = 0xE0u;
constexpr u8 kMidiMeta = 0xFFu;
constexpr u8 kMetaEndOfTrack = 0x2Fu;
constexpr u8 kMetaSetTempo = 0x51u;
constexpr u8 kCcVolume = 7u;
constexpr u8 kCcPan = 10u;
constexpr u8 kCcReverb = 91u;
constexpr u8 kDefaultChanVol = 100u;
constexpr u8 kDefaultChanPan = 64u;
constexpr f64 kUsPerSec = 1'000'000.0;
constexpr f64 kSemitonesPerOctave = 12.0;
constexpr f64 kBasePitchUnit = 4096.0;
constexpr i32 kMaxMidiVal = 127;
constexpr u32 kVlqShiftBits = 7u;
constexpr u8 kVlqDataMask = 0x7Fu;
constexpr u8 kMidiStatusBit = 0x80u;
constexpr u8 kMidiCmdMask = 0xF0u;
constexpr u8 kMidiChanMask = 0x0Fu;
constexpr u32 kMetaTempoBytes = 3u;
constexpr u32 kByteShift8 = 8u;
constexpr u32 kByteShift16 = 16u;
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
constexpr u8 kXaNibbleMask = 0x0Fu;
constexpr u8 kXaFilterMask = 0x03u;
constexpr u32 kXaNibbleShift = 4u;
constexpr u32 kXaSampleScaleShift = 12u;
constexpr usize kXaHeaderOffset = 4u;
constexpr usize kXaDataOffset = 16u;
constexpr usize kXaRowStride = 4u;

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

[[nodiscard]] u32 ReadVlq(const std::vector<u8>& data, usize& cursor) noexcept {
    u32 val = 0u;
    constexpr u32 kMaxVlqBytes = 4u;
    for (u32 i = 0u; i < kMaxVlqBytes && cursor < data.size(); ++i) {
        const u8 b = data[cursor++];
        val = (val << kVlqShiftBits) | static_cast<u32>(b & kVlqDataMask);
        if ((b & kMidiStatusBit) == 0u) break;
    }
    return val;
}

} // namespace

void SPUSynth::Reset() noexcept {
    m_ram.fill(0u);
    m_voices = {};
    m_hw = SpuHardwareSnapshot{};
    m_rev = ReverbRuntime{};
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

void SPUSynth::UploadRam(u32 byte_addr, ByteSpan data) noexcept {
    if (data.empty()) return;
    u32 pos = byte_addr & kSpuRamMask;
    for (byte b : data) {
        m_ram[pos] = static_cast<u8>(b);
        pos = (pos + 1u) & kSpuRamMask;
    }
}

ByteSpan SPUSynth::Ram() const noexcept {
    return std::as_bytes(std::span<const u8>{m_ram});
}

void SPUSynth::KeyOn(u32 voice, const VoiceParams& params) noexcept {
    if (voice >= kSpuVoiceCount) return;
    Voice& v = m_voices[voice];
    v = Voice{};
    v.active = true;
    v.cur_addr = params.start_addr & kSpuRamMask;
    v.loop_addr = params.loop_addr & kSpuRamMask;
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

void SPUSynth::KeyOff(u32 voice) noexcept {
    if (voice >= kSpuVoiceCount) return;
    m_voices[voice].key_off = true;
}

void SPUSynth::SetVoiceVolume(u32 voice, i16 vol_left, i16 vol_right) noexcept {
    if (voice >= kSpuVoiceCount) return;
    m_voices[voice].vol_left = vol_left;
    m_voices[voice].vol_right = vol_right;
}

void SPUSynth::SetVoicePitch(u32 voice, u16 pitch) noexcept {
    if (voice >= kSpuVoiceCount) return;
    m_voices[voice].pitch = pitch;
}

bool SPUSynth::IsVoiceActive(u32 voice) const noexcept {
    return voice < kSpuVoiceCount && m_voices[voice].active;
}

i32 SPUSynth::VoiceEnvelopeLevel(u32 voice) const noexcept {
    return voice < kSpuVoiceCount ? m_voices[voice].env_vol : 0;
}

void SPUSynth::SetMainVolume(i16 left, i16 right) noexcept {
    m_hw.main_vol_l = left;
    m_hw.main_vol_r = right;
}

void SPUSynth::SetReverbVolume(i16 left, i16 right) noexcept {
    m_hw.rev_vol_l = left;
    m_hw.rev_vol_r = right;
}

void SPUSynth::SetEonMask(u32 mask_24bit) noexcept {
    m_hw.eon_mask = mask_24bit & kEonMask24;
}

void SPUSynth::SetReverbPreset(ReverbPreset preset) noexcept {
    SetReverbRegisters(GetReverbPreset(preset));
}

void SPUSynth::SetReverbRegisters(const ReverbRegisterSet& regs) noexcept {
    m_hw.reverb_work_addr = regs.work_addr;
    m_hw.reverb_regs = regs.regs;
    m_hw.reverb_cursor = (static_cast<u32>(regs.work_addr) << kAddrShift) & kSpuRamMask;
    m_rev = ReverbRuntime{};
}

void SPUSynth::SetReverbMasterEnable(bool enabled) noexcept {
    m_hw.reverb_master_enable = enabled;
}

void SPUSynth::DecodeVoiceSample(Voice& v) noexcept {
    if (v.sample_idx >= kAdpcmBlockSamples) {
        if (!v.needs_decode && (v.block_flags & kAdpcmFlagEnd) != 0u) {
            v.cur_addr = v.loop_addr;
        }
        v.needs_decode = true;
        v.sample_idx = 0u;
    }
    if (v.needs_decode) {
        std::array<u8, kAdpcmBlockBytes> block{};
        if (v.cur_addr <= kSpuRamBytes - kAdpcmBlockBytes) {
            std::memcpy(block.data(), &m_ram[v.cur_addr], kAdpcmBlockBytes);
        } else {
            for (usize i = 0u; i < kAdpcmBlockBytes; ++i) {
                block[i] = m_ram[(v.cur_addr + static_cast<u32>(i)) & kSpuRamMask];
            }
        }
        v.block_flags = block[1];
        DecodeAdpcmBlock(block.data(), v.hist1, v.hist2, v.samples.data());
        if ((v.block_flags & kAdpcmFlagLoopStart) != 0u) v.loop_addr = v.cur_addr;
        v.cur_addr = (v.cur_addr + static_cast<u32>(kAdpcmBlockBytes)) & kSpuRamMask;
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
    if (v.env_stage == AdsrStage::Attack || v.env_stage == AdsrStage::Decay) {
        return StepEnvelopeAttackDecay(v, ctr);
    }
    if (v.env_stage == AdsrStage::Sustain || v.env_stage == AdsrStage::Release) {
        return StepEnvelopeSustainRelease(v, ctr);
    }
    v.active = false;
    return 0;
}

void SPUSynth::LoadSepTrack(ByteSpan score_bytes, u16 ticks_per_quarter, u32 us_per_quarter,
                            const SepProgramBank& bank) {
    m_seq.score.resize(score_bytes.size());
    if (!score_bytes.empty()) std::memcpy(m_seq.score.data(), score_bytes.data(), score_bytes.size());
    m_seq.bank = bank;
    m_seq.tpq = std::max<u16>(ticks_per_quarter, 1u);
    m_seq.us_per_quarter = std::max<u32>(us_per_quarter, 1u);
    m_seq.cursor = 0u;
    m_seq.pending_delta_ticks = 0u;
    m_seq.tick_accum = 0.0;
    m_seq.running_status = 0u;
    m_seq.chan_program.fill(0u);
    m_seq.chan_vol.fill(kDefaultChanVol);
    m_seq.chan_pan.fill(kDefaultChanPan);
    m_seq.chan_reverb.fill(false);
    m_seq.voice_for_note.fill(-1);
    m_seq.playing = false;
}

void SPUSynth::StartSequencer(bool loop) noexcept {
    if (m_seq.score.empty()) return;
    m_seq.cursor = 0u;
    m_seq.tick_accum = 0.0;
    m_seq.running_status = 0u;
    m_seq.loop = loop;
    m_seq.playing = true;
    m_seq.pending_delta_ticks = ReadVlq(m_seq.score, m_seq.cursor);
}

void SPUSynth::StopSequencer() noexcept {
    m_seq.playing = false;
}

void SPUSynth::ExecuteSeqMetaEvent() noexcept {
    if (m_seq.cursor >= m_seq.score.size()) {
        m_seq.playing = false;
        return;
    }
    const u8 meta_type = m_seq.score[m_seq.cursor++];
    const u32 len = ReadVlq(m_seq.score, m_seq.cursor);
    if (meta_type == kMetaEndOfTrack) {
        if (m_seq.loop) {
            m_seq.cursor = 0u;
            m_seq.running_status = 0u;
            m_seq.pending_delta_ticks = ReadVlq(m_seq.score, m_seq.cursor);
        } else {
            m_seq.playing = false;
        }
        return;
    }
    if (meta_type == kMetaSetTempo && len == kMetaTempoBytes && m_seq.cursor + kMetaTempoBytes <= m_seq.score.size()) {
        m_seq.us_per_quarter = (static_cast<u32>(m_seq.score[m_seq.cursor]) << kByteShift16) |
                               (static_cast<u32>(m_seq.score[m_seq.cursor + 1u]) << kByteShift8) |
                               static_cast<u32>(m_seq.score[m_seq.cursor + 2u]);
    }
    m_seq.cursor = std::min(m_seq.score.size(), m_seq.cursor + len);
}

void SPUSynth::TriggerSeqNoteOn(u8 ch, u8 note, u8 velocity) noexcept {
    const auto& prog = m_seq.bank.programs[m_seq.chan_program[ch] % kSepMaxPrograms];
    if (!prog.valid) return;
    const u32 v_idx = static_cast<u32>(ch) % static_cast<u32>(kSpuVoiceCount);
    const f64 semitones = static_cast<f64>(static_cast<i32>(note) - static_cast<i32>(prog.base_note));
    const f64 pitch_f = kBasePitchUnit * std::pow(2.0, semitones / kSemitonesPerOctave);
    const i32 vol_scale =
        (static_cast<i32>(velocity) * static_cast<i32>(m_seq.chan_vol[ch]) * prog.volume) / (kMaxMidiVal * kMaxMidiVal);
    const f32 pan_norm = static_cast<f32>(m_seq.chan_pan[ch]) / static_cast<f32>(kMaxMidiVal);
    const auto vl =
        static_cast<i16>(std::clamp(static_cast<i32>(static_cast<f32>(vol_scale) * (1.0f - pan_norm) *
                                                     static_cast<f32>(kEnvMax) / static_cast<f32>(kMaxMidiVal)),
                                    0, kEnvMax));
    const auto vr =
        static_cast<i16>(std::clamp(static_cast<i32>(static_cast<f32>(vol_scale) * pan_norm *
                                                     static_cast<f32>(kEnvMax) / static_cast<f32>(kMaxMidiVal)),
                                    0, kEnvMax));
    VoiceParams vp{};
    vp.start_addr = prog.sample_addr;
    vp.loop_addr = prog.loop_addr;
    vp.pitch = static_cast<u16>(std::clamp(pitch_f, 1.0, static_cast<f64>(kPitchMax)));
    vp.vol_left = vl;
    vp.vol_right = vr;
    vp.adsr1 = prog.adsr1;
    vp.adsr2 = prog.adsr2;
    KeyOn(v_idx, vp);
    m_seq.voice_for_note[ch] = static_cast<i8>(v_idx);
    if (m_seq.chan_reverb[ch] || prog.reverb) {
        m_hw.eon_mask |= (1u << v_idx);
    } else {
        m_hw.eon_mask &= ~(1u << v_idx);
    }
}

void SPUSynth::ExecuteSeqChannelMsg(u8 cmd, u8 ch, u8 d1, u8 d2) noexcept {
    if (cmd == kMidiControlChange) {
        if (d1 == kCcVolume) m_seq.chan_vol[ch] = d2;
        if (d1 == kCcPan) m_seq.chan_pan[ch] = d2;
        if (d1 == kCcReverb) m_seq.chan_reverb[ch] = d2 > 0u;
    } else if (cmd == kMidiNoteOff || (cmd == kMidiNoteOn && d2 == 0u)) {
        if (m_seq.voice_for_note[ch] >= 0) KeyOff(static_cast<u32>(m_seq.voice_for_note[ch]));
    } else if (cmd == kMidiNoteOn) {
        TriggerSeqNoteOn(ch, d1, d2);
    }
    (void)kMidiPitchBend;
}

void SPUSynth::ExecuteSeqEvent() noexcept {
    if (m_seq.cursor >= m_seq.score.size()) {
        m_seq.playing = false;
        return;
    }
    u8 status = m_seq.score[m_seq.cursor];
    if ((status & kMidiStatusBit) != 0u) {
        ++m_seq.cursor;
        if (status < kMidiMeta) m_seq.running_status = status;
    } else {
        status = m_seq.running_status;
    }
    if (status == kMidiMeta) {
        ExecuteSeqMetaEvent();
        return;
    }
    const u8 cmd = status & kMidiCmdMask;
    const u8 ch = status & kMidiChanMask;
    if (cmd == kMidiProgramChange && m_seq.cursor < m_seq.score.size()) {
        m_seq.chan_program[ch] = m_seq.score[m_seq.cursor++] & kVlqDataMask;
        return;
    }
    if (m_seq.cursor + 2u > m_seq.score.size()) {
        m_seq.playing = false;
        return;
    }
    const u8 d1 = m_seq.score[m_seq.cursor++];
    const u8 d2 = m_seq.score[m_seq.cursor++];
    ExecuteSeqChannelMsg(cmd, ch, d1, d2);
}

void SPUSynth::StepSequencerFrames(u32 frames) noexcept {
    if (!m_seq.playing || m_seq.score.empty()) return;
    const f64 ticks_per_sec =
        static_cast<f64>(m_seq.tpq) * (kUsPerSec / static_cast<f64>(std::max<u32>(m_seq.us_per_quarter, 1u)));
    m_seq.tick_accum += (static_cast<f64>(frames) / static_cast<f64>(kSpuSampleRateHz)) * ticks_per_sec;

    constexpr u32 kMaxEventsPerBlock = 128u;
    u32 guard = 0u;
    while (m_seq.playing && m_seq.tick_accum >= static_cast<f64>(m_seq.pending_delta_ticks) &&
           guard++ < kMaxEventsPerBlock) {
        m_seq.tick_accum -= static_cast<f64>(m_seq.pending_delta_ticks);
        ExecuteSeqEvent();
        if (!m_seq.playing) break;
        if (m_seq.cursor < m_seq.score.size()) {
            m_seq.pending_delta_ticks = ReadVlq(m_seq.score, m_seq.cursor);
        } else {
            m_seq.playing = false;
        }
    }
}

bool SPUSynth::PushXaSector(ByteSpan sector_2336) noexcept {
    if (sector_2336.size() != kXaSectorBytes) return false;
    XaSectorPacket pkt{};
    std::memcpy(pkt.bytes.data(), sector_2336.data(), kXaSectorBytes);
    return m_xa.sector_ring.Push(pkt);
}

void SPUSynth::ClearXaStream() noexcept {
    XaSectorPacket dummy{};
    while (m_xa.sector_ring.Pop(dummy)) {
    }
    m_xa.pcm_read = 0u;
    m_xa.pcm_count = 0u;
    m_xa.hist1.fill(0);
    m_xa.hist2.fill(0);
    m_xa.resample_pos = 0.0;
    m_xa.resample_step = kXaRateFullHz / static_cast<f64>(kSpuSampleRateHz);
    m_xa.seeded = false;
}

void SPUSynth::SetXaVolume(i16 left, i16 right) noexcept {
    m_xa.vol_left = left;
    m_xa.vol_right = right;
}

usize SPUSynth::QueuedXaSectors() const noexcept {
    return m_xa.sector_ring.size();
}

void SPUSynth::DecodeXaUnit4BitRt(const u8* grp, usize unit, bool stereo,
                                  std::array<i16, kAdpcmBlockSamples>& out) noexcept {
    const u8 hdr = grp[kXaHeaderOffset + unit];
    i32 shift = static_cast<i32>(hdr & kXaNibbleMask);
    if (shift > kXaMaxShift) shift = kXaReservedShift;
    const auto filter = static_cast<usize>((hdr >> kXaNibbleShift) & kXaFilterMask);
    const i32 f0 = kXaPos[filter];
    const i32 f1 = kXaNeg[filter];
    const usize ch = stereo ? (unit & 1u) : 0u;
    i32 p1 = m_xa.hist1[ch];
    i32 p2 = m_xa.hist2[ch];
    const usize byte_col = unit >> 1u;
    const bool high_nibble = (unit & 1u) != 0u;

    for (usize s = 0u; s < kXaSamplesPerUnit; ++s) {
        const u8 packed = grp[kXaDataOffset + s * kXaRowStride + byte_col];
        const u16 nib =
            high_nibble ? static_cast<u16>(packed >> kXaNibbleShift) : static_cast<u16>(packed & kXaNibbleMask);
        const i32 scaled = static_cast<i32>(static_cast<i16>(nib << kXaSampleScaleShift)) >> shift;
        const i32 pred = (p1 * f0 + p2 * f1 + kXaRoundBias) >> kXaShiftBits;
        const i16 val = Clamp16(scaled + pred);
        out[s] = val;
        p2 = p1;
        p1 = val;
    }
    m_xa.hist1[ch] = p1;
    m_xa.hist2[ch] = p2;
}

void SPUSynth::PushXaFramesRt(const std::array<std::array<i16, kAdpcmBlockSamples>, 2>& decoded, bool stereo) noexcept {
    if (stereo) {
        for (usize s = 0u; s < kXaSamplesPerUnit && m_xa.pcm_count < kXaPcmRingFrames; ++s) {
            const usize w = (m_xa.pcm_read + m_xa.pcm_count) & (kXaPcmRingFrames - 1u);
            m_xa.pcm_ring[w * 2u] = decoded[0][s];
            m_xa.pcm_ring[w * 2u + 1u] = decoded[1][s];
            ++m_xa.pcm_count;
        }
        return;
    }
    for (usize u = 0u; u < 2u; ++u) {
        for (usize s = 0u; s < kXaSamplesPerUnit && m_xa.pcm_count < kXaPcmRingFrames; ++s) {
            const usize w = (m_xa.pcm_read + m_xa.pcm_count) & (kXaPcmRingFrames - 1u);
            m_xa.pcm_ring[w * 2u] = decoded[u][s];
            m_xa.pcm_ring[w * 2u + 1u] = decoded[u][s];
            ++m_xa.pcm_count;
        }
    }
}

void SPUSynth::DecodeXaSectorRt(const XaSectorPacket& pkt) noexcept {
    const u8 submode = pkt.bytes[2];
    const u8 coding = pkt.bytes[kMetaTempoBytes];
    if ((submode & kXaAudioFlag) == 0u || (coding & kXaCoding8BitBit) != 0u) return;

    const bool stereo = (coding & kXaCodingStereoBit) != 0u;
    const bool half_rate = (coding & kXaCodingHalfRateBit) != 0u;
    m_xa.resample_step = (half_rate ? kXaRateHalfHz : kXaRateFullHz) / static_cast<f64>(kSpuSampleRateHz);

    const u8* payload = pkt.bytes.data() + kXaSubheaderBytes;
    for (usize g = 0u; g < kXaSoundGroups; ++g) {
        const u8* grp = payload + g * kXaGroupBytes;
        for (usize pair = 0u; pair < kXaUnitsPerGroup4Bit; pair += 2u) {
            std::array<std::array<i16, kXaSamplesPerUnit>, 2> decoded{};
            DecodeXaUnit4BitRt(grp, pair, stereo, decoded[0]);
            DecodeXaUnit4BitRt(grp, pair + 1u, stereo, decoded[1]);
            PushXaFramesRt(decoded, stereo);
        }
    }
}

void SPUSynth::PumpXaSectorsRt() noexcept {
    constexpr usize kMinFreeForSector = kXaSoundGroups * kXaSamplesPerUnit * 8u;
    XaSectorPacket pkt{};
    while (kXaPcmRingFrames - m_xa.pcm_count >= kMinFreeForSector && m_xa.sector_ring.Pop(pkt)) {
        DecodeXaSectorRt(pkt);
    }
}

void SPUSynth::PullXaSampleRt(i32& out_l, i32& out_r) noexcept {
    const auto pop_raw = [&](i16& l, i16& r) noexcept -> bool {
        if (m_xa.pcm_count == 0u) return false;
        l = m_xa.pcm_ring[m_xa.pcm_read * 2u];
        r = m_xa.pcm_ring[m_xa.pcm_read * 2u + 1u];
        m_xa.pcm_read = (m_xa.pcm_read + 1u) & (kXaPcmRingFrames - 1u);
        --m_xa.pcm_count;
        return true;
    };

    if (!m_xa.seeded) {
        if (!pop_raw(m_xa.prev_l, m_xa.prev_r)) {
            out_l = 0;
            out_r = 0;
            return;
        }
        if (!pop_raw(m_xa.curr_l, m_xa.curr_r)) {
            m_xa.curr_l = m_xa.prev_l;
            m_xa.curr_r = m_xa.prev_r;
        }
        m_xa.seeded = true;
    }

    while (m_xa.resample_pos >= 1.0) {
        m_xa.prev_l = m_xa.curr_l;
        m_xa.prev_r = m_xa.curr_r;
        if (!pop_raw(m_xa.curr_l, m_xa.curr_r)) {
            out_l = 0;
            out_r = 0;
            m_xa.seeded = false;
            m_xa.resample_pos = 0.0;
            return;
        }
        m_xa.resample_pos -= 1.0;
    }

    const f64 t = m_xa.resample_pos;
    out_l = static_cast<i32>(static_cast<f64>(m_xa.prev_l) + static_cast<f64>(m_xa.curr_l - m_xa.prev_l) * t);
    out_r = static_cast<i32>(static_cast<f64>(m_xa.prev_r) + static_cast<f64>(m_xa.curr_r - m_xa.prev_r) * t);
    m_xa.resample_pos += m_xa.resample_step;
}

void SPUSynth::RenderStereoI16(i16* out_interleaved, u32 frames) noexcept {
    if (out_interleaved == nullptr || frames == 0u) return;

    std::array<i32, kRenderChunkFrames> dry_l{};
    std::array<i32, kRenderChunkFrames> dry_r{};
    std::array<i16, kRenderChunkFrames> rev_in_l{};
    std::array<i16, kRenderChunkFrames> rev_in_r{};
    std::array<i32, kRenderChunkFrames> rev_out_l{};
    std::array<i32, kRenderChunkFrames> rev_out_r{};

    u32 offset = 0u;
    while (offset < frames) {
        const u32 chunk = static_cast<u32>(std::min<usize>(kRenderChunkFrames, static_cast<usize>(frames - offset)));
        StepSequencerFrames(chunk);
        PumpXaSectorsRt();

        for (u32 i = 0u; i < chunk; ++i) {
            i32 sum_l = 0;
            i32 sum_r = 0;
            i32 r_in_l = 0;
            i32 r_in_r = 0;

            for (u32 v = 0u; v < kSpuVoiceCount; ++v) {
                if (!m_voices[v].active) continue;
                i16 sample = StepVoiceSample(m_voices[v]);
                const i32 env = StepVoiceEnvelope(m_voices[v]);
                sample = static_cast<i16>((static_cast<i32>(sample) * env) >> kEnvShift15);
                const i32 vl = (static_cast<i32>(sample) * static_cast<i32>(m_voices[v].vol_left)) >> kVolShift14;
                const i32 vr = (static_cast<i32>(sample) * static_cast<i32>(m_voices[v].vol_right)) >> kVolShift14;
                sum_l += vl;
                sum_r += vr;
                if ((m_hw.eon_mask & (1u << v)) != 0u) {
                    r_in_l += vl;
                    r_in_r += vr;
                }
            }

            i32 xa_l = 0;
            i32 xa_r = 0;
            PullXaSampleRt(xa_l, xa_r);
            sum_l += (xa_l * static_cast<i32>(m_xa.vol_left)) >> kVolShift14;
            sum_r += (xa_r * static_cast<i32>(m_xa.vol_right)) >> kVolShift14;

            dry_l[i] = sum_l;
            dry_r[i] = sum_r;
            rev_in_l[i] = Clamp16(r_in_l >> 1);
            rev_in_r[i] = Clamp16(r_in_r >> 1);
        }

        if (m_reverb_quality == ReverbQuality::StudioHd) {
            ProcessReverbStudioHd(rev_in_l.data(), rev_in_r.data(), rev_out_l.data(), rev_out_r.data(), chunk);
        } else {
            ProcessHardwareReverbBlock(rev_in_l.data(), rev_in_r.data(), rev_out_l.data(), rev_out_r.data(), chunk);
        }

        for (u32 i = 0u; i < chunk; ++i) {
            const i32 wet_l = (rev_out_l[i] * static_cast<i32>(m_hw.rev_vol_l)) >> kVolShift14;
            const i32 wet_r = (rev_out_r[i] * static_cast<i32>(m_hw.rev_vol_r)) >> kVolShift14;
            const i32 mix_l = Clamp16((dry_l[i] + wet_l) >> 1);
            const i32 mix_r = Clamp16((dry_r[i] + wet_r) >> 1);
            const usize out_idx = static_cast<usize>(offset + i) * 2u;
            out_interleaved[out_idx] = Clamp16((mix_l * static_cast<i32>(m_hw.main_vol_l)) >> kVolShift15);
            out_interleaved[out_idx + 1u] = Clamp16((mix_r * static_cast<i32>(m_hw.main_vol_r)) >> kVolShift15);
        }
        offset += chunk;
    }
}

void SPUSynth::RenderStereoF32(f32* out_interleaved, u32 frames) noexcept {
    if (out_interleaved == nullptr || frames == 0u) return;
    std::array<i16, kRenderChunkFrames * 2u> tmp{};
    u32 offset = 0u;
    while (offset < frames) {
        const u32 chunk = static_cast<u32>(std::min<usize>(kRenderChunkFrames, static_cast<usize>(frames - offset)));
        RenderStereoI16(tmp.data(), chunk);
        const usize samples = static_cast<usize>(chunk) * 2u;
        f32* dst = out_interleaved + static_cast<usize>(offset) * 2u;
        for (usize i = 0u; i < samples; ++i) {
            dst[i] = static_cast<f32>(tmp[i]) * kInvInt16F;
        }
        offset += chunk;
    }
}

void SPUSynth::SynthRenderCallback(void* userdata, float* out_interleaved, uint32_t frames, uint32_t channels,
                                   uint32_t sample_rate) noexcept {
    auto* self = static_cast<SPUSynth*>(userdata);
    if (self == nullptr || out_interleaved == nullptr || frames == 0u || channels != 2u) return;
    if (sample_rate == kSpuSampleRateHz || sample_rate == 0u) {
        self->RenderStereoF32(out_interleaved, frames);
        return;
    }

    const f64 step = static_cast<f64>(kSpuSampleRateHz) / static_cast<f64>(sample_rate);
    auto pull_one = [&](i16& l, i16& r) noexcept {
        std::array<i16, 2> pair{};
        self->RenderStereoI16(pair.data(), 1u);
        l = pair[0];
        r = pair[1];
    };
    if (!self->m_cb_seeded) {
        pull_one(self->m_cb_prev_l, self->m_cb_prev_r);
        pull_one(self->m_cb_curr_l, self->m_cb_curr_r);
        self->m_cb_seeded = true;
    }
    for (u32 i = 0u; i < frames; ++i) {
        while (self->m_cb_resample_pos >= 1.0) {
            self->m_cb_prev_l = self->m_cb_curr_l;
            self->m_cb_prev_r = self->m_cb_curr_r;
            pull_one(self->m_cb_curr_l, self->m_cb_curr_r);
            self->m_cb_resample_pos -= 1.0;
        }
        const f32 t = static_cast<f32>(self->m_cb_resample_pos);
        const f32 l = static_cast<f32>(self->m_cb_prev_l) + static_cast<f32>(self->m_cb_curr_l - self->m_cb_prev_l) * t;
        const f32 r = static_cast<f32>(self->m_cb_prev_r) + static_cast<f32>(self->m_cb_curr_r - self->m_cb_prev_r) * t;
        out_interleaved[static_cast<usize>(i) * 2u] = l * kInvInt16F;
        out_interleaved[static_cast<usize>(i) * 2u + 1u] = r * kInvInt16F;
        self->m_cb_resample_pos += step;
    }
}

AudioSynthNode SPUSynth::AsSynthNode() noexcept {
    return AudioSynthNode{
        ENGINE_AUDIO_SYNTH_ABI_VERSION, static_cast<uint32_t>(sizeof(AudioSynthNode)), "bof3.spu", this,
        &SPUSynth::SynthRenderCallback,
    };
}

} // namespace bof3::media
