// [bof3:spu-synth] PS1 SPU public control API, RT command drain, resampler, and AudioSynthNode adapter.
#include <bof3/render/audio/spu_synth.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <new>
#include <thread>

namespace bof3::audio {
namespace {

constexpr u32 kSpuRamMask = static_cast<u32>(kSpuRamBytes - 1u);
constexpr u32 kAddrShift = 3u;
constexpr u32 kGaussWinMask = 3u;
constexpr u32 kGaussWinSize = 4u;
constexpr u32 kEonMask24 = 0x00FFFFFFu;
constexpr usize kRenderChunkFrames = 512u;
constexpr u8 kDefaultChanVol = 100u;
constexpr u8 kDefaultChanPan = 64u;
constexpr u32 kGuaranteedKeyOffBits = 64u;

} // namespace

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

void SPUSynth::RenderStereoI16(i16* out_interleaved, u32 frames) noexcept {
    DrainCommandsRt();
    RenderStereoI16Drained(out_interleaved, frames);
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
