// [bof3:spu-synth] PS1 SPU voice engine, SampleBank, and stereo mixer.
#include <bof3/render/audio/spu_synth.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <new>
#include <thread>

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
constexpr u32 kEonMask24 = 0x00FFFFFFu;
constexpr f32 kInvInt16F = 1.0f / 32768.0f;
constexpr usize kRenderChunkFrames = 512u;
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
constexpr u32 kGuaranteedKeyOffBits = 64u;
constexpr u32 kMaxBulkScanBlocks = 64u;
constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return ::core::ClampTo<i16>(value, kI16Min, kI16Max);
}

[[nodiscard]] u8 PeekBlockFlags(ByteSpan ram, u32 byte_addr) noexcept {
    const usize idx = static_cast<usize>(byte_addr) + 1u;
    return idx < ram.size() ? static_cast<u8>(ram[idx]) : static_cast<u8>(0u);
}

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

void SPUSynth::DeleteSampleBank(void* ptr) noexcept {
    delete static_cast<SampleBank*>(ptr);
}

void SPUSynth::DeleteVoicePool(void* ptr) noexcept {
    delete static_cast<VoicePoolPayload*>(ptr);
}

void SPUSynth::DeleteReverbDelay(void* ptr) noexcept {
    delete static_cast<ReverbDelayPayload*>(ptr);
}

void SPUSynth::DeleteSepTrack(void* ptr) noexcept {
    delete static_cast<SepTrackPayload*>(ptr);
}

void SPUSynth::ReclaimRetiredResources() noexcept {
    RetiredResource item{};
    while (m_reclaim_ring.Pop(item)) {
        if (item.ptr != nullptr && item.deleter != nullptr) {
            item.deleter(item.ptr);
        }
        if (m_in_flight_reclaims > 0u) --m_in_flight_reclaims;
    }
}

void SPUSynth::RetireResourceRt(void* ptr, ReclaimDeleterFn deleter) noexcept {
    (void)m_reclaim_ring.Push(RetiredResource{ptr, deleter});
}

bool SPUSynth::PushCommand(const SpuCommand& cmd) noexcept {
    ReclaimRetiredResources();
    if (m_cmd_ring.Push(cmd)) return true;
    m_dropped_commands.fetch_add(1u, std::memory_order_relaxed);
    return false;
}

bool SPUSynth::PushAllocatingCommand(const SpuCommand& cmd) noexcept {
    ReclaimRetiredResources();
    if (m_in_flight_reclaims >= kSpuMaxInFlightReclaims || !m_cmd_ring.Push(cmd)) {
        if (cmd.payload != nullptr && cmd.deleter != nullptr) cmd.deleter(cmd.payload);
        m_dropped_commands.fetch_add(1u, std::memory_order_relaxed);
        return false;
    }
    ++m_in_flight_reclaims;
    return true;
}

u64 SPUSynth::SubmitDrainFence() noexcept {
    const u64 seq = m_issued_drain_seq.fetch_add(1u, std::memory_order_relaxed) + 1u;
    m_pending_drain_seq.store(seq, std::memory_order_release);
    SpuCommand cmd{};
    cmd.kind = CmdKind::DrainFence;
    cmd.seq = seq;
    (void)m_cmd_ring.Push(cmd);
    return seq;
}

bool SPUSynth::WaitForDrain(u32 timeout_ms) noexcept {
    constexpr u32 kInitialYieldSpins = 64u;
    const u64 seq = SubmitDrainFence();
    for (u32 spin = 0u; spin < kInitialYieldSpins && !IsDrainAcknowledged(seq); ++spin) {
        ReclaimRetiredResources();
        std::this_thread::yield();
    }
    for (u32 elapsed_ms = 0u; elapsed_ms < timeout_ms && !IsDrainAcknowledged(seq); ++elapsed_ms) {
        ReclaimRetiredResources();
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    ReclaimRetiredResources();
    return IsDrainAcknowledged(seq);
}

void SPUSynth::PublishVoiceMirrorRt(u32 voice) noexcept {
    if (voice >= kSpuVoiceMirrorCapacity || voice >= m_voices.size()) return;
    m_voice_active_mirror[voice].store(m_voices[voice].active ? 1u : 0u, std::memory_order_relaxed);
    m_voice_env_mirror[voice].store(m_voices[voice].env_vol, std::memory_order_relaxed);
}

void SPUSynth::StopAllVoicesUnlocked() noexcept {
    for (usize i = 0u; i < m_voices.size(); ++i) {
        m_voices[i] = Voice{};
        if (i < kSpuVoiceMirrorCapacity) {
            m_voice_active_mirror[i].store(0u, std::memory_order_relaxed);
            m_voice_env_mirror[i].store(0, std::memory_order_relaxed);
        }
    }
}

void SPUSynth::ResetUnlocked() noexcept {
    if (m_rt_sample_bank != nullptr) m_rt_sample_bank->Reset();
    StopAllVoicesUnlocked();
    std::ranges::fill(m_voice_eon, static_cast<u8>(0u));
    m_hw = SpuHardwareSnapshot{};
    m_rev.ClearState();
    m_seq.playing = false;
    m_seq_playing_atomic.store(false, std::memory_order_release);
    m_seq.cursor = 0u;
    m_seq.pending_delta_ticks = 0u;
    m_seq.tick_accum = 0.0;
    m_seq.running_status = 0u;
    m_seq.chan_program.fill(0u);
    m_seq.chan_vol.fill(kDefaultChanVol);
    m_seq.chan_pan.fill(kDefaultChanPan);
    m_seq.chan_reverb.fill(false);
    m_seq.voice_for_note.fill(-1);
    ClearXaStreamUnlocked();
    m_cb_resample_pos = 0.0;
    m_cb_seeded = false;
    ResetStudioHd();
}

void SPUSynth::Reset() noexcept {
    m_producer_sample_bank.Reset();
    m_eon_mask_atomic.store(0u, std::memory_order_release);
    m_seq_playing_atomic.store(false, std::memory_order_release);
    for (usize i = 0u; i < kSpuVoiceMirrorCapacity; ++i) {
        m_voice_active_mirror[i].store(0u, std::memory_order_relaxed);
        m_voice_env_mirror[i].store(0, std::memory_order_relaxed);
    }
    SpuCommand cmd{};
    cmd.kind = CmdKind::Reset;
    if (!PushCommand(cmd)) {
        m_guaranteed_reset.store(true, std::memory_order_release);
    }
}

void SPUSynth::UploadRam(u32 byte_addr, ByteSpan data) {
    if (data.empty()) return;
    m_producer_sample_bank.Upload(byte_addr, data);
    auto* snapshot = new (std::nothrow) SampleBank(m_producer_sample_bank);
    if (snapshot == nullptr) {
        m_dropped_commands.fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    SpuCommand cmd{};
    cmd.kind = CmdKind::SwapSampleBank;
    cmd.payload = snapshot;
    cmd.deleter = &SPUSynth::DeleteSampleBank;
    (void)PushAllocatingCommand(cmd);
}

u32 SPUSynth::AddSample(ByteSpan adpcm_bytes) {
    const u32 addr = m_producer_sample_bank.AddSample(adpcm_bytes);
    if (adpcm_bytes.empty()) return addr;
    auto* snapshot = new (std::nothrow) SampleBank(m_producer_sample_bank);
    if (snapshot == nullptr) {
        m_dropped_commands.fetch_add(1u, std::memory_order_relaxed);
        return addr;
    }
    SpuCommand cmd{};
    cmd.kind = CmdKind::SwapSampleBank;
    cmd.payload = snapshot;
    cmd.deleter = &SPUSynth::DeleteSampleBank;
    (void)PushAllocatingCommand(cmd);
    return addr;
}

ByteSpan SPUSynth::Ram() const noexcept {
    return m_producer_sample_bank.Bytes();
}

void SPUSynth::ReserveVoices(usize count) {
    const usize target = std::max(count, kSpuVoiceCount);
    if (target <= m_producer_voice_count) return;
    auto* payload = new (std::nothrow) VoicePoolPayload{};
    if (payload == nullptr) {
        m_dropped_commands.fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    payload->voices.resize(target);
    payload->eon.resize(target, 0u);
    m_producer_voice_count = target;
    SpuCommand cmd{};
    cmd.kind = CmdKind::ResizeVoices;
    cmd.payload = payload;
    cmd.deleter = &SPUSynth::DeleteVoicePool;
    (void)PushAllocatingCommand(cmd);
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
    PublishVoiceMirrorRt(voice);
}

void SPUSynth::KeyOn(u32 voice, const VoiceParams& params) noexcept {
    if (voice < m_producer_voice_count && voice < kSpuVoiceMirrorCapacity) {
        m_voice_active_mirror[voice].store(1u, std::memory_order_relaxed);
    }
    SpuCommand cmd{};
    cmd.kind = CmdKind::KeyOn;
    cmd.voice = voice;
    cmd.voice_params = params;
    (void)PushCommand(cmd);
}

void SPUSynth::KeyOffUnlocked(u32 voice) noexcept {
    if (voice >= m_voices.size()) return;
    m_voices[voice].key_off = true;
}

void SPUSynth::KeyOff(u32 voice) noexcept {
    SpuCommand cmd{};
    cmd.kind = CmdKind::KeyOff;
    cmd.voice = voice;
    if (PushCommand(cmd)) return;
    if (voice < kGuaranteedKeyOffBits) {
        m_guaranteed_keyoff_mask.fetch_or(u64{1u} << voice, std::memory_order_release);
    } else {
        m_guaranteed_stop_all.store(true, std::memory_order_release);
    }
}

void SPUSynth::StopAllVoices() noexcept {
    for (usize i = 0u; i < kSpuVoiceMirrorCapacity; ++i) {
        m_voice_active_mirror[i].store(0u, std::memory_order_relaxed);
    }
    SpuCommand cmd{};
    cmd.kind = CmdKind::StopAllVoices;
    if (!PushCommand(cmd)) {
        m_guaranteed_stop_all.store(true, std::memory_order_release);
    }
}

void SPUSynth::SetVoiceVolume(u32 voice, i16 vol_left, i16 vol_right) noexcept {
    SpuCommand cmd{};
    cmd.kind = CmdKind::SetVoiceVolume;
    cmd.voice = voice;
    cmd.arg_a = static_cast<u32>(static_cast<u16>(vol_left));
    cmd.arg_b = static_cast<u32>(static_cast<u16>(vol_right));
    (void)PushCommand(cmd);
}

void SPUSynth::SetVoicePitch(u32 voice, u16 pitch) noexcept {
    SpuCommand cmd{};
    cmd.kind = CmdKind::SetVoicePitch;
    cmd.voice = voice;
    cmd.arg_a = static_cast<u32>(pitch);
    (void)PushCommand(cmd);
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
    if (voice < kSpuVoiceCount) {
        if (enabled) {
            m_eon_mask_atomic.fetch_or(1u << voice, std::memory_order_release);
        } else {
            m_eon_mask_atomic.fetch_and(~(1u << voice), std::memory_order_release);
        }
    }
    SpuCommand cmd{};
    cmd.kind = CmdKind::SetVoiceReverb;
    cmd.voice = voice;
    cmd.flag = enabled;
    (void)PushCommand(cmd);
}

bool SPUSynth::IsVoiceActive(u32 voice) const noexcept {
    if (voice >= m_producer_voice_count || voice >= kSpuVoiceMirrorCapacity) return false;
    return m_voice_active_mirror[voice].load(std::memory_order_relaxed) != 0u;
}

i32 SPUSynth::VoiceEnvelopeLevel(u32 voice) const noexcept {
    if (voice >= m_producer_voice_count || voice >= kSpuVoiceMirrorCapacity) return 0;
    return m_voice_env_mirror[voice].load(std::memory_order_relaxed);
}

VoiceDebugState SPUSynth::VoiceStateSnapshot(u32 voice) noexcept {
    DrainCommandsRt();
    VoiceDebugState st{};
    if (voice >= m_voices.size()) return st;
    const Voice& v = m_voices[voice];
    st.active = v.active;
    st.cur_addr = v.cur_addr;
    st.loop_addr = v.loop_addr;
    st.hist1 = v.hist1;
    st.hist2 = v.hist2;
    for (u32 k = 0u; k < kGaussWinSize; ++k) {
        st.gauss_taps[k] = v.gauss_win[(v.gauss_pos + k) & kGaussWinMask];
    }
    st.block_flags = v.block_flags;
    st.sample_idx = v.sample_idx;
    st.needs_decode = v.needs_decode;
    st.pitch_pos = v.pitch_pos;
    st.pitch = v.pitch;
    st.env_vol = v.env_vol;
    st.env_counter = v.env_counter;
    st.env_stage = v.env_stage;
    st.key_off = v.key_off;
    return st;
}

void SPUSynth::SetMainVolume(i16 left, i16 right) noexcept {
    SpuCommand cmd{};
    cmd.kind = CmdKind::SetMainVolume;
    cmd.arg_a = static_cast<u32>(static_cast<u16>(left));
    cmd.arg_b = static_cast<u32>(static_cast<u16>(right));
    (void)PushCommand(cmd);
}

void SPUSynth::SetReverbVolume(i16 left, i16 right) noexcept {
    SpuCommand cmd{};
    cmd.kind = CmdKind::SetReverbVolume;
    cmd.arg_a = static_cast<u32>(static_cast<u16>(left));
    cmd.arg_b = static_cast<u32>(static_cast<u16>(right));
    (void)PushCommand(cmd);
}

void SPUSynth::SetEonMask(u32 mask_24bit) noexcept {
    const u32 masked = mask_24bit & kEonMask24;
    m_eon_mask_atomic.store(masked, std::memory_order_release);
    SpuCommand cmd{};
    cmd.kind = CmdKind::SetEonMask;
    cmd.arg_a = masked;
    (void)PushCommand(cmd);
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
    SpuCommand cmd{};
    cmd.kind = CmdKind::SetReverbRegisters;
    cmd.reverb_regs = regs;
    (void)PushCommand(cmd);
}

void SPUSynth::SetReverbMasterEnable(bool enabled) noexcept {
    SpuCommand cmd{};
    cmd.kind = CmdKind::SetReverbMasterEnable;
    cmd.flag = enabled;
    (void)PushCommand(cmd);
}

bool SPUSynth::ApplyResourceCommandRt(const SpuCommand& cmd) noexcept {
    switch (cmd.kind) {
    case CmdKind::Reset:
        ResetUnlocked();
        return true;
    case CmdKind::SwapSampleBank: {
        auto* next_bank = static_cast<SampleBank*>(cmd.payload);
        SampleBank* prev_bank = m_rt_sample_bank;
        m_rt_sample_bank = next_bank;
        RetireResourceRt(prev_bank, cmd.deleter);
        return true;
    }
    case CmdKind::ResizeVoices: {
        auto* next_pool = static_cast<VoicePoolPayload*>(cmd.payload);
        if (next_pool != nullptr && next_pool->voices.size() > m_voices.size()) {
            std::ranges::copy(m_voices, next_pool->voices.begin());
            std::ranges::copy(m_voice_eon, next_pool->eon.begin());
            m_voices.swap(next_pool->voices);
            m_voice_eon.swap(next_pool->eon);
        }
        RetireResourceRt(next_pool, cmd.deleter);
        return true;
    }
    case CmdKind::ResizeReverbDelay: {
        auto* next_delay = static_cast<ReverbDelayPayload*>(cmd.payload);
        if (next_delay != nullptr && next_delay->delay_buf.size() > m_rev.delay_buf.size()) {
            std::ranges::copy(m_rev.delay_buf, next_delay->delay_buf.begin());
            m_rev.delay_buf.swap(next_delay->delay_buf);
        }
        RetireResourceRt(next_delay, cmd.deleter);
        return true;
    }
    case CmdKind::SetReverbQuality: {
        m_reverb_quality = static_cast<ReverbQuality>(cmd.arg_a);
        if (cmd.payload != nullptr) {
            auto* hd = static_cast<extras::StudioHdReverb*>(cmd.payload);
            if (!m_studio_hd) {
                m_studio_hd.reset(hd);
                RetireResourceRt(nullptr, nullptr);
            } else {
                RetireResourceRt(hd, cmd.deleter);
            }
        }
        return true;
    }
    case CmdKind::LoadSepTrack: {
        auto* next_track = static_cast<SepTrackPayload*>(cmd.payload);
        if (next_track != nullptr) {
            m_seq.score.swap(next_track->score);
            m_seq.bank = next_track->bank;
            m_seq.tpq = next_track->tpq;
            m_seq.us_per_quarter = next_track->us_per_quarter;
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
            m_seq_playing_atomic.store(false, std::memory_order_release);
        }
        RetireResourceRt(next_track, cmd.deleter);
        return true;
    }
    default:
        return false;
    }
}

bool SPUSynth::ApplyVoiceCommandRt(const SpuCommand& cmd) noexcept {
    switch (cmd.kind) {
    case CmdKind::KeyOn:
        KeyOnUnlocked(cmd.voice, cmd.voice_params);
        return true;
    case CmdKind::KeyOff:
        KeyOffUnlocked(cmd.voice);
        return true;
    case CmdKind::StopAllVoices:
        StopAllVoicesUnlocked();
        return true;
    case CmdKind::SetVoiceVolume:
        if (cmd.voice < m_voices.size()) {
            m_voices[cmd.voice].vol_left = static_cast<i16>(static_cast<u16>(cmd.arg_a));
            m_voices[cmd.voice].vol_right = static_cast<i16>(static_cast<u16>(cmd.arg_b));
        }
        return true;
    case CmdKind::SetVoicePitch:
        if (cmd.voice < m_voices.size()) m_voices[cmd.voice].pitch = static_cast<u16>(cmd.arg_a);
        return true;
    case CmdKind::SetVoiceReverb:
        SetVoiceReverbUnlocked(cmd.voice, cmd.flag);
        return true;
    default:
        return false;
    }
}

void SPUSynth::ApplyMixerCommandRt(const SpuCommand& cmd) noexcept {
    constexpr u32 kMaxVlqBytes = 4u;
    constexpr u32 kVlqShiftBits = 7u;
    constexpr u8 kVlqDataMask = 0x7Fu;
    constexpr u8 kVlqContinueBit = 0x80u;
    switch (cmd.kind) {
    case CmdKind::SetMainVolume:
        m_hw.main_vol_l = static_cast<i16>(static_cast<u16>(cmd.arg_a));
        m_hw.main_vol_r = static_cast<i16>(static_cast<u16>(cmd.arg_b));
        break;
    case CmdKind::SetReverbVolume:
        m_hw.rev_vol_l = static_cast<i16>(static_cast<u16>(cmd.arg_a));
        m_hw.rev_vol_r = static_cast<i16>(static_cast<u16>(cmd.arg_b));
        break;
    case CmdKind::SetEonMask: {
        m_hw.eon_mask = cmd.arg_a & kEonMask24;
        const usize n = std::min(kSpuVoiceCount, m_voice_eon.size());
        for (usize i = 0u; i < n; ++i) m_voice_eon[i] = ((m_hw.eon_mask & (1u << i)) != 0u) ? 1u : 0u;
        break;
    }
    case CmdKind::SetReverbRegisters:
        SetReverbRegistersUnlocked(cmd.reverb_regs);
        break;
    case CmdKind::SetReverbMasterEnable:
        m_hw.reverb_master_enable = cmd.flag;
        break;
    case CmdKind::StartSequencer:
        if (!m_seq.score.empty()) {
            m_seq.cursor = 0u;
            m_seq.tick_accum = 0.0;
            m_seq.running_status = 0u;
            m_seq.loop = cmd.flag;
            m_seq.playing = true;
            u32 delta = 0u;
            for (u32 i = 0u; i < kMaxVlqBytes && m_seq.cursor < m_seq.score.size(); ++i) {
                const u8 b = m_seq.score[m_seq.cursor++];
                delta = (delta << kVlqShiftBits) | static_cast<u32>(b & kVlqDataMask);
                if ((b & kVlqContinueBit) == 0u) break;
            }
            m_seq.pending_delta_ticks = delta;
            m_seq_playing_atomic.store(true, std::memory_order_release);
        }
        break;
    case CmdKind::StopSequencer:
        m_seq.playing = false;
        m_seq_playing_atomic.store(false, std::memory_order_release);
        break;
    case CmdKind::ClearXaStream:
        ClearXaStreamUnlocked();
        break;
    case CmdKind::SetXaVolume:
        m_xa.vol_left = static_cast<i16>(static_cast<u16>(cmd.arg_a));
        m_xa.vol_right = static_cast<i16>(static_cast<u16>(cmd.arg_b));
        break;
    case CmdKind::DrainFence:
        if (cmd.seq > m_acked_drain_seq.load(std::memory_order_relaxed)) {
            m_acked_drain_seq.store(cmd.seq, std::memory_order_release);
        }
        break;
    default:
        break;
    }
}

void SPUSynth::ApplyGuaranteedStopsRt() noexcept {
    if (m_guaranteed_reset.exchange(false, std::memory_order_acq_rel)) ResetUnlocked();
    if (m_guaranteed_stop_all.exchange(false, std::memory_order_acq_rel)) StopAllVoicesUnlocked();
    u64 keyoff_mask = m_guaranteed_keyoff_mask.exchange(0u, std::memory_order_acq_rel);
    while (keyoff_mask != 0u) {
        const u32 voice = static_cast<u32>(std::countr_zero(keyoff_mask));
        KeyOffUnlocked(voice);
        keyoff_mask &= (keyoff_mask - 1u);
    }
    if (m_guaranteed_stop_seq.exchange(false, std::memory_order_acq_rel)) {
        m_seq.playing = false;
        m_seq_playing_atomic.store(false, std::memory_order_release);
    }
    if (m_guaranteed_clear_xa.exchange(false, std::memory_order_acq_rel)) ClearXaStreamUnlocked();
}

void SPUSynth::DrainCommandsRt() noexcept {
    SpuCommand cmd{};
    while (m_cmd_ring.Pop(cmd)) {
        if (!ApplyResourceCommandRt(cmd) && !ApplyVoiceCommandRt(cmd)) {
            ApplyMixerCommandRt(cmd);
        }
    }
    ApplyGuaranteedStopsRt();
    const u64 target_drain = m_pending_drain_seq.load(std::memory_order_acquire);
    if (target_drain > m_acked_drain_seq.load(std::memory_order_relaxed)) {
        m_acked_drain_seq.store(target_drain, std::memory_order_release);
    }
}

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

bool SPUSynth::IsFullyIdle() const noexcept {
    if (m_seq.playing || m_rev.dirty) return false;
    if (m_xa.pcm_count != 0u || !m_xa.sector_ring.empty()) return false;
    return std::ranges::all_of(m_voices, [](const Voice& v) noexcept { return !v.active; });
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

void SPUSynth::MixActiveVoicesChunk(i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r, u32 chunk,
                                    bool& any_reverb) noexcept {
    constexpr usize kSimdAlign = 32u;
    constexpr u32 kGaussLastTap = 3u;
    constexpr u32 kPitchIntShift = 16u;
    constexpr u32 kPitchFracMask = kSposUnit - 1u;
    constexpr usize kChunkPcmMargin = 16u;
    constexpr usize kMaxChunkPcm = (kRenderChunkFrames * kGaussWinSize) + kChunkPcmMargin;
    alignas(kSimdAlign) std::array<i16, kMaxChunkPcm> pcm_buf;
    alignas(kSimdAlign) std::array<i16, kRenderChunkFrames> env_buf;

    const SpuMixVoiceBlockFn mix_fn = ActiveSpuMixVoiceFn();
    const i16* const gauss = SpuGaussTableData();
    const usize voice_count = m_voices.size();
    for (usize v = 0u; v < voice_count; ++v) {
        Voice& voice = m_voices[v];
        if (!voice.active) continue;
        const bool eon = (v < m_voice_eon.size()) && (m_voice_eon[v] != 0u);
        if (eon) any_reverb = true;
        const u32 pitch_step = std::min<u32>(voice.pitch, kPitchMax) << kPitchShift;
        const SustainParams sp = MakeSustainParams(voice.adsr2);

        pcm_buf[0] = voice.gauss_win[voice.gauss_pos & kGaussWinMask];
        pcm_buf[1] = voice.gauss_win[(voice.gauss_pos + 1u) & kGaussWinMask];
        pcm_buf[2] = voice.gauss_win[(voice.gauss_pos + 2u) & kGaussWinMask];
        pcm_buf[kGaussLastTap] = voice.gauss_win[(voice.gauss_pos + kGaussLastTap) & kGaussWinMask];
        u32 pcm_count = kGaussWinSize;

        u32 start_pos = voice.pitch_pos;
        u32 cur_pos = voice.pitch_pos;
        u32 active_frames = 0u;
        i32 env = voice.env_vol;
        u32 env_ctr = voice.env_counter;

        const bool non_releasing =
            !voice.key_off && voice.env_stage != AdsrStage::Release && voice.env_stage != AdsrStage::Off;
        const u32 last_start_pos = cur_pos + (pitch_step * (chunk - 1u));
        const u32 exact_adv = last_start_pos >> kPitchIntShift;
        if (non_releasing && CanBulkPullWithoutEnd(*m_rt_sample_bank, voice, exact_adv)) {
            if (exact_adv > 0u) PullVoiceSamplesBulk(*m_rt_sample_bank, voice, pcm_buf.data(), pcm_count, exact_adv);
            cur_pos = (last_start_pos & kPitchFracMask) + pitch_step;
            active_frames = chunk;
            if (voice.env_stage == AdsrStage::Sustain) {
                FillSustainEnvChunk(env, env_ctr, sp, env_buf.data(), chunk);
            } else {
                for (u32 i = 0u; i < chunk; ++i) env_buf[i] = static_cast<i16>(StepVoiceEnvelope(voice));
                env = voice.env_vol;
                env_ctr = voice.env_counter;
            }
        } else {
            active_frames = StepVoiceChunkFallback(voice, chunk, pitch_step, pcm_buf.data(), pcm_count, env_buf.data(),
                                                   start_pos, cur_pos, env, env_ctr);
        }
        SyncGaussWindowFromPcm(voice, pcm_buf.data(), pcm_count);
        voice.pitch_pos = cur_pos;
        voice.env_vol = env;
        voice.env_counter = env_ctr;
        PublishVoiceMirrorRt(static_cast<u32>(v));

        if (active_frames > 0u) {
            const SpuVoiceMixBlockParams mix_p{pcm_buf.data(),
                                               env_buf.data(),
                                               start_pos,
                                               pitch_step,
                                               active_frames,
                                               static_cast<i32>(voice.vol_left),
                                               static_cast<i32>(voice.vol_right),
                                               eon};
            mix_fn(mix_p, gauss, dry_l, dry_r, rev_l, rev_r);
        }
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
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> rev_acc_l;
    alignas(kSimdAlign) std::array<i32, kRenderChunkFrames> rev_acc_r;

    u32 offset = 0u;
    while (offset < frames) {
        const u32 max_chunk =
            static_cast<u32>(std::min<usize>(kRenderChunkFrames, static_cast<usize>(frames - offset)));
        const u32 chunk = AdvanceSequencerChunk(max_chunk);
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

void SPUSynth::RenderStereoI16(i16* out_interleaved, u32 frames) noexcept {
    DrainCommandsRt();
    RenderStereoI16Drained(out_interleaved, frames);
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

void SPUSynth::RenderStereoF32Drained(f32* out_interleaved, u32 frames) noexcept {
    if (out_interleaved == nullptr || frames == 0u) return;
    if (IsFullyIdle()) {
        std::fill_n(out_interleaved, static_cast<usize>(frames) * 2u, 0.0f);
        AdvanceIdleFrames(frames);
        return;
    }
    constexpr usize kSimdAlign = 32u;
    alignas(kSimdAlign) std::array<i16, kRenderChunkFrames * 2u> tmp;
    u32 offset = 0u;
    while (offset < frames) {
        const u32 chunk = static_cast<u32>(std::min<usize>(kRenderChunkFrames, static_cast<usize>(frames - offset)));
        RenderStereoI16Drained(tmp.data(), chunk);
        const usize samples = static_cast<usize>(chunk) * 2u;
        SpuConvertI16ToF32Simd(tmp.data(), out_interleaved + static_cast<usize>(offset) * 2u, samples);
        offset += chunk;
    }
}

void SPUSynth::RenderStereoF32(f32* out_interleaved, u32 frames) noexcept {
    DrainCommandsRt();
    RenderStereoF32Drained(out_interleaved, frames);
}

void SPUSynth::ResampleStereoBlockRt(f32* out_interleaved, u32 frames, f64 step) noexcept {
    constexpr usize kSimdAlign = 32u;
    constexpr usize kSrcBufFrames = kRenderChunkFrames + 2u;
    constexpr usize kCurrRightIdx = 3u;
    constexpr usize kSeedSampleCount = 4u;
    alignas(kSimdAlign) std::array<i16, kSrcBufFrames * 2u> src_buf;
    if (!m_cb_seeded) {
        RenderStereoI16Drained(src_buf.data(), 2u);
        m_cb_prev_l = src_buf[0];
        m_cb_prev_r = src_buf[1];
        m_cb_curr_l = src_buf[2];
        m_cb_curr_r = src_buf[kCurrRightIdx];
        m_cb_seeded = true;
    }

    u32 out_done = 0u;
    while (out_done < frames) {
        const u32 out_rem = frames - out_done;
        f64 sim_pos = m_cb_resample_pos;
        u32 pull = 0u;
        u32 chunk_out = 0u;
        while (chunk_out < out_rem) {
            u32 adv = 0u;
            f64 p = sim_pos;
            while (p >= 1.0) {
                ++adv;
                p -= 1.0;
            }
            if (pull + adv > static_cast<u32>(kRenderChunkFrames)) break;
            pull += adv;
            sim_pos = p + step;
            ++chunk_out;
        }
        if (chunk_out == 0u) {
            // Extreme downsample ratio (>512x): fall back to single-output step.
            while (m_cb_resample_pos >= 1.0) {
                m_cb_prev_l = m_cb_curr_l;
                m_cb_prev_r = m_cb_curr_r;
                RenderStereoI16Drained(src_buf.data(), 1u);
                m_cb_curr_l = src_buf[0];
                m_cb_curr_r = src_buf[1];
                m_cb_resample_pos -= 1.0;
            }
            chunk_out = 1u;
            pull = 0u;
        }

        src_buf[0] = m_cb_prev_l;
        src_buf[1] = m_cb_prev_r;
        src_buf[2] = m_cb_curr_l;
        src_buf[kCurrRightIdx] = m_cb_curr_r;
        if (pull > 0u) {
            RenderStereoI16Drained(src_buf.data() + kSeedSampleCount, pull);
        }
        const usize src_len = static_cast<usize>(pull) + 2u;
        usize src_idx = 0u;
        SpuResampleStereoLinearSimd(src_buf.data(), src_len, out_interleaved + static_cast<usize>(out_done) * 2u,
                                    chunk_out, step, m_cb_resample_pos, src_idx);
        m_cb_prev_l = src_buf[src_idx * 2u];
        m_cb_prev_r = src_buf[src_idx * 2u + 1u];
        m_cb_curr_l = src_buf[(src_idx + 1u) * 2u];
        m_cb_curr_r = src_buf[(src_idx + 1u) * 2u + 1u];
        out_done += chunk_out;
    }
}

void SPUSynth::SynthRenderCallback(void* userdata, f32* out_interleaved, u32 frames, u32 channels,
                                   u32 sample_rate) noexcept {
    auto* self = static_cast<SPUSynth*>(userdata);
    if (self == nullptr || out_interleaved == nullptr || frames == 0u || channels != 2u) return;

    // Lock-free SPSC drain: zero spinlocks, zero RT allocations, zero dropout silence on upload.
    self->DrainCommandsRt();

    if (sample_rate == kSpuSampleRateHz || sample_rate == 0u) {
        self->RenderStereoF32Drained(out_interleaved, frames);
        return;
    }

    const f64 step = static_cast<f64>(kSpuSampleRateHz) / static_cast<f64>(sample_rate);
    const bool idle_zero = self->IsFullyIdle() && self->m_cb_prev_l == 0 && self->m_cb_prev_r == 0 &&
                           self->m_cb_curr_l == 0 && self->m_cb_curr_r == 0;
    if (idle_zero) {
        std::fill_n(out_interleaved, static_cast<usize>(frames) * 2u, 0.0f);
        u32 pulls = self->m_cb_seeded ? 0u : 2u;
        self->m_cb_seeded = true;
        const f64 last_pos = self->m_cb_resample_pos + static_cast<f64>(frames - 1u) * step;
        const u32 whole = static_cast<u32>(last_pos);
        pulls += whole;
        self->m_cb_resample_pos = (last_pos - static_cast<f64>(whole)) + step;
        if (pulls > 0u) self->AdvanceIdleFrames(pulls);
        return;
    }

    self->ResampleStereoBlockRt(out_interleaved, frames, step);
}

AudioSynthNode SPUSynth::AsSynthNode() noexcept {
    return AudioSynthNode{
        ENGINE_AUDIO_SYNTH_ABI_VERSION, static_cast<u32>(sizeof(AudioSynthNode)), "bof3.spu", this,
        &SPUSynth::SynthRenderCallback,
    };
}

} // namespace bof3::audio
