// [bof3:spu-synth] PS1 SPU public control API, RT command drain, resampler, and AudioSynthNode adapter.
#include <bof3/extras/studio_hd_reverb.hpp>
#include <bof3/render/audio/spu_synth.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/memory/arena.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstring>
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
constexpr std::array<byte, 4> kSpuSnapshotMagic = {byte{'S'}, byte{'P'}, byte{'U'}, byte{'S'}};
constexpr u32 kSpuSnapshotVersion = 1u;
constexpr usize kMaxSnapshotVoices = 4096u;
constexpr usize kMaxSnapshotScoreBytes = 16u * 1024u * 1024u;
constexpr usize kMaxSnapshotDelaySamples = 4u * 1024u * 1024u;
constexpr usize kStereoFrameBytes = 4u;
constexpr usize kSnapshotReserveOverhead = 16384u;
constexpr u64 kNtscFirstFieldLines = 240u;
constexpr u64 kNtscSteadyFieldLines = 263u;
constexpr u64 kNtscCyclesPerLine = 3413u;
constexpr u64 kNtscMasterClockHz = 53693175u;
constexpr u64 kPalFieldLines = 314u;
constexpr u64 kPalCyclesPerLine = 3406u;
constexpr u64 kPalMasterClockHz = 53203425u;
constexpr f64 kUsPerSec = 1'000'000.0;

void AppendBool(std::vector<byte>& out, bool value) {
    core::AppendLe<u8>(out, value ? 1u : 0u);
}

void AppendI16(std::vector<byte>& out, i16 value) {
    core::AppendLe<u16>(out, static_cast<u16>(value));
}

void AppendI32(std::vector<byte>& out, i32 value) {
    core::AppendLe<u32>(out, static_cast<u32>(value));
}

void AppendF64(std::vector<byte>& out, f64 value) {
    core::AppendLe<u64>(out, std::bit_cast<u64>(value));
}

[[nodiscard]] bool ReadBool(core::ByteReader& r, bool& out) noexcept {
    const auto v = r.Le<u8>();
    if (!v || *v > 1u) return false;
    out = (*v != 0u);
    return true;
}

[[nodiscard]] bool ReadU8(core::ByteReader& r, u8& out) noexcept {
    const auto v = r.Le<u8>();
    if (!v) return false;
    out = *v;
    return true;
}

[[nodiscard]] bool ReadI8(core::ByteReader& r, i8& out) noexcept {
    const auto v = r.Le<u8>();
    if (!v) return false;
    out = static_cast<i8>(*v);
    return true;
}

[[nodiscard]] bool ReadU16(core::ByteReader& r, u16& out) noexcept {
    const auto v = r.Le<u16>();
    if (!v) return false;
    out = *v;
    return true;
}

[[nodiscard]] bool ReadI16(core::ByteReader& r, i16& out) noexcept {
    const auto v = r.Le<u16>();
    if (!v) return false;
    out = static_cast<i16>(*v);
    return true;
}

[[nodiscard]] bool ReadU32(core::ByteReader& r, u32& out) noexcept {
    const auto v = r.Le<u32>();
    if (!v) return false;
    out = *v;
    return true;
}

[[nodiscard]] bool ReadI32(core::ByteReader& r, i32& out) noexcept {
    const auto v = r.Le<u32>();
    if (!v) return false;
    out = static_cast<i32>(*v);
    return true;
}

[[nodiscard]] bool ReadU64(core::ByteReader& r, u64& out) noexcept {
    const auto v = r.Le<u64>();
    if (!v) return false;
    out = *v;
    return true;
}

[[nodiscard]] bool ReadF64(core::ByteReader& r, f64& out) noexcept {
    const auto v = r.Le<u64>();
    if (!v) return false;
    out = std::bit_cast<f64>(*v);
    return true;
}

} // namespace

u32 StepVBlankAudioFrames(AudioClockState& clock) noexcept {
    if (clock.pal) {
        clock.first_field = false;
        const u64 num = u64{kSpuSampleRateHz} * kPalFieldLines * kPalCyclesPerLine + clock.remainder;
        clock.remainder = num % kPalMasterClockHz;
        return static_cast<u32>(num / kPalMasterClockHz);
    }
    const u64 lines = clock.first_field ? kNtscFirstFieldLines : kNtscSteadyFieldLines;
    clock.first_field = false;
    const u64 num = u64{kSpuSampleRateHz} * kNtscCyclesPerLine * lines + clock.remainder;
    clock.remainder = num % kNtscMasterClockHz;
    return static_cast<u32>(num / kNtscMasterClockHz);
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
    m_audio_clock = AudioClockState{};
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
    ResetMasteringDspRt();
}

void SPUSynth::ResetMasteringDspRt() noexcept {
    constexpr f32 kMasterDcBlockHz = 12.0f;
    const f32 sr = static_cast<f32>(kSpuSampleRateHz);
    m_dc_blocker_l.Configure(kMasterDcBlockHz, sr);
    m_dc_blocker_r.Configure(kMasterDcBlockHz, sr);
    m_dc_blocker_l.Reset();
    m_dc_blocker_r.Reset();
    m_limiter.Configure(sr);
    m_limiter.Reset();
    m_ducker.Configure(sr);
    m_ducker.Reset();
    m_limiter_tail_frames = 0u;
    m_rt_ducking_prev = m_sfx_ducking_enabled.load(std::memory_order_acquire);
    m_mastering_dsp_configured = true;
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

void SPUSynth::EnqueueStudioQualityCommand(CmdKind kind, u32 quality_value, bool need_studio_hd) {
    SpuCommand cmd{};
    cmd.kind = kind;
    cmd.arg_a = quality_value;
    if (need_studio_hd && !m_studio_hd_allocated.load(std::memory_order_acquire)) {
        void* raw = core::HeapAlloc(sizeof(extras::StudioHdReverb), alignof(extras::StudioHdReverb));
        if (raw != nullptr) {
            auto* hd = std::construct_at(static_cast<extras::StudioHdReverb*>(raw));
            cmd.payload = hd;
            cmd.deleter = &SPUSynth::DeleteStudioHd;
            if (PushAllocatingCommand(cmd)) {
                m_studio_hd_allocated.store(true, std::memory_order_release);
            }
            return;
        }
    }
    (void)PushCommand(cmd);
}

void SPUSynth::SetMixQuality(AudioMixQuality quality) {
    m_producer_mix_quality = quality;
    EnqueueStudioQualityCommand(CmdKind::SetMixQuality, static_cast<u32>(quality),
                                quality == AudioMixQuality::StudioFloat32);
}

void SPUSynth::SetSfxDuckingEnabled(bool enabled) noexcept {
    m_sfx_ducking_enabled.store(enabled, std::memory_order_release);
}

void SPUSynth::ApplyResizeVoicesRt(void* payload, ReclaimDeleterFn deleter) noexcept {
    auto* next_pool = static_cast<VoicePoolPayload*>(payload);
    if (next_pool != nullptr && next_pool->voices.size() > m_voices.size()) {
        std::ranges::copy(m_voices, next_pool->voices.begin());
        std::ranges::copy(m_voice_eon, next_pool->eon.begin());
        m_voices.swap(next_pool->voices);
        m_voice_eon.swap(next_pool->eon);
    }
    RetireResourceRt(next_pool, deleter);
}

void SPUSynth::ApplyResizeReverbDelayRt(void* payload, ReclaimDeleterFn deleter) noexcept {
    auto* next_delay = static_cast<ReverbDelayPayload*>(payload);
    if (next_delay != nullptr && next_delay->delay_buf.size() > m_rev.delay_buf.size()) {
        std::ranges::copy(m_rev.delay_buf, next_delay->delay_buf.begin());
        m_rev.delay_buf.swap(next_delay->delay_buf);
    }
    RetireResourceRt(next_delay, deleter);
}

void SPUSynth::AdoptStudioHdPayloadRt(void* payload, ReclaimDeleterFn deleter) noexcept {
    if (payload == nullptr) return;
    auto* hd = static_cast<extras::StudioHdReverb*>(payload);
    if (!m_studio_hd) {
        m_studio_hd.reset(hd);
        RetireResourceRt(nullptr, nullptr);
    } else {
        RetireResourceRt(hd, deleter);
    }
}

void SPUSynth::ApplyLoadSepTrackRt(void* payload, ReclaimDeleterFn deleter) noexcept {
    auto* next_track = static_cast<SepTrackPayload*>(payload);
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
    RetireResourceRt(next_track, deleter);
}

bool SPUSynth::ApplyResourceCommandRt(const SpuCommand& cmd) noexcept {
    switch (cmd.kind) {
    case CmdKind::Reset:
        ResetUnlocked();
        return true;
    case CmdKind::SwapSampleBank: {
        SampleBank* prev_bank = m_rt_sample_bank;
        m_rt_sample_bank = static_cast<SampleBank*>(cmd.payload);
        RetireResourceRt(prev_bank, cmd.deleter);
        return true;
    }
    case CmdKind::ResizeVoices:
        ApplyResizeVoicesRt(cmd.payload, cmd.deleter);
        return true;
    case CmdKind::ResizeReverbDelay:
        ApplyResizeReverbDelayRt(cmd.payload, cmd.deleter);
        return true;
    case CmdKind::SetReverbQuality:
        m_reverb_quality = static_cast<ReverbQuality>(cmd.arg_a);
        AdoptStudioHdPayloadRt(cmd.payload, cmd.deleter);
        return true;
    case CmdKind::SetMixQuality:
        m_mix_quality = static_cast<AudioMixQuality>(cmd.arg_a);
        AdoptStudioHdPayloadRt(cmd.payload, cmd.deleter);
        ResetStudioHd();
        ResetMasteringDspRt();
        return true;
    case CmdKind::LoadSepTrack:
        ApplyLoadSepTrackRt(cmd.payload, cmd.deleter);
        return true;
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

u32 SPUSynth::RenderVBlankI16(std::vector<i16>& out) {
    const u32 frames = StepVBlankAudioFrames(m_audio_clock);
    out.resize(static_cast<usize>(frames) * 2u);
    RenderStereoI16(out.data(), frames);
    return frames;
}

bool SPUSynth::SaveFullState(std::vector<byte>& out) {
    DrainCommandsRt();
    PumpXaSectorsRt();

    out.clear();
    out.reserve(m_rev.delay_buf.size() * 2u + m_seq.score.size() + m_xa.pcm_count * kStereoFrameBytes +
                kSnapshotReserveOverhead);

    out.insert(out.end(), kSpuSnapshotMagic.begin(), kSpuSnapshotMagic.end());
    core::AppendLe<u32>(out, kSpuSnapshotVersion);

    // SpuHardwareSnapshot
    core::AppendLe<u32>(out, m_hw.ticks);
    core::AppendLe<u32>(out, m_hw.eon_mask);
    core::AppendLe<u32>(out, m_hw.reverb_cursor);
    core::AppendLe<u16>(out, m_hw.reverb_work_addr);
    AppendBool(out, m_hw.reverb_master_enable);
    AppendI16(out, m_hw.main_vol_l);
    AppendI16(out, m_hw.main_vol_r);
    AppendI16(out, m_hw.rev_vol_l);
    AppendI16(out, m_hw.rev_vol_r);
    for (const u16 reg : m_hw.reverb_regs) core::AppendLe<u16>(out, reg);

    // AudioClockState
    core::AppendLe<u64>(out, m_audio_clock.remainder);
    AppendBool(out, m_audio_clock.pal);
    AppendBool(out, m_audio_clock.first_field);

    // Voices & EON flags
    core::AppendLe<u32>(out, static_cast<u32>(m_voices.size()));
    for (usize i = 0u; i < m_voices.size(); ++i) {
        const Voice& v = m_voices[i];
        AppendBool(out, v.active);
        core::AppendLe<u32>(out, v.cur_addr);
        core::AppendLe<u32>(out, v.loop_addr);
        AppendI16(out, v.hist1);
        AppendI16(out, v.hist2);
        for (const i16 s : v.samples) AppendI16(out, s);
        for (const i16 g : v.gauss_win) AppendI16(out, g);
        core::AppendLe<u8>(out, v.gauss_pos);
        core::AppendLe<u8>(out, v.block_flags);
        core::AppendLe<u8>(out, v.sample_idx);
        AppendBool(out, v.needs_decode);
        core::AppendLe<u32>(out, v.pitch_pos);
        core::AppendLe<u16>(out, v.pitch);
        AppendI16(out, v.vol_left);
        AppendI16(out, v.vol_right);
        core::AppendLe<u16>(out, v.adsr1);
        core::AppendLe<u16>(out, v.adsr2);
        AppendI32(out, v.env_vol);
        core::AppendLe<u32>(out, v.env_counter);
        core::AppendLe<u8>(out, static_cast<u8>(v.env_stage));
        AppendBool(out, v.key_off);
        core::AppendLe<u8>(out, i < m_voice_eon.size() ? m_voice_eon[i] : 0u);
    }

    // SequencerState
    AppendBool(out, m_seq.playing);
    AppendBool(out, m_seq.loop);
    core::AppendLe<u64>(out, static_cast<u64>(m_seq.cursor));
    AppendF64(out, m_seq.tick_accum);
    core::AppendLe<u32>(out, m_seq.pending_delta_ticks);
    core::AppendLe<u16>(out, m_seq.tpq);
    core::AppendLe<u32>(out, m_seq.us_per_quarter);
    const f64 samples_per_tick = (static_cast<f64>(kSpuSampleRateHz) * static_cast<f64>(m_seq.us_per_quarter)) /
                                 (kUsPerSec * static_cast<f64>(std::max<u16>(m_seq.tpq, 1u)));
    AppendF64(out, samples_per_tick);
    core::AppendLe<u8>(out, m_seq.running_status);
    for (const u8 p : m_seq.chan_program) core::AppendLe<u8>(out, p);
    for (const u8 v : m_seq.chan_vol) core::AppendLe<u8>(out, v);
    for (const u8 p : m_seq.chan_pan) core::AppendLe<u8>(out, p);
    for (const bool r : m_seq.chan_reverb) AppendBool(out, r);
    for (const i8 v : m_seq.voice_for_note) core::AppendLe<u8>(out, static_cast<u8>(v));
    for (const SepProgram& prog : m_seq.bank.programs) {
        core::AppendLe<u32>(out, prog.sample_addr);
        core::AppendLe<u32>(out, prog.loop_addr);
        core::AppendLe<u16>(out, prog.adsr1);
        core::AppendLe<u16>(out, prog.adsr2);
        core::AppendLe<u8>(out, prog.base_note);
        core::AppendLe<u8>(out, prog.volume);
        core::AppendLe<u8>(out, prog.pan);
        AppendBool(out, prog.reverb);
        AppendBool(out, prog.valid);
    }
    core::AppendLe<u32>(out, static_cast<u32>(m_seq.score.size()));
    if (!m_seq.score.empty()) {
        const auto score_bytes = std::as_bytes(std::span<const u8>{m_seq.score});
        out.insert(out.end(), score_bytes.begin(), score_bytes.end());
    }

    // XA stream state
    AppendI32(out, m_xa.predictor.prev1[0]);
    AppendI32(out, m_xa.predictor.prev1[1]);
    AppendI32(out, m_xa.predictor.prev2[0]);
    AppendI32(out, m_xa.predictor.prev2[1]);
    for (const i16 s : m_xa.fir_ring_l) AppendI16(out, s);
    for (const i16 s : m_xa.fir_ring_r) AppendI16(out, s);
    core::AppendLe<u8>(out, m_xa.fir_pos);
    core::AppendLe<u8>(out, m_xa.sixstep);
    core::AppendLe<u8>(out, m_xa.gain_ramp);
    core::AppendLe<u8>(out, m_xa.underrun_decay);
    AppendBool(out, m_xa.half_rate);
    AppendBool(out, m_xa.half_rate_hold);
    AppendI16(out, m_xa.hold_l);
    AppendI16(out, m_xa.hold_r);
    AppendI16(out, m_xa.last_out_l);
    AppendI16(out, m_xa.last_out_r);
    AppendBool(out, m_xa.seeded);
    AppendI16(out, m_xa.vol_left);
    AppendI16(out, m_xa.vol_right);
    core::AppendLe<u32>(out, static_cast<u32>(m_xa.pcm_count));
    for (usize i = 0u; i < m_xa.pcm_count; ++i) {
        const usize idx = (m_xa.pcm_read + i) & (kXaPcmRingFrames - 1u);
        AppendI16(out, m_xa.pcm_ring[idx * 2u]);
        AppendI16(out, m_xa.pcm_ring[idx * 2u + 1u]);
    }

    // Reverb state (input/output FIR rings + delay buffer)
    for (const auto& half : m_rev.in_half_l) {
        for (const i16 s : half) AppendI16(out, s);
    }
    for (const auto& half : m_rev.in_half_r) {
        for (const i16 s : half) AppendI16(out, s);
    }
    for (const auto& ring : m_rev.out_ring) {
        for (const i16 s : ring) AppendI16(out, s);
    }
    for (const u32 t : m_rev.out_ticks) core::AppendLe<u32>(out, t);
    core::AppendLe<u32>(out, m_rev.silent_frames);
    AppendBool(out, m_rev.dirty);
    core::AppendLe<u32>(out, static_cast<u32>(m_rev.delay_buf.size()));
    for (const i16 s : m_rev.delay_buf) AppendI16(out, s);

    // Host callback resampler state
    AppendF64(out, m_cb_resample_pos);
    AppendI16(out, m_cb_prev_l);
    AppendI16(out, m_cb_prev_r);
    AppendI16(out, m_cb_curr_l);
    AppendI16(out, m_cb_curr_r);
    AppendBool(out, m_cb_seeded);

    return true;
}

namespace {

template <class RangeT, class ReadFn> [[nodiscard]] bool ReadRange(core::ByteReader& r, RangeT& out, ReadFn read_fn) {
    return std::ranges::all_of(out, [&](auto& item) { return read_fn(r, item); });
}

[[nodiscard]] bool ReadSpuHardwareSnapshot(core::ByteReader& r, SpuHardwareSnapshot& hw) {
    if (!ReadU32(r, hw.ticks) || !ReadU32(r, hw.eon_mask) || !ReadU32(r, hw.reverb_cursor) ||
        !ReadU16(r, hw.reverb_work_addr) || !ReadBool(r, hw.reverb_master_enable) || !ReadI16(r, hw.main_vol_l) ||
        !ReadI16(r, hw.main_vol_r) || !ReadI16(r, hw.rev_vol_l) || !ReadI16(r, hw.rev_vol_r)) {
        return false;
    }
    return ReadRange(r, hw.reverb_regs, ReadU16);
}

template <class VoiceT> [[nodiscard]] bool ReadSpuVoiceSnapshot(core::ByteReader& r, VoiceT& v, u8& eon_out) {
    u8 stage_raw = 0u;
    if (!ReadBool(r, v.active) || !ReadU32(r, v.cur_addr) || !ReadU32(r, v.loop_addr) || !ReadI16(r, v.hist1) ||
        !ReadI16(r, v.hist2)) {
        return false;
    }
    if (!ReadRange(r, v.samples, ReadI16) || !ReadRange(r, v.gauss_win, ReadI16)) return false;
    if (!ReadU8(r, v.gauss_pos) || !ReadU8(r, v.block_flags) || !ReadU8(r, v.sample_idx) ||
        !ReadBool(r, v.needs_decode) || !ReadU32(r, v.pitch_pos) || !ReadU16(r, v.pitch) || !ReadI16(r, v.vol_left) ||
        !ReadI16(r, v.vol_right) || !ReadU16(r, v.adsr1) || !ReadU16(r, v.adsr2) || !ReadI32(r, v.env_vol) ||
        !ReadU32(r, v.env_counter) || !ReadU8(r, stage_raw) || !ReadBool(r, v.key_off) || !ReadU8(r, eon_out)) {
        return false;
    }
    if (v.gauss_pos >= kGaussWinSize || v.sample_idx > kAdpcmBlockSamples ||
        stage_raw > static_cast<u8>(AdsrStage::Off) || eon_out > 1u) {
        return false;
    }
    v.env_stage = static_cast<AdsrStage>(stage_raw);
    return true;
}

template <class SeqT> [[nodiscard]] bool ReadSequencerSnapshot(core::ByteReader& r, SeqT& seq) {
    u64 seq_cursor = 0u;
    f64 samples_per_tick = 0.0;
    if (!ReadBool(r, seq.playing) || !ReadBool(r, seq.loop) || !ReadU64(r, seq_cursor) || !ReadF64(r, seq.tick_accum) ||
        !ReadU32(r, seq.pending_delta_ticks) || !ReadU16(r, seq.tpq) || !ReadU32(r, seq.us_per_quarter) ||
        !ReadF64(r, samples_per_tick) || !ReadU8(r, seq.running_status)) {
        return false;
    }
    if (seq.tpq == 0u || seq.us_per_quarter == 0u) return false;
    (void)samples_per_tick;
    if (!ReadRange(r, seq.chan_program, ReadU8) || !ReadRange(r, seq.chan_vol, ReadU8) ||
        !ReadRange(r, seq.chan_pan, ReadU8) || !ReadRange(r, seq.chan_reverb, ReadBool) ||
        !ReadRange(r, seq.voice_for_note, ReadI8)) {
        return false;
    }
    for (SepProgram& prog : seq.bank.programs) {
        if (!ReadU32(r, prog.sample_addr) || !ReadU32(r, prog.loop_addr) || !ReadU16(r, prog.adsr1) ||
            !ReadU16(r, prog.adsr2) || !ReadU8(r, prog.base_note) || !ReadU8(r, prog.volume) || !ReadU8(r, prog.pan) ||
            !ReadBool(r, prog.reverb) || !ReadBool(r, prog.valid)) {
            return false;
        }
    }
    u32 score_len = 0u;
    if (!ReadU32(r, score_len) || score_len > kMaxSnapshotScoreBytes || seq_cursor > score_len) return false;
    seq.cursor = static_cast<usize>(seq_cursor);
    if (score_len > 0u) {
        const auto score_span = r.Take(score_len);
        if (!score_span) return false;
        seq.score.resize(score_len);
        std::memcpy(seq.score.data(), score_span->data(), score_len);
    }
    return true;
}

struct XaRestoreData {
    assets::codecs::xa::PredictorState pred{};
    std::array<i16, kXaFirRingSize> fir_l{};
    std::array<i16, kXaFirRingSize> fir_r{};
    u8 fir_pos = 0u;
    u8 sixstep = 0u;
    u8 gain_ramp = 0u;
    u8 underrun_decay = 0u;
    bool half_rate = false;
    bool half_rate_hold = false;
    i16 hold_l = 0;
    i16 hold_r = 0;
    i16 last_l = 0;
    i16 last_r = 0;
    bool seeded = false;
    i16 vol_l = 0;
    i16 vol_r = 0;
    u32 pcm_count = 0u;
    std::vector<i16> pcm{};
};

[[nodiscard]] bool ReadXaSnapshot(core::ByteReader& r, XaRestoreData& xa) {
    if (!ReadI32(r, xa.pred.prev1[0]) || !ReadI32(r, xa.pred.prev1[1]) || !ReadI32(r, xa.pred.prev2[0]) ||
        !ReadI32(r, xa.pred.prev2[1])) {
        return false;
    }
    if (!ReadRange(r, xa.fir_l, ReadI16) || !ReadRange(r, xa.fir_r, ReadI16)) return false;
    if (!ReadU8(r, xa.fir_pos) || !ReadU8(r, xa.sixstep) || !ReadU8(r, xa.gain_ramp) || !ReadU8(r, xa.underrun_decay) ||
        !ReadBool(r, xa.half_rate) || !ReadBool(r, xa.half_rate_hold) || !ReadI16(r, xa.hold_l) ||
        !ReadI16(r, xa.hold_r) || !ReadI16(r, xa.last_l) || !ReadI16(r, xa.last_r) || !ReadBool(r, xa.seeded) ||
        !ReadI16(r, xa.vol_l) || !ReadI16(r, xa.vol_r) || !ReadU32(r, xa.pcm_count)) {
        return false;
    }
    if (xa.fir_pos >= kXaFirRingSize || xa.sixstep >= kXaFirPhaseCount || xa.gain_ramp > kXaGainRampSamples ||
        xa.underrun_decay > kXaUnderrunDecaySamples || xa.pcm_count > kXaPcmRingFrames) {
        return false;
    }
    xa.pcm.resize(static_cast<usize>(xa.pcm_count) * 2u);
    return ReadRange(r, xa.pcm, ReadI16);
}

template <class ReverbT> [[nodiscard]] bool ReadReverbSnapshot(core::ByteReader& r, ReverbT& rev) {
    for (auto& half : rev.in_half_l) {
        if (!ReadRange(r, half, ReadI16)) return false;
    }
    for (auto& half : rev.in_half_r) {
        if (!ReadRange(r, half, ReadI16)) return false;
    }
    for (auto& ring : rev.out_ring) {
        if (!ReadRange(r, ring, ReadI16)) return false;
    }
    if (!ReadRange(r, rev.out_ticks, ReadU32)) return false;
    u32 delay_len = 0u;
    if (!ReadU32(r, rev.silent_frames) || !ReadBool(r, rev.dirty) || !ReadU32(r, delay_len) ||
        delay_len < kSpuRamBytes / 2u || delay_len > kMaxSnapshotDelaySamples) {
        return false;
    }
    rev.delay_buf.resize(delay_len);
    return ReadRange(r, rev.delay_buf, ReadI16);
}

} // namespace

bool SPUSynth::RestoreFullState(ByteSpan data) {
    core::ByteReader r{data};
    const auto magic = r.Take(kSpuSnapshotMagic.size());
    if (!magic || std::memcmp(magic->data(), kSpuSnapshotMagic.data(), kSpuSnapshotMagic.size()) != 0) return false;

    u32 version = 0u;
    if (!ReadU32(r, version) || version != kSpuSnapshotVersion) return false;

    // Parse into locals; live members are untouched until full validation succeeds.
    SpuHardwareSnapshot hw{};
    AudioClockState clock{};
    if (!ReadSpuHardwareSnapshot(r, hw)) return false;
    if (!ReadU64(r, clock.remainder) || !ReadBool(r, clock.pal) || !ReadBool(r, clock.first_field)) return false;

    u32 voice_count = 0u;
    if (!ReadU32(r, voice_count) || voice_count < kSpuVoiceCount || voice_count > kMaxSnapshotVoices) return false;
    std::vector<Voice> voices(voice_count);
    std::vector<u8> voice_eon(voice_count, 0u);
    for (u32 i = 0u; i < voice_count; ++i) {
        if (!ReadSpuVoiceSnapshot(r, voices[i], voice_eon[i])) return false;
    }

    SequencerState seq{};
    XaRestoreData xa{};
    ReverbRuntime rev{};
    if (!ReadSequencerSnapshot(r, seq) || !ReadXaSnapshot(r, xa) || !ReadReverbSnapshot(r, rev)) return false;

    // Callback resampler locals
    f64 cb_resample_pos = 0.0;
    i16 cb_prev_l = 0;
    i16 cb_prev_r = 0;
    i16 cb_curr_l = 0;
    i16 cb_curr_r = 0;
    bool cb_seeded = false;
    if (!ReadF64(r, cb_resample_pos) || !ReadI16(r, cb_prev_l) || !ReadI16(r, cb_prev_r) || !ReadI16(r, cb_curr_l) ||
        !ReadI16(r, cb_curr_r) || !ReadBool(r, cb_seeded)) {
        return false;
    }
    if (r.Remaining() != 0u) return false;

    // Validation succeeded: commit atomically into live SPU state.
    DrainCommandsRt();
    XaSectorPacket dummy{};
    while (m_xa.sector_ring.Pop(dummy)) {
    }

    m_hw = hw;
    m_audio_clock = clock;
    m_voices = std::move(voices);
    m_voice_eon = std::move(voice_eon);
    m_seq = std::move(seq);
    m_rev = std::move(rev);

    m_xa.pcm_ring.fill(0);
    if (!xa.pcm.empty()) std::memcpy(m_xa.pcm_ring.data(), xa.pcm.data(), xa.pcm.size() * sizeof(i16));
    m_xa.pcm_read = 0u;
    m_xa.pcm_count = xa.pcm_count;
    m_xa.predictor = xa.pred;
    m_xa.fir_ring_l = xa.fir_l;
    m_xa.fir_ring_r = xa.fir_r;
    m_xa.fir_pos = xa.fir_pos;
    m_xa.sixstep = xa.sixstep;
    m_xa.gain_ramp = xa.gain_ramp;
    m_xa.underrun_decay = xa.underrun_decay;
    m_xa.half_rate = xa.half_rate;
    m_xa.half_rate_hold = xa.half_rate_hold;
    m_xa.hold_l = xa.hold_l;
    m_xa.hold_r = xa.hold_r;
    m_xa.last_out_l = xa.last_l;
    m_xa.last_out_r = xa.last_r;
    m_xa.resample_pos = 0.0;
    m_xa.seeded = xa.seeded;
    m_xa.vol_left = xa.vol_l;
    m_xa.vol_right = xa.vol_r;

    m_cb_resample_pos = cb_resample_pos;
    m_cb_prev_l = cb_prev_l;
    m_cb_prev_r = cb_prev_r;
    m_cb_curr_l = cb_curr_l;
    m_cb_curr_r = cb_curr_r;
    m_cb_seeded = cb_seeded;
    ResetMasteringDspRt();

    m_producer_voice_count = m_voices.size();
    m_producer_reverb_delay_samples = m_rev.delay_buf.size();
    m_producer_has_seq_score = !m_seq.score.empty();
    m_eon_mask_atomic.store(m_hw.eon_mask, std::memory_order_release);
    m_seq_playing_atomic.store(m_seq.playing, std::memory_order_release);
    for (usize i = 0u; i < kSpuVoiceMirrorCapacity; ++i) {
        if (i < m_voices.size()) {
            PublishVoiceMirrorRt(static_cast<u32>(i));
        } else {
            m_voice_active_mirror[i].store(0u, std::memory_order_relaxed);
            m_voice_env_mirror[i].store(0, std::memory_order_relaxed);
        }
    }
    return true;
}

} // namespace bof3::audio
