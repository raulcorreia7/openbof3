#pragma once

// [bof3:spu-synth] PS1 SPU 44.1 kHz ADPCM synthesizer, unbounded SampleBank,
// dedicated Reverb delay buffer, and pre-reserved dynamic voice pool.

#include <bof3/assets/codecs/xa.hpp>
#include <bof3/render/audio/reverb_presets.hpp>
#include <engine/core/audio_dsp.hpp>
#include <engine/core/audio_synth.h>
#include <engine/core/memory/spsc_ring.hpp>
#include <engine/core/scalars.hpp>

#include <array>
#include <atomic>
#include <memory>
#include <span>
#include <vector>

namespace bof3::extras {
class StudioHdReverb;
}

namespace bof3::audio {

using ::core::byte;
using ::core::ByteSpan;
using ::core::f32;
using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

inline constexpr u32 kSpuSampleRateHz = 44100u;
inline constexpr usize kSpuVoiceCount = 24u;
inline constexpr usize kSpuRamBytes = 524288u;
inline constexpr usize kAdpcmBlockBytes = 16u;
inline constexpr usize kAdpcmBlockSamples = 28u;
inline constexpr usize kReverbFirTapCount = 20u;
inline constexpr usize kReverbInputRingSize = 64u;
inline constexpr usize kReverbOutputRingSize = 32u;
inline constexpr usize kXaSectorBytes = 2336u;
inline constexpr usize kXaSectorRingCapacity = 64u;
inline constexpr usize kXaPcmRingFrames = 8192u;
inline constexpr usize kXaFirRingSize = 32u;
inline constexpr usize kXaFirTapCount = 29u;
inline constexpr u32 kXaFirPhaseCount = 7u;
inline constexpr u32 kXaGainRampSamples = 32u;
inline constexpr u32 kXaUnderrunDecaySamples = 64u;
inline constexpr usize kSepMaxPrograms = 128u;
inline constexpr usize kSepChannelCount = 16u;
inline constexpr usize kMidiNoteCount = 128u;
inline constexpr usize kSpuCommandRingCapacity = 1024u;
inline constexpr usize kSpuReclaimRingCapacity = 256u;
inline constexpr usize kSpuMaxInFlightReclaims = 192u;
inline constexpr usize kSpuVoiceMirrorCapacity = 128u;

enum class AdsrStage : u8 {
    Attack = 0u,
    Decay = 1u,
    Sustain = 2u,
    Release = 3u,
    Off = 4u,
};

enum class AudioMixQuality : u8 {
    Hardware16 = 0u,
    StudioFloat32 = 1u,
};

struct VoiceParams {
    u32 start_addr = 0u;
    u32 loop_addr = 0u;
    u16 pitch = 0x1000u;
    i16 vol_left = 0x3FFFu;
    i16 vol_right = 0x3FFFu;
    u16 adsr1 = 0x00FFu;
    u16 adsr2 = 0x0000u;
};

struct SepProgram {
    u32 sample_addr = 0u;
    u32 loop_addr = 0u;
    u16 adsr1 = 0x00FFu;
    u16 adsr2 = 0x000Fu;
    u8 base_note = 60u;
    u8 volume = 127u;
    u8 pan = 64u;
    bool reverb = false;
    bool valid = false;
};

struct SepProgramBank {
    std::array<SepProgram, kSepMaxPrograms> programs{};
};

// Growable ADPCM sample bank initialized to 512 KiB for PS1 address compatibility,
// expanding automatically for uploads beyond 512 KiB or via AddSample().
class SampleBank {
public:
    SampleBank();

    void Reset() noexcept;
    void Upload(u32 byte_addr, ByteSpan data);
    [[nodiscard]] u32 AddSample(ByteSpan adpcm_bytes);
    void ReadBlock(u32 byte_addr, u8 out[kAdpcmBlockBytes]) const noexcept;

    [[nodiscard]] ByteSpan Bytes() const noexcept;
    [[nodiscard]] usize Size() const noexcept { return m_bytes.size(); }

private:
    std::vector<u8> m_bytes;
    u32 m_next_append_addr = static_cast<u32>(kSpuRamBytes);
};

// Bit-exact PS1 SPU ADPCM 16-byte block decoder (filter > 4 -> 0, shift > 12 -> 9).
void DecodeAdpcmBlock(const u8 block[kAdpcmBlockBytes], i16& prev1, i16& prev2, i16 out[kAdpcmBlockSamples]) noexcept;

// Exact 4-point PS1 Gaussian interpolation using the 512-entry hardware table.
[[nodiscard]] i16 GaussInterpolate(u32 frac_index, i16 s0, i16 s1, i16 s2, i16 s3) noexcept;

// Constexpr 128-entry MIDI pitch LUT computation (zero RT std::pow calls).
[[nodiscard]] u16 ComputeMidiSpuPitch(u8 note, u8 base_note) noexcept;

// Scalar and vectorized 20-tap half-band FIR dot products (0-LSB identical).
[[nodiscard]] i32 ReverbFirDot20Scalar(const i16* samples) noexcept;
[[nodiscard]] i32 ReverbFirDot20Simd(const i16* samples) noexcept;

// Exact 0-LSB scalar & runtime-dispatched SIMD SPU voice/bus/output micro-kernels.
struct SpuVoiceMixBlockParams {
    const i16* pcm = nullptr;
    const i16* env = nullptr;
    u32 pitch_pos = 0u;
    u32 pitch_step = 0u;
    u32 frames = 0u;
    i32 vol_l = 0;
    i32 vol_r = 0;
    bool eon = false;
};

using SpuMixVoiceBlockFn = void (*)(const SpuVoiceMixBlockParams&, const i16*, i32*, i32*, i32*, i32*) noexcept;

void SpuMixVoiceBlockScalar(const SpuVoiceMixBlockParams& p, i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r) noexcept;
void SpuMixVoiceBlockSimd(const SpuVoiceMixBlockParams& p, i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r) noexcept;
[[nodiscard]] SpuMixVoiceBlockFn ActiveSpuMixVoiceFn() noexcept;

void SpuResampleStereoLinearScalar(const i16* src_interleaved, usize src_frames, f32* out_interleaved, u32 out_frames,
                                   f64 step, f64& pos, usize& src_idx) noexcept;
void SpuResampleStereoLinearSimd(const i16* src_interleaved, usize src_frames, f32* out_interleaved, u32 out_frames,
                                 f64 step, f64& pos, usize& src_idx) noexcept;

[[nodiscard]] i32 SpuClampReverbInputScalar(const i32* rev_acc_l, const i32* rev_acc_r, i16* rev_in_l, i16* rev_in_r,
                                            u32 frames) noexcept;
[[nodiscard]] i32 SpuClampReverbInputSimd(const i32* rev_acc_l, const i32* rev_acc_r, i16* rev_in_l, i16* rev_in_r,
                                          u32 frames) noexcept;

void SpuFinalizeDryChunkScalar(const i32* dry_l, const i32* dry_r, i16* out_interleaved, u32 frames, i32 main_l,
                               i32 main_r) noexcept;
void SpuFinalizeDryChunkSimd(const i32* dry_l, const i32* dry_r, i16* out_interleaved, u32 frames, i32 main_l,
                             i32 main_r) noexcept;

[[nodiscard]] i32 SpuFinalizeWetChunkScalar(const i32* dry_l, const i32* dry_r, const i32* rev_out_l,
                                            const i32* rev_out_r, i16* out_interleaved, u32 frames, i32 rev_l,
                                            i32 rev_r, i32 main_l, i32 main_r) noexcept;
[[nodiscard]] i32 SpuFinalizeWetChunkSimd(const i32* dry_l, const i32* dry_r, const i32* rev_out_l,
                                          const i32* rev_out_r, i16* out_interleaved, u32 frames, i32 rev_l, i32 rev_r,
                                          i32 main_l, i32 main_r) noexcept;

void SpuConvertI16ToF32Scalar(const i16* src, f32* dst, usize sample_count) noexcept;
void SpuConvertI16ToF32Simd(const i16* src, f32* dst, usize sample_count) noexcept;

// Internal pointer to the 256x4 hardware Gaussian table (defined in spu_dsp.cpp).
[[nodiscard]] const i16* SpuGaussTableData() noexcept;

// Exact rational PS1 VBlank-to-SPU audio frame clock (0 cumulative drift).
struct AudioClockState {
    u64 remainder = 0u;
    bool pal = false;
    bool first_field = true;
};

[[nodiscard]] u32 StepVBlankAudioFrames(AudioClockState& clock) noexcept;

// Hardware-exact snapshot POD (StudioHd state lives strictly outside this struct).
struct SpuHardwareSnapshot {
    u32 ticks = 0u;
    u32 eon_mask = 0u;
    u32 reverb_cursor = 0u;
    u16 reverb_work_addr = 0xFFFEu;
    bool reverb_master_enable = false;
    i16 main_vol_l = 0x3FFFu;
    i16 main_vol_r = 0x3FFFu;
    i16 rev_vol_l = 0x3FFFu;
    i16 rev_vol_r = 0x3FFFu;
    std::array<u16, kReverbRegisterCount> reverb_regs{};
};

// Observable voice state snapshot for scalar-vs-accelerated boundary parity verification.
struct VoiceDebugState {
    bool active = false;
    u32 cur_addr = 0u;
    u32 loop_addr = 0u;
    i16 hist1 = 0;
    i16 hist2 = 0;
    std::array<i16, 4> gauss_taps{};
    u8 block_flags = 0u;
    u8 sample_idx = 0u;
    bool needs_decode = false;
    u32 pitch_pos = 0u;
    u16 pitch = 0u;
    i32 env_vol = 0;
    u32 env_counter = 0u;
    AdsrStage env_stage = AdsrStage::Off;
    bool key_off = false;
};

// Streaming 44.1 kHz unbounded C++23 PS1 SPU synthesizer with:
// - Growable SampleBank (>512 KiB ADPCM uploads) + pre-reserved dynamic voice pool (>24 voices)
// - Bit-exact ADPCM + 4-point Gaussian interpolation + 4-stage ADSR
// - Live SEP tick sequencer + streaming XA ADPCM sector ring buffer
// - Per-voice wet/dry reverb routing into dedicated Reverb delay buffer
// - 0-LSB scalar chunked 22.05 kHz IIR reverb + vectorized half-band FIR
// - Opt-in lazy-allocated 8x8 Hadamard FDN + Dark Velvet Noise StudioHd reverb
class SPUSynth {
public:
    SPUSynth();
    ~SPUSynth();

    SPUSynth(const SPUSynth&) = delete;
    SPUSynth& operator=(const SPUSynth&) = delete;

    void Reset() noexcept;
    void UploadRam(u32 byte_addr, ByteSpan data);
    [[nodiscard]] u32 AddSample(ByteSpan adpcm_bytes);
    [[nodiscard]] ByteSpan Ram() const noexcept;
    [[nodiscard]] SampleBank& Samples() noexcept { return m_producer_sample_bank; }
    [[nodiscard]] const SampleBank& Samples() const noexcept { return m_producer_sample_bank; }

    // Dynamic voice pool (default 24 hardware voices; pre-reserve outside RT thread for 0 RT allocs).
    void ReserveVoices(usize count);
    [[nodiscard]] usize VoiceCount() const noexcept { return m_producer_voice_count; }

    // Voice controls (lock-free SPSC command queue; stop commands have guaranteed delivery).
    void KeyOn(u32 voice, const VoiceParams& params) noexcept;
    void KeyOff(u32 voice) noexcept;
    void StopAllVoices() noexcept;
    void SetVoiceVolume(u32 voice, i16 vol_left, i16 vol_right) noexcept;
    void SetVoicePitch(u32 voice, u16 pitch) noexcept;
    void SetVoiceReverb(u32 voice, bool enabled) noexcept;
    [[nodiscard]] bool IsVoiceActive(u32 voice) const noexcept;
    [[nodiscard]] i32 VoiceEnvelopeLevel(u32 voice) const noexcept;
    [[nodiscard]] VoiceDebugState VoiceStateSnapshot(u32 voice) noexcept;

    // Mixer & reverb controls.
    void SetMainVolume(i16 left, i16 right) noexcept;
    void SetReverbVolume(i16 left, i16 right) noexcept;
    void SetEonMask(u32 mask_24bit) noexcept;
    [[nodiscard]] u32 EonMask() const noexcept { return m_eon_mask_atomic.load(std::memory_order_acquire); }
    void SetReverbPreset(ReverbPreset preset) noexcept;
    void SetReverbRegisters(const ReverbRegisterSet& regs) noexcept;
    void SetReverbMasterEnable(bool enabled) noexcept;
    void SetReverbQuality(ReverbQuality quality);
    void SetMixQuality(AudioMixQuality quality);
    [[nodiscard]] AudioMixQuality MixQuality() const noexcept { return m_producer_mix_quality; }
    void SetSfxDuckingEnabled(bool enabled) noexcept;
    [[nodiscard]] bool SfxDuckingEnabled() const noexcept {
        return m_sfx_ducking_enabled.load(std::memory_order_acquire);
    }
    void ReserveReverbDelaySamples(usize sample_count);
    [[nodiscard]] usize ReverbDelaySamples() const noexcept { return m_producer_reverb_delay_samples; }
    [[nodiscard]] ReverbQuality CurrentReverbQuality() const noexcept { return m_producer_reverb_quality; }
    [[nodiscard]] bool HasStudioHdAllocated() const noexcept {
        return m_studio_hd_allocated.load(std::memory_order_acquire);
    }

    // Non-RT reclamation and drain-acknowledgement protocol before unload.
    void ReclaimRetiredResources() noexcept;
    [[nodiscard]] u64 SubmitDrainFence() noexcept;
    [[nodiscard]] u64 AcknowledgedDrainSeq() const noexcept {
        return m_acked_drain_seq.load(std::memory_order_acquire);
    }
    [[nodiscard]] bool IsDrainAcknowledged(u64 seq) const noexcept { return AcknowledgedDrainSeq() >= seq; }
    [[nodiscard]] bool WaitForDrain(u32 timeout_ms = 50u) noexcept;
    [[nodiscard]] u64 DroppedCommandCount() const noexcept {
        return m_dropped_commands.load(std::memory_order_acquire);
    }
    [[nodiscard]] usize PendingReclaimCount() const noexcept { return m_in_flight_reclaims; }

    // Live SEP sequencer (zero RT allocations during Render).
    void LoadSepTrack(ByteSpan score_bytes, u16 ticks_per_quarter, u32 us_per_quarter, const SepProgramBank& bank);
    void StartSequencer(bool loop = true) noexcept;
    void StopSequencer() noexcept;
    [[nodiscard]] bool IsSequencerPlaying() const noexcept {
        return m_seq_playing_atomic.load(std::memory_order_acquire);
    }

    // Streaming XA ADPCM sector ring buffer (lock-free SPSC producer -> RT audio consumer).
    [[nodiscard]] bool PushXaSector(ByteSpan sector_2336) noexcept;
    void ClearXaStream() noexcept;
    void SetXaVolume(i16 left, i16 right) noexcept;
    [[nodiscard]] usize QueuedXaSectors() const noexcept;

    // Renders stereo interleaved frames at exact 44,100 Hz (0 RT heap allocs, 0 mutexes).
    void RenderStereoI16(i16* out_interleaved, u32 frames) noexcept;
    void RenderStereoF32(f32* out_interleaved, u32 frames) noexcept;
    // Pure scalar frame-by-frame reference renderer for 0-LSB PCM + voice-state parity tests.
    void RenderStereoI16Reference(i16* out_interleaved, u32 frames) noexcept;

    // Exact scalar reference reverb block step (for 0-LSB parity verification).
    void ProcessHardwareReverbBlockReference(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                                             u32 frames) noexcept;
    // Production chunked reverb block step (vectorized FIR + scalar wrap-free IIR chunks).
    void ProcessHardwareReverbBlock(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames) noexcept;

    // Exact rational PS1 VBlank audio clock and VBlank-sized render helper.
    [[nodiscard]] AudioClockState& AudioClock() noexcept { return m_audio_clock; }
    [[nodiscard]] const AudioClockState& AudioClock() const noexcept { return m_audio_clock; }
    [[nodiscard]] u32 RenderVBlankI16(std::vector<i16>& out);

    // Full deterministic SPU state snapshot & atomic rollback restore.
    [[nodiscard]] bool SaveFullState(std::vector<byte>& out);
    [[nodiscard]] bool RestoreFullState(ByteSpan data);

    // C11 AudioSynthNode adapter for SoundWorld::AttachSynthNode().
    [[nodiscard]] AudioSynthNode AsSynthNode() noexcept;

    [[nodiscard]] const SpuHardwareSnapshot& HardwareSnapshot() const noexcept { return m_hw; }

private:
    struct Voice {
        bool active = false;
        u32 cur_addr = 0u;
        u32 loop_addr = 0u;
        i16 hist1 = 0;
        i16 hist2 = 0;
        std::array<i16, kAdpcmBlockSamples> samples{};
        std::array<i16, 4> gauss_win{};
        u8 gauss_pos = 0u;
        u8 block_flags = 0u;
        u8 sample_idx = static_cast<u8>(kAdpcmBlockSamples);
        bool needs_decode = true;
        u32 pitch_pos = 0u;
        u16 pitch = 0x1000u;
        i16 vol_left = 0x3FFFu;
        i16 vol_right = 0x3FFFu;
        u16 adsr1 = 0x00FFu;
        u16 adsr2 = 0x0000u;
        i32 env_vol = 0;
        u32 env_counter = 0u;
        AdsrStage env_stage = AdsrStage::Off;
        bool key_off = false;
    };

    struct ReverbRuntime {
        std::array<std::array<i16, kReverbInputRingSize>, 2> in_half_l{};
        std::array<std::array<i16, kReverbInputRingSize>, 2> in_half_r{};
        std::array<std::array<i16, kReverbOutputRingSize * 2u>, 2> out_ring{};
        std::array<u32, 2> out_ticks{};
        std::vector<i16> delay_buf;
        u32 silent_frames = 0u;
        bool dirty = false;

        void ClearState() noexcept {
            in_half_l = {};
            in_half_r = {};
            out_ring = {};
            out_ticks = {};
            std::ranges::fill(delay_buf, static_cast<i16>(0));
            silent_frames = 0u;
            dirty = false;
        }
    };

    struct SequencerState {
        std::vector<u8> score;
        SepProgramBank bank{};
        usize cursor = 0u;
        u16 tpq = 480u;
        u32 us_per_quarter = 500000u;
        u32 pending_delta_ticks = 0u;
        f64 tick_accum = 0.0;
        u8 running_status = 0u;
        std::array<u8, kSepChannelCount> chan_program{};
        std::array<u8, kSepChannelCount> chan_vol{};
        std::array<u8, kSepChannelCount> chan_pan{};
        std::array<bool, kSepChannelCount> chan_reverb{};
        std::array<i8, kSepChannelCount> voice_for_note{};
        bool playing = false;
        bool loop = true;
    };

    struct XaSectorPacket {
        std::array<u8, kXaSectorBytes> bytes{};
    };

    struct XaStreamState {
        ::core::SPSCRingBuffer<XaSectorPacket, kXaSectorRingCapacity> sector_ring{};
        std::array<i16, kXaPcmRingFrames * 2u> pcm_ring{};
        usize pcm_read = 0u;
        usize pcm_count = 0u;
        assets::codecs::xa::PredictorState predictor{};
        std::array<i16, kXaFirRingSize> fir_ring_l{};
        std::array<i16, kXaFirRingSize> fir_ring_r{};
        u8 fir_pos = 0u;
        u8 sixstep = 0u;
        u8 gain_ramp = 0u;
        u8 underrun_decay = 0u;
        bool half_rate = false;
        bool half_rate_hold = false;
        i16 hold_l = 0;
        i16 hold_r = 0;
        i16 last_out_l = 0;
        i16 last_out_r = 0;
        f64 resample_pos = 0.0;
        bool seeded = false;
        i16 vol_left = 0x3FFFu;
        i16 vol_right = 0x3FFFu;
    };

    struct StudioHdDeleter {
        void operator()(extras::StudioHdReverb* ptr) const noexcept;
    };

    using ReclaimDeleterFn = void (*)(void*) noexcept;

    struct RetiredResource {
        void* ptr = nullptr;
        ReclaimDeleterFn deleter = nullptr;
    };

    enum class CmdKind : u8 {
        Reset = 0u,
        SwapSampleBank,
        ResizeVoices,
        KeyOn,
        KeyOff,
        StopAllVoices,
        SetVoiceVolume,
        SetVoicePitch,
        SetVoiceReverb,
        SetMainVolume,
        SetReverbVolume,
        SetEonMask,
        SetReverbRegisters,
        SetReverbMasterEnable,
        SetReverbQuality,
        SetMixQuality,
        ResizeReverbDelay,
        LoadSepTrack,
        StartSequencer,
        StopSequencer,
        ClearXaStream,
        SetXaVolume,
        DrainFence,
    };

    struct SpuCommand {
        CmdKind kind = CmdKind::Reset;
        u32 voice = 0u;
        u32 arg_a = 0u;
        u32 arg_b = 0u;
        u64 seq = 0u;
        VoiceParams voice_params{};
        ReverbRegisterSet reverb_regs{};
        void* payload = nullptr;
        ReclaimDeleterFn deleter = nullptr;
        bool flag = false;
    };

    struct VoicePoolPayload {
        std::vector<Voice> voices;
        std::vector<u8> eon;
    };

    struct ReverbDelayPayload {
        std::vector<i16> delay_buf;
    };

    struct SepTrackPayload {
        std::vector<u8> score;
        SepProgramBank bank{};
        u16 tpq = 480u;
        u32 us_per_quarter = 500000u;
    };

    static void DeleteSampleBank(void* ptr) noexcept;
    static void DeleteVoicePool(void* ptr) noexcept;
    static void DeleteReverbDelay(void* ptr) noexcept;
    static void DeleteSepTrack(void* ptr) noexcept;
    static void DeleteStudioHd(void* ptr) noexcept;

    struct ChunkMixBuffers {
        i32* dry_l = nullptr;
        i32* dry_r = nullptr;
        i32* rev_l = nullptr;
        i32* rev_r = nullptr;
        i32* bgm_l = nullptr;
        i32* bgm_r = nullptr;
    };

    struct VoiceChunkBuffers {
        i16* pcm = nullptr;
        i16* env = nullptr;
    };

    [[nodiscard]] bool PushCommand(const SpuCommand& cmd) noexcept;
    [[nodiscard]] bool PushAllocatingCommand(const SpuCommand& cmd) noexcept;
    void EnqueueStudioQualityCommand(CmdKind kind, u32 quality_value, bool need_studio_hd);
    void RetireResourceRt(void* ptr, ReclaimDeleterFn deleter) noexcept;
    void DrainCommandsRt() noexcept;
    [[nodiscard]] bool ApplyResourceCommandRt(const SpuCommand& cmd) noexcept;
    void ApplyResizeVoicesRt(void* payload, ReclaimDeleterFn deleter) noexcept;
    void ApplyResizeReverbDelayRt(void* payload, ReclaimDeleterFn deleter) noexcept;
    void AdoptStudioHdPayloadRt(void* payload, ReclaimDeleterFn deleter) noexcept;
    void ApplyLoadSepTrackRt(void* payload, ReclaimDeleterFn deleter) noexcept;
    [[nodiscard]] bool ApplyVoiceCommandRt(const SpuCommand& cmd) noexcept;
    void ApplyMixerCommandRt(const SpuCommand& cmd) noexcept;
    void ApplyGuaranteedStopsRt() noexcept;
    void PublishVoiceMirrorRt(u32 voice) noexcept;
    void ResetUnlocked() noexcept;
    void StopAllVoicesUnlocked() noexcept;
    void ClearXaStreamUnlocked() noexcept;
    void KeyOnUnlocked(u32 voice, const VoiceParams& params) noexcept;
    void KeyOffUnlocked(u32 voice) noexcept;
    void SetVoiceReverbUnlocked(u32 voice, bool enabled) noexcept;
    void SetReverbRegistersUnlocked(const ReverbRegisterSet& regs) noexcept;

    void DecodeVoiceSample(Voice& v) noexcept;
    static void DecodeAdpcmBlockForVoice(const SampleBank& bank, Voice& v) noexcept;
    [[nodiscard]] static bool CanBulkPullWithoutEnd(const SampleBank& bank, const Voice& v, u32 exact_adv) noexcept;
    static void PullVoiceSamplesBulk(const SampleBank& bank, Voice& v, i16* pcm_buf, u32& pcm_count,
                                     u32 count) noexcept;
    static void SyncGaussWindowFromPcm(Voice& v, const i16* pcm_buf, u32 pcm_count) noexcept;
    [[nodiscard]] static bool VoiceReachedEnd(const Voice& v) noexcept;
    u32 StepVoiceChunkFallback(Voice& voice, u32 chunk, u32 pitch_step, i16* pcm_buf, u32& pcm_count, i16* env_buf,
                               u32& start_pos, u32& cur_pos, i32& env, u32& env_ctr) noexcept;
    [[nodiscard]] i16 StepVoiceSample(Voice& v) noexcept;
    [[nodiscard]] static i32 StepEnvelopeAttackDecay(Voice& v, u32 ctr) noexcept;
    [[nodiscard]] static i32 StepEnvelopeSustainRelease(Voice& v, u32 ctr) noexcept;
    [[nodiscard]] static i32 StepVoiceEnvelope(Voice& v) noexcept;
    [[nodiscard]] u32 AdvanceSequencerChunk(u32 max_chunk) noexcept;
    void StepSequencerFrames(u32 frames) noexcept;
    void ExecuteSeqEvent() noexcept;
    void ExecuteSeqChannelMsg(u8 cmd, u8 ch, u8 d1, u8 d2) noexcept;
    void ExecuteSeqMetaEvent() noexcept;
    void TriggerSeqNoteOn(u8 ch, u8 note, u8 velocity) noexcept;
    void PumpXaSectorsRt() noexcept;
    void DecodeXaSectorRt(const XaSectorPacket& pkt) noexcept;
    void PullXaSampleRt(i32& out_l, i32& out_r) noexcept;
    void ProcessHardwareReverbBlockReferenceDrained(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                                                    u32 frames) noexcept;
    void ProcessHardwareReverbBlockDrained(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                                           u32 frames) noexcept;
    void ProcessReverbStudioHd(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames) noexcept;
    void ResetStudioHd() noexcept;
    void ResetMasteringDspRt() noexcept;
    [[nodiscard]] bool IsMusicVoiceRt(usize voice_idx) const noexcept;
    [[nodiscard]] bool IsCoreIdle() const noexcept;
    [[nodiscard]] u32 ReverbProcessChunk(u32 pairs, const i16* in_l, const i16* in_r, i32* out_l, i32* out_r) noexcept;
    [[nodiscard]] i16 StepReverbNetworkScalar(u32 ch, i32 input) noexcept;

    [[nodiscard]] bool IsFullyIdle() const noexcept;
    void AdvanceIdleFrames(u32 frames) noexcept;
    void RenderStereoI16Drained(i16* out_interleaved, u32 frames) noexcept;
    void RenderStereoF32Drained(f32* out_interleaved, u32 frames) noexcept;
    void ResampleStereoBlockRt(f32* out_interleaved, u32 frames, f64 step) noexcept;
    [[nodiscard]] bool PrepareStudioDuckingRt() noexcept;
    [[nodiscard]] u32 AdvanceVoiceChunkRt(Voice& voice, u32 chunk, const VoiceChunkBuffers& work,
                                          u32& out_start_pos) noexcept;
    void MixActiveVoicesChunk(const ChunkMixBuffers& bufs, u32 chunk, bool& any_reverb) noexcept;
    void MixXaChunkRt(const ChunkMixBuffers& bufs, u32 chunk) noexcept;
    void ApplyStudioFloat32Mastering(const ChunkMixBuffers& bufs, i16* out_chunk, u32 chunk, bool any_reverb) noexcept;
    void FinishChunkReverb(const i32* dry_l, const i32* dry_r, const i32* rev_acc_l, const i32* rev_acc_r,
                           i16* out_chunk, u32 chunk, bool any_reverb) noexcept;
    void FinishChunkStudioFloat32(const ChunkMixBuffers& bufs, i16* out_chunk, u32 chunk, bool any_reverb) noexcept;
    static void SynthRenderCallback(void* userdata, f32* out_interleaved, u32 frames, u32 channels,
                                    u32 sample_rate) noexcept;

    // Producer-owned shadow state (non-RT thread only).
    SampleBank m_producer_sample_bank{};
    usize m_producer_voice_count = kSpuVoiceCount;
    usize m_producer_reverb_delay_samples = kSpuRamBytes / 2u;
    ReverbQuality m_producer_reverb_quality = ReverbQuality::Hardware;
    AudioMixQuality m_producer_mix_quality = AudioMixQuality::Hardware16;
    bool m_producer_has_seq_score = false;
    usize m_in_flight_reclaims = 0u;

    // Lock-free SPSC command (producer -> RT) and non-RT reclamation (RT -> producer) queues.
    ::core::SPSCRingBuffer<SpuCommand, kSpuCommandRingCapacity> m_cmd_ring{};
    ::core::SPSCRingBuffer<RetiredResource, kSpuReclaimRingCapacity> m_reclaim_ring{};

    // Guaranteed out-of-band stop delivery & drain-acknowledgement atomics.
    std::atomic<u64> m_guaranteed_keyoff_mask{0u};
    std::atomic<bool> m_guaranteed_stop_all{false};
    std::atomic<bool> m_guaranteed_stop_seq{false};
    std::atomic<bool> m_guaranteed_clear_xa{false};
    std::atomic<bool> m_guaranteed_reset{false};
    std::atomic<u64> m_issued_drain_seq{0u};
    std::atomic<u64> m_pending_drain_seq{0u};
    std::atomic<u64> m_acked_drain_seq{0u};
    std::atomic<u64> m_dropped_commands{0u};
    std::atomic<u32> m_eon_mask_atomic{0u};
    std::atomic<bool> m_seq_playing_atomic{false};
    std::atomic<bool> m_studio_hd_allocated{false};
    std::atomic<bool> m_sfx_ducking_enabled{false};
    std::array<std::atomic<u8>, kSpuVoiceMirrorCapacity> m_voice_active_mirror{};
    std::array<std::atomic<i32>, kSpuVoiceMirrorCapacity> m_voice_env_mirror{};

    // RT-owned synthesis state (accessed exclusively by RT consumer after construction).
    SampleBank* m_rt_sample_bank = nullptr;
    std::vector<Voice> m_voices;
    std::vector<u8> m_voice_eon;
    SpuHardwareSnapshot m_hw{};
    AudioClockState m_audio_clock{};
    ReverbRuntime m_rev{};
    SequencerState m_seq{};
    XaStreamState m_xa{};
    ReverbQuality m_reverb_quality = ReverbQuality::Hardware;
    AudioMixQuality m_mix_quality = AudioMixQuality::Hardware16;
    std::unique_ptr<extras::StudioHdReverb, StudioHdDeleter> m_studio_hd;
    ::core::dsp::FirstOrderHighPass m_dc_blocker_l{};
    ::core::dsp::FirstOrderHighPass m_dc_blocker_r{};
    ::core::dsp::StereoLookaheadLimiter m_limiter{};
    ::core::dsp::ImpactDucker m_ducker{};
    u32 m_limiter_tail_frames = 0u;
    bool m_rt_ducking_prev = false;
    bool m_mastering_dsp_configured = false;
    // Host sample-rate linear resampler state for AudioSynthNode callback.
    f64 m_cb_resample_pos = 0.0;
    i16 m_cb_prev_l = 0;
    i16 m_cb_prev_r = 0;
    i16 m_cb_curr_l = 0;
    i16 m_cb_curr_r = 0;
    bool m_cb_seeded = false;
};

} // namespace bof3::audio
