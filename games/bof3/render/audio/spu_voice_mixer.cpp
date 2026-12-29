// [bof3:spu-voice-mixer] PS1 SPU ADPCM decode, ADSR state machine, Gaussian interpolation, and dry/wet mix.
#include <bof3/render/audio/spu_synth.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

namespace bof3::audio {
namespace {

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
constexpr usize kRenderChunkFrames = 512u;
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

constexpr u32 kHdDecayFrames = 4096u;
constexpr u32 kHwDecayMarginFrames = 64u;
constexpr u32 kMaxBulkScanBlocks = 64u;
constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;
constexpr f32 kInvInt16 = 1.0f / 32768.0f;
constexpr f32 kInt16Scale = 32768.0f;
constexpr f32 kStudioHalfMix = 0.5f;

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return ::core::ClampTo<i16>(value, kI16Min, kI16Max);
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

[[nodiscard]] u8 PeekBlockFlags(ByteSpan ram, u32 byte_addr) noexcept {
    const usize idx = static_cast<usize>(byte_addr) + 1u;
    return idx < ram.size() ? static_cast<u8>(ram[idx]) : static_cast<u8>(0u);
}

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

void FillSustainEnvChunk(i32& env, u32& env_ctr, const SustainParams& sp, i16* env_buf, u32 frames) noexcept {
    const bool exp_inc_knee = !sp.dec && sp.exp_mode && env >= kEnvExpKnee;
    const u32 rem_to_fire = (sp.half - env_ctr) & sp.mask;
    if (!exp_inc_knee && rem_to_fire >= frames) {
        std::fill_n(env_buf, frames, static_cast<i16>(env));
        env_ctr += frames;
        return;
    }
    for (u32 i = 0u; i < frames; ++i) {
        env = StepSustainFast(env, env_ctr++, sp);
        env_buf[i] = static_cast<i16>(env);
    }
}

} // namespace

void SPUSynth::DecodeVoiceSample(Voice& v) noexcept {
    if (v.sample_idx >= kAdpcmBlockSamples) {
        if (!v.needs_decode && (v.block_flags & kAdpcmFlagEnd) != 0u) v.cur_addr = v.loop_addr;
        v.needs_decode = true;
        v.sample_idx = 0u;
    }
    if (v.needs_decode) {
        DecodeAdpcmBlockForVoice(*m_rt_sample_bank, v);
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

bool SPUSynth::IsCoreIdle() const noexcept {
    if (m_seq.playing || m_rev.dirty) return false;
    if (m_xa.pcm_count != 0u || !m_xa.sector_ring.empty()) return false;
    return std::ranges::all_of(m_voices, [](const Voice& v) noexcept { return !v.active; });
}

bool SPUSynth::IsFullyIdle() const noexcept {
    if (m_mix_quality == AudioMixQuality::StudioFloat32 && m_limiter_tail_frames > 0u) return false;
    return IsCoreIdle();
}

bool SPUSynth::IsMusicVoiceRt(usize voice_idx) const noexcept {
    return std::ranges::any_of(m_seq.voice_for_note,
                               [voice_idx](i8 seq_v) noexcept { return std::cmp_equal(seq_v, voice_idx); });
}

void SPUSynth::AdvanceIdleFrames(u32 frames) noexcept {
    if (m_reverb_quality != ReverbQuality::StudioHd) {
        AdvanceSpuReverbCursor(m_hw.reverb_cursor, m_hw.reverb_work_addr, m_hw.ticks, frames);
    }
    m_hw.ticks += frames;
    m_xa.seeded = false;
    m_xa.resample_pos = 0.0;
}

void SPUSynth::DecodeAdpcmBlockForVoice(const SampleBank& bank, Voice& v) noexcept {
    if (!v.needs_decode && (v.block_flags & kAdpcmFlagEnd) != 0u) v.cur_addr = v.loop_addr;
    const ByteSpan ram = bank.Bytes();
    const usize bank_sz = std::max<usize>(ram.size(), kAdpcmBlockBytes);
    if (static_cast<u64>(v.cur_addr) + kAdpcmBlockBytes <= ram.size()) {
        const auto* raw = reinterpret_cast<const u8*>(ram.data()) + v.cur_addr;
        v.block_flags = raw[1];
        DecodeAdpcmBlock(raw, v.hist1, v.hist2, v.samples.data());
    } else {
        std::array<u8, kAdpcmBlockBytes> block{};
        bank.ReadBlock(v.cur_addr, block.data());
        v.block_flags = block[1];
        DecodeAdpcmBlock(block.data(), v.hist1, v.hist2, v.samples.data());
    }
    if ((v.block_flags & kAdpcmFlagLoopStart) != 0u) v.loop_addr = v.cur_addr;
    const u32 next_addr = v.cur_addr + static_cast<u32>(kAdpcmBlockBytes);
    v.cur_addr = (next_addr < bank_sz) ? next_addr : static_cast<u32>(next_addr % bank_sz);
    v.sample_idx = 0u;
    v.needs_decode = false;
}

bool SPUSynth::CanBulkPullWithoutEnd(const SampleBank& bank, const Voice& v, u32 exact_adv) noexcept {
    const ByteSpan ram = bank.Bytes();
    const usize bank_sz = std::max<usize>(ram.size(), kAdpcmBlockBytes);
    u32 safe_samples = 0u;
    u32 sim_addr = v.cur_addr;
    u32 sim_loop = v.loop_addr;

    if (!v.needs_decode) {
        if ((v.block_flags & (kAdpcmFlagEnd | kAdpcmFlagRepeat)) == kAdpcmFlagEnd) return false;
        safe_samples = static_cast<u32>(kAdpcmBlockSamples) - v.sample_idx;
        if (safe_samples >= exact_adv) return true;
        if ((v.block_flags & kAdpcmFlagEnd) != 0u) sim_addr = sim_loop;
    }

    for (u32 blk = 0u; blk < kMaxBulkScanBlocks && safe_samples < exact_adv; ++blk) {
        const u8 flags = PeekBlockFlags(ram, sim_addr);
        if ((flags & (kAdpcmFlagEnd | kAdpcmFlagRepeat)) == kAdpcmFlagEnd) return false;
        if ((flags & kAdpcmFlagLoopStart) != 0u) sim_loop = sim_addr;
        safe_samples += static_cast<u32>(kAdpcmBlockSamples);
        const u32 next_addr = sim_addr + static_cast<u32>(kAdpcmBlockBytes);
        sim_addr = (next_addr < bank_sz) ? next_addr : static_cast<u32>(next_addr % bank_sz);
        if ((flags & kAdpcmFlagEnd) != 0u) sim_addr = sim_loop;
    }
    return safe_samples >= exact_adv;
}

void SPUSynth::PullVoiceSamplesBulk(const SampleBank& bank, Voice& v, i16* pcm_buf, u32& pcm_count,
                                    u32 count) noexcept {
    const ByteSpan ram = bank.Bytes();
    const usize bank_sz = std::max<usize>(ram.size(), kAdpcmBlockBytes);
    while (count > 0u) {
        const bool at_block_boundary = v.needs_decode || v.sample_idx >= kAdpcmBlockSamples;
        if (at_block_boundary && count >= kAdpcmBlockSamples) {
            if (!v.needs_decode && (v.block_flags & kAdpcmFlagEnd) != 0u) v.cur_addr = v.loop_addr;
            if (static_cast<u64>(v.cur_addr) + kAdpcmBlockBytes <= ram.size()) {
                const auto* raw = reinterpret_cast<const u8*>(ram.data()) + v.cur_addr;
                v.block_flags = raw[1];
                DecodeAdpcmBlock(raw, v.hist1, v.hist2, pcm_buf + pcm_count);
            } else {
                std::array<u8, kAdpcmBlockBytes> block{};
                bank.ReadBlock(v.cur_addr, block.data());
                v.block_flags = block[1];
                DecodeAdpcmBlock(block.data(), v.hist1, v.hist2, pcm_buf + pcm_count);
            }
            if ((v.block_flags & kAdpcmFlagLoopStart) != 0u) v.loop_addr = v.cur_addr;
            const u32 next_addr = v.cur_addr + static_cast<u32>(kAdpcmBlockBytes);
            v.cur_addr = (next_addr < bank_sz) ? next_addr : static_cast<u32>(next_addr % bank_sz);
            v.sample_idx = static_cast<u8>(kAdpcmBlockSamples);
            v.needs_decode = false;
            pcm_count += static_cast<u32>(kAdpcmBlockSamples);
            count -= static_cast<u32>(kAdpcmBlockSamples);
            continue;
        }
        if (at_block_boundary) {
            DecodeAdpcmBlockForVoice(bank, v);
        }
        const u32 avail = static_cast<u32>(kAdpcmBlockSamples) - v.sample_idx;
        const u32 take = std::min(count, avail);
        std::memcpy(pcm_buf + pcm_count, v.samples.data() + v.sample_idx, static_cast<usize>(take) * sizeof(i16));
        v.sample_idx = static_cast<u8>(v.sample_idx + take);
        pcm_count += take;
        count -= take;
    }
}

void SPUSynth::SyncGaussWindowFromPcm(Voice& v, const i16* pcm_buf, u32 pcm_count) noexcept {
    if (pcm_count < kGaussWinSize) return;
    std::memcpy(v.gauss_win.data(), pcm_buf + (pcm_count - kGaussWinSize), kGaussWinSize * sizeof(i16));
    v.gauss_pos = 0u;
}

bool SPUSynth::VoiceReachedEnd(const Voice& v) noexcept {
    return (v.block_flags & (kAdpcmFlagEnd | kAdpcmFlagRepeat)) == kAdpcmFlagEnd &&
           v.sample_idx >= kAdpcmEndSampleCutoff;
}

u32 SPUSynth::StepVoiceChunkFallback(Voice& voice, u32 chunk, u32 pitch_step, i16* pcm_buf, u32& pcm_count,
                                     i16* env_buf, u32& start_pos, u32& cur_pos, i32& env, u32& env_ctr) noexcept {
    constexpr u32 kPitchIntShift = 16u;
    constexpr u32 kPitchFracMask = kSposUnit - 1u;
    const SustainParams sp = MakeSustainParams(voice.adsr2);
    u32 rel_base = 0u;
    u32 active_frames = 0u;
    for (u32 i = 0u; i < chunk; ++i) {
        if (VoiceReachedEnd(voice)) {
            voice.active = false;
            voice.env_vol = 0;
            voice.env_stage = AdsrStage::Off;
            env = 0;
            break;
        }
        const u32 steps = cur_pos >> kPitchIntShift;
        if (steps > 0u) {
            PullVoiceSamplesBulk(*m_rt_sample_bank, voice, pcm_buf, pcm_count, steps);
            cur_pos &= kPitchFracMask;
            rel_base += steps;
        }
        if (i == 0u) start_pos = (rel_base << kPitchIntShift) | cur_pos;
        cur_pos += pitch_step;
        if (!voice.key_off && voice.env_stage == AdsrStage::Sustain) {
            env = StepSustainFast(env, env_ctr++, sp);
        } else {
            voice.env_vol = env;
            voice.env_counter = env_ctr;
            env = StepVoiceEnvelope(voice);
            env_ctr = voice.env_counter;
            if (!voice.active) break;
        }
        env_buf[active_frames++] = static_cast<i16>(env);
    }
    return active_frames;
}

u32 SPUSynth::AdvanceVoiceChunkRt(Voice& voice, u32 chunk, const VoiceChunkBuffers& work, u32& out_start_pos) noexcept {
    constexpr u32 kGaussLastTap = 3u;
    constexpr u32 kPitchIntShift = 16u;
    constexpr u32 kPitchFracMask = kSposUnit - 1u;

    const u32 pitch_step = std::min<u32>(voice.pitch, kPitchMax) << kPitchShift;
    const SustainParams sp = MakeSustainParams(voice.adsr2);

    work.pcm[0] = voice.gauss_win[voice.gauss_pos & kGaussWinMask];
    work.pcm[1] = voice.gauss_win[(voice.gauss_pos + 1u) & kGaussWinMask];
    work.pcm[2] = voice.gauss_win[(voice.gauss_pos + 2u) & kGaussWinMask];
    work.pcm[kGaussLastTap] = voice.gauss_win[(voice.gauss_pos + kGaussLastTap) & kGaussWinMask];
    u32 pcm_count = kGaussWinSize;

    out_start_pos = voice.pitch_pos;
    u32 cur_pos = voice.pitch_pos;
    u32 active_frames = 0u;
    i32 env = voice.env_vol;
    u32 env_ctr = voice.env_counter;

    const bool non_releasing =
        !voice.key_off && voice.env_stage != AdsrStage::Release && voice.env_stage != AdsrStage::Off;
    const u32 last_start_pos = cur_pos + (pitch_step * (chunk - 1u));
    const u32 exact_adv = last_start_pos >> kPitchIntShift;
    if (non_releasing && CanBulkPullWithoutEnd(*m_rt_sample_bank, voice, exact_adv)) {
        if (exact_adv > 0u) PullVoiceSamplesBulk(*m_rt_sample_bank, voice, work.pcm, pcm_count, exact_adv);
        cur_pos = (last_start_pos & kPitchFracMask) + pitch_step;
        active_frames = chunk;
        if (voice.env_stage == AdsrStage::Sustain) {
            FillSustainEnvChunk(env, env_ctr, sp, work.env, chunk);
        } else {
            for (u32 i = 0u; i < chunk; ++i) work.env[i] = static_cast<i16>(StepVoiceEnvelope(voice));
            env = voice.env_vol;
            env_ctr = voice.env_counter;
        }
    } else {
        active_frames = StepVoiceChunkFallback(voice, chunk, pitch_step, work.pcm, pcm_count, work.env, out_start_pos,
                                               cur_pos, env, env_ctr);
    }
    SyncGaussWindowFromPcm(voice, work.pcm, pcm_count);
    voice.pitch_pos = cur_pos;
    voice.env_vol = env;
    voice.env_counter = env_ctr;
    return active_frames;
}

void SPUSynth::MixActiveVoicesChunk(const ChunkMixBuffers& bufs, u32 chunk, bool& any_reverb) noexcept {
    constexpr usize kSimdAlign = 32u;
    constexpr usize kChunkPcmMargin = 16u;
    constexpr usize kMaxChunkPcm = (kRenderChunkFrames * kGaussWinSize) + kChunkPcmMargin;
    alignas(kSimdAlign) std::array<i16, kMaxChunkPcm> pcm_buf;
    alignas(kSimdAlign) std::array<i16, kRenderChunkFrames> env_buf;
    const VoiceChunkBuffers work{pcm_buf.data(), env_buf.data()};

    const SpuMixVoiceBlockFn mix_fn = ActiveSpuMixVoiceFn();
    const i16* const gauss = SpuGaussTableData();
    const usize voice_count = m_voices.size();
    for (usize v = 0u; v < voice_count; ++v) {
        Voice& voice = m_voices[v];
        if (!voice.active) continue;
        const bool eon = (v < m_voice_eon.size()) && (m_voice_eon[v] != 0u);
        if (eon) any_reverb = true;
        const u32 pitch_step = std::min<u32>(voice.pitch, kPitchMax) << kPitchShift;

        u32 start_pos = 0u;
        const u32 active_frames = AdvanceVoiceChunkRt(voice, chunk, work, start_pos);
        PublishVoiceMirrorRt(static_cast<u32>(v));
        if (active_frames == 0u) continue;

        const SpuVoiceMixBlockParams mix_p{pcm_buf.data(),
                                           env_buf.data(),
                                           start_pos,
                                           pitch_step,
                                           active_frames,
                                           static_cast<i32>(voice.vol_left),
                                           static_cast<i32>(voice.vol_right),
                                           eon};
        const bool route_bgm = (bufs.bgm_l != nullptr) && (bufs.bgm_r != nullptr) && IsMusicVoiceRt(v);
        mix_fn(mix_p, gauss, route_bgm ? bufs.bgm_l : bufs.dry_l, route_bgm ? bufs.bgm_r : bufs.dry_r, bufs.rev_l,
               bufs.rev_r);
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
        SpuFinalizeDryChunkSimd(dry_l, dry_r, out_chunk, chunk, main_l, main_r);
        return;
    }

    constexpr usize kSimdAlign = 32u;
    alignas(kSimdAlign) std::array<i16, kRenderChunkFrames> rev_in_l;
    alignas(kSimdAlign) std::array<i16, kRenderChunkFrames> rev_in_r;
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> rev_out_l;
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> rev_out_r;
    const i32 in_or = SpuClampReverbInputSimd(rev_acc_l, rev_acc_r, rev_in_l.data(), rev_in_r.data(), chunk);
    if (in_or != 0) {
        m_rev.dirty = true;
        m_rev.silent_frames = 0u;
    }

    if (m_reverb_quality == ReverbQuality::StudioHd) {
        ProcessReverbStudioHd(rev_in_l.data(), rev_in_r.data(), rev_out_l.data(), rev_out_r.data(), chunk);
    } else {
        ProcessHardwareReverbBlockDrained(rev_in_l.data(), rev_in_r.data(), rev_out_l.data(), rev_out_r.data(), chunk);
    }

    const i32 rev_l = static_cast<i32>(m_hw.rev_vol_l);
    const i32 rev_r = static_cast<i32>(m_hw.rev_vol_r);
    const i32 out_or = SpuFinalizeWetChunkSimd(dry_l, dry_r, rev_out_l.data(), rev_out_r.data(), out_chunk, chunk,
                                               rev_l, rev_r, main_l, main_r);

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

void SPUSynth::FinishChunkStudioFloat32(const ChunkMixBuffers& bufs, i16* out_chunk, u32 chunk,
                                        bool any_reverb) noexcept {
    if (!m_mastering_dsp_configured) ResetMasteringDspRt();

    constexpr usize kSimdAlign = 32u;
    alignas(kSimdAlign) std::array<i16, kRenderChunkFrames> rev_in_l{};
    alignas(kSimdAlign) std::array<i16, kRenderChunkFrames> rev_in_r{};
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> rev_out_l{};
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> rev_out_r{};

    const bool any_wet = any_reverb || m_rev.dirty;
    i32 in_or = 0;
    i32 wet_or = 0;
    if (any_wet) {
        in_or = SpuClampReverbInputSimd(bufs.rev_l, bufs.rev_r, rev_in_l.data(), rev_in_r.data(), chunk);
        if (in_or != 0) {
            m_rev.dirty = true;
            m_rev.silent_frames = 0u;
        }
        ProcessReverbStudioHd(rev_in_l.data(), rev_in_r.data(), rev_out_l.data(), rev_out_r.data(), chunk);
    } else {
        m_hw.ticks += chunk;
    }

    const i32 rev_l = static_cast<i32>(m_hw.rev_vol_l);
    const i32 rev_r = static_cast<i32>(m_hw.rev_vol_r);
    const f32 main_scale_l = static_cast<f32>(m_hw.main_vol_l) * kInvInt16;
    const f32 main_scale_r = static_cast<f32>(m_hw.main_vol_r) * kInvInt16;

    for (u32 i = 0u; i < chunk; ++i) {
        const i32 wl = any_wet ? ((rev_out_l[i] * rev_l) >> kVolShift14) : 0;
        const i32 wr = any_wet ? ((rev_out_r[i] * rev_r) >> kVolShift14) : 0;
        wet_or |= wl | wr;
        f32 fl = ((static_cast<f32>(bufs.dry_l[i]) + static_cast<f32>(wl)) * kStudioHalfMix) * main_scale_l * kInvInt16;
        f32 fr = ((static_cast<f32>(bufs.dry_r[i]) + static_cast<f32>(wr)) * kStudioHalfMix) * main_scale_r * kInvInt16;
        fl = m_dc_blocker_l.Process(fl);
        fr = m_dc_blocker_r.Process(fr);
        m_limiter.ProcessFrame(fl, fr);
        out_chunk[static_cast<usize>(i) * 2u] = Clamp16(static_cast<i32>(std::round(fl * kInt16Scale)));
        out_chunk[static_cast<usize>(i) * 2u + 1u] = Clamp16(static_cast<i32>(std::round(fr * kInt16Scale)));
    }

    if (any_wet) {
        if (in_or == 0 && wet_or == 0) {
            m_rev.silent_frames += chunk;
            if (m_rev.silent_frames >= kHdDecayFrames) {
                m_rev.dirty = false;
                m_rev.silent_frames = 0u;
            }
        } else {
            m_rev.silent_frames = 0u;
        }
    }

    if (!IsCoreIdle()) {
        m_limiter_tail_frames = static_cast<u32>(::core::dsp::StereoLookaheadLimiter::kLookaheadFrames);
    } else if (m_limiter_tail_frames > 0u) {
        m_limiter_tail_frames = (m_limiter_tail_frames > chunk) ? (m_limiter_tail_frames - chunk) : 0u;
    }
}

u32 SPUSynth::AdvanceSequencerChunk(u32 max_chunk) noexcept {
    if (!m_seq.playing || m_seq.score.empty()) return max_chunk;
    StepSequencerFrames(1u);
    if (!m_seq.playing || m_seq.score.empty() || max_chunk <= 1u) return max_chunk;

    constexpr f64 kUsPerSec = 1'000'000.0;
    const f64 ticks_per_sec =
        static_cast<f64>(m_seq.tpq) * (kUsPerSec / static_cast<f64>(std::max<u32>(m_seq.us_per_quarter, 1u)));
    const f64 ticks_per_frame = (1.0 / static_cast<f64>(kSpuSampleRateHz)) * ticks_per_sec;
    const f64 target = static_cast<f64>(m_seq.pending_delta_ticks);

    u32 chunk = 1u;
    while (chunk < max_chunk) {
        const f64 next_accum = m_seq.tick_accum + ticks_per_frame;
        if (next_accum >= target) break;
        m_seq.tick_accum = next_accum;
        ++chunk;
    }
    return chunk;
}

bool SPUSynth::PrepareStudioDuckingRt() noexcept {
    if (!m_mastering_dsp_configured) ResetMasteringDspRt();
    const bool ducking_on = m_sfx_ducking_enabled.load(std::memory_order_acquire);
    if (ducking_on != m_rt_ducking_prev) {
        m_ducker.Reset();
        m_rt_ducking_prev = ducking_on;
    }
    return ducking_on;
}

void SPUSynth::MixXaChunkRt(const ChunkMixBuffers& bufs, u32 chunk) noexcept {
    if (m_xa.pcm_count == 0u && !m_xa.seeded) return;
    const i32 xa_vol_l = static_cast<i32>(m_xa.vol_left);
    const i32 xa_vol_r = static_cast<i32>(m_xa.vol_right);
    i32* const xa_dst_l = (bufs.bgm_l != nullptr) ? bufs.bgm_l : bufs.dry_l;
    i32* const xa_dst_r = (bufs.bgm_r != nullptr) ? bufs.bgm_r : bufs.dry_r;
    for (u32 i = 0u; i < chunk; ++i) {
        i32 xa_l = 0;
        i32 xa_r = 0;
        PullXaSampleRt(xa_l, xa_r);
        xa_dst_l[i] += (xa_l * xa_vol_l) >> kVolShift14;
        xa_dst_r[i] += (xa_r * xa_vol_r) >> kVolShift14;
    }
}

void SPUSynth::ApplyStudioFloat32Mastering(const ChunkMixBuffers& bufs, i16* out_chunk, u32 chunk,
                                           bool any_reverb) noexcept {
    if (bufs.bgm_l != nullptr && bufs.bgm_r != nullptr) {
        for (u32 i = 0u; i < chunk; ++i) {
            const f32 sfx_energy =
                std::max(std::abs(static_cast<f32>(bufs.dry_l[i])), std::abs(static_cast<f32>(bufs.dry_r[i]))) *
                kInvInt16;
            f32 music_gain = 1.0f;
            m_ducker.ProcessFrame(sfx_energy, music_gain);
            bufs.dry_l[i] += static_cast<i32>(std::round(static_cast<f32>(bufs.bgm_l[i]) * music_gain));
            bufs.dry_r[i] += static_cast<i32>(std::round(static_cast<f32>(bufs.bgm_r[i]) * music_gain));
        }
    }
    FinishChunkStudioFloat32(bufs, out_chunk, chunk, any_reverb);
}

void SPUSynth::RenderStereoI16Drained(i16* out_interleaved, u32 frames) noexcept {
    if (out_interleaved == nullptr || frames == 0u) return;
    if (IsFullyIdle()) {
        std::fill_n(out_interleaved, static_cast<usize>(frames) * 2u, static_cast<i16>(0));
        AdvanceIdleFrames(frames);
        return;
    }

    constexpr usize kSimdAlign = 32u;
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> dry_l;
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> dry_r;
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> bgm_l;
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> bgm_r;
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> rev_acc_l;
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> rev_acc_r;

    const bool studio_mode = (m_mix_quality == AudioMixQuality::StudioFloat32);
    const bool ducking_on = studio_mode && PrepareStudioDuckingRt();
    const ChunkMixBuffers bufs{dry_l.data(),
                               dry_r.data(),
                               rev_acc_l.data(),
                               rev_acc_r.data(),
                               ducking_on ? bgm_l.data() : nullptr,
                               ducking_on ? bgm_r.data() : nullptr};

    u32 offset = 0u;
    while (offset < frames) {
        const u32 max_chunk =
            static_cast<u32>(std::min<usize>(kRenderChunkFrames, static_cast<usize>(frames - offset)));
        const u32 chunk = AdvanceSequencerChunk(max_chunk);
        PumpXaSectorsRt();
        std::fill_n(bufs.dry_l, chunk, 0);
        std::fill_n(bufs.dry_r, chunk, 0);
        std::fill_n(bufs.rev_l, chunk, 0);
        std::fill_n(bufs.rev_r, chunk, 0);
        if (ducking_on) {
            std::fill_n(bufs.bgm_l, chunk, 0);
            std::fill_n(bufs.bgm_r, chunk, 0);
        }

        bool any_reverb = false;
        MixActiveVoicesChunk(bufs, chunk, any_reverb);
        MixXaChunkRt(bufs, chunk);

        i16* const out_chunk = out_interleaved + static_cast<usize>(offset) * 2u;
        if (studio_mode) {
            ApplyStudioFloat32Mastering(bufs, out_chunk, chunk, any_reverb);
        } else {
            FinishChunkReverb(bufs.dry_l, bufs.dry_r, bufs.rev_l, bufs.rev_r, out_chunk, chunk, any_reverb);
        }
        offset += chunk;
    }
}

void SPUSynth::RenderStereoI16Reference(i16* out_interleaved, u32 frames) noexcept {
    DrainCommandsRt();
    if (out_interleaved == nullptr || frames == 0u) return;

    const i32 main_l = static_cast<i32>(m_hw.main_vol_l);
    const i32 main_r = static_cast<i32>(m_hw.main_vol_r);
    const i32 rev_l = static_cast<i32>(m_hw.rev_vol_l);
    const i32 rev_r = static_cast<i32>(m_hw.rev_vol_r);

    for (u32 f = 0u; f < frames; ++f) {
        StepSequencerFrames(1u);
        PumpXaSectorsRt();
        i32 dry_l = 0;
        i32 dry_r = 0;
        i32 rev_acc_l = 0;
        i32 rev_acc_r = 0;
        for (usize v = 0u; v < m_voices.size(); ++v) {
            Voice& voice = m_voices[v];
            if (!voice.active) continue;
            const i16 raw = StepVoiceSample(voice);
            if (!voice.active) {
                PublishVoiceMirrorRt(static_cast<u32>(v));
                continue;
            }
            const i32 env = StepVoiceEnvelope(voice);
            PublishVoiceMirrorRt(static_cast<u32>(v));
            const i16 samp = static_cast<i16>((static_cast<i32>(raw) * env) >> kEnvShift15);
            const i32 vl = (static_cast<i32>(samp) * static_cast<i32>(voice.vol_left)) >> kVolShift14;
            const i32 vr = (static_cast<i32>(samp) * static_cast<i32>(voice.vol_right)) >> kVolShift14;
            dry_l += vl;
            dry_r += vr;
            if (v < m_voice_eon.size() && m_voice_eon[v] != 0u) {
                rev_acc_l += vl;
                rev_acc_r += vr;
            }
        }
        const i16 rev_in_l = Clamp16(rev_acc_l >> 1);
        const i16 rev_in_r = Clamp16(rev_acc_r >> 1);
        i32 rev_out_l = 0;
        i32 rev_out_r = 0;
        ProcessHardwareReverbBlockReference(&rev_in_l, &rev_in_r, &rev_out_l, &rev_out_r, 1u);
        const i32 wet_l = (rev_out_l * rev_l) >> kVolShift14;
        const i32 wet_r = (rev_out_r * rev_r) >> kVolShift14;
        const i32 mix_l = Clamp16((dry_l + wet_l) >> 1);
        const i32 mix_r = Clamp16((dry_r + wet_r) >> 1);
        out_interleaved[static_cast<usize>(f) * 2u] = Clamp16((mix_l * main_l) >> kEnvShift15);
        out_interleaved[static_cast<usize>(f) * 2u + 1u] = Clamp16((mix_r * main_r) >> kEnvShift15);
    }
}

} // namespace bof3::audio
