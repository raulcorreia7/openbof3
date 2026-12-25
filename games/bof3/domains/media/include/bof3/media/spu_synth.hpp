#pragma once

#include <bof3/media/reverb_presets.hpp>
#include <engine/base/audio_synth.h>
#include <engine/base/containers/spsc_ring.hpp>
#include <engine/base/scalars.hpp>

#include <array>
#include <memory>
#include <span>
#include <vector>

namespace bof3::media {

using core::byte;
using core::ByteSpan;
using core::f32;
using core::f64;
using core::i16;
using core::i32;
using core::i64;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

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
inline constexpr usize kSepMaxPrograms = 128u;
inline constexpr usize kSepChannelCount = 16u;

enum class AdsrStage : u8 {
    Attack = 0u,
    Decay = 1u,
    Sustain = 2u,
    Release = 3u,
    Off = 4u,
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

// Bit-exact PS1 SPU ADPCM 16-byte block decoder (filter > 4 -> 0, shift > 12 -> 9).
void DecodeAdpcmBlock(const u8 block[kAdpcmBlockBytes], i16& prev1, i16& prev2, i16 out[kAdpcmBlockSamples]) noexcept;

// Exact 4-point PS1 Gaussian interpolation using the 512-entry hardware table.
[[nodiscard]] i16 GaussInterpolate(u32 frac_index, i16 s0, i16 s1, i16 s2, i16 s3) noexcept;

// Scalar and vectorized 20-tap half-band FIR dot products (0-LSB identical).
[[nodiscard]] i32 ReverbFirDot20Scalar(const i16* samples) noexcept;
[[nodiscard]] i32 ReverbFirDot20Simd(const i16* samples) noexcept;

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

// Streaming 44.1 kHz 24-voice C++23 PS1 SPU synthesizer with:
// - Bit-exact ADPCM + 4-point Gaussian interpolation + 4-stage ADSR
// - Live SEP tick sequencer + streaming XA ADPCM sector ring buffer
// - Per-voice 24-bit EON wet/dry reverb routing
// - 0-LSB scalar chunked 22.05 kHz IIR reverb + vectorized half-band FIR
// - Opt-in lazy-allocated 8x8 Hadamard FDN + Dark Velvet Noise StudioHd reverb
class SPUSynth {
public:
    SPUSynth();
    ~SPUSynth();

    SPUSynth(const SPUSynth&) = delete;
    SPUSynth& operator=(const SPUSynth&) = delete;

    void Reset() noexcept;
    void UploadRam(u32 byte_addr, ByteSpan data) noexcept;
    [[nodiscard]] ByteSpan Ram() const noexcept;

    // 24-voice hardware controls.
    void KeyOn(u32 voice, const VoiceParams& params) noexcept;
    void KeyOff(u32 voice) noexcept;
    void SetVoiceVolume(u32 voice, i16 vol_left, i16 vol_right) noexcept;
    void SetVoicePitch(u32 voice, u16 pitch) noexcept;
    [[nodiscard]] bool IsVoiceActive(u32 voice) const noexcept;
    [[nodiscard]] i32 VoiceEnvelopeLevel(u32 voice) const noexcept;

    // Mixer & reverb controls.
    void SetMainVolume(i16 left, i16 right) noexcept;
    void SetReverbVolume(i16 left, i16 right) noexcept;
    void SetEonMask(u32 mask_24bit) noexcept;
    [[nodiscard]] u32 EonMask() const noexcept { return m_hw.eon_mask; }
    void SetReverbPreset(ReverbPreset preset) noexcept;
    void SetReverbRegisters(const ReverbRegisterSet& regs) noexcept;
    void SetReverbMasterEnable(bool enabled) noexcept;
    void SetReverbQuality(ReverbQuality quality);
    [[nodiscard]] ReverbQuality CurrentReverbQuality() const noexcept { return m_reverb_quality; }
    [[nodiscard]] bool HasStudioHdAllocated() const noexcept { return m_studio_hd != nullptr; }

    // Live SEP sequencer (zero RT allocations during Render).
    void LoadSepTrack(ByteSpan score_bytes, u16 ticks_per_quarter, u32 us_per_quarter, const SepProgramBank& bank);
    void StartSequencer(bool loop = true) noexcept;
    void StopSequencer() noexcept;
    [[nodiscard]] bool IsSequencerPlaying() const noexcept { return m_seq.playing; }

    // Streaming XA ADPCM sector ring buffer (lock-free SPSC producer -> RT audio consumer).
    [[nodiscard]] bool PushXaSector(ByteSpan sector_2336) noexcept;
    void ClearXaStream() noexcept;
    void SetXaVolume(i16 left, i16 right) noexcept;
    [[nodiscard]] usize QueuedXaSectors() const noexcept;

    // Renders stereo interleaved frames at exact 44,100 Hz (0 RT heap allocs, 0 mutexes).
    void RenderStereoI16(i16* out_interleaved, u32 frames) noexcept;
    void RenderStereoF32(f32* out_interleaved, u32 frames) noexcept;

    // Exact scalar reference reverb block step (for 0-LSB parity verification).
    void ProcessHardwareReverbBlockReference(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                                             u32 frames) noexcept;
    // Production chunked reverb block step (vectorized FIR + scalar wrap-free IIR chunks).
    void ProcessHardwareReverbBlock(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames) noexcept;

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
        core::SPSCRingBuffer<XaSectorPacket, kXaSectorRingCapacity> sector_ring{};
        std::array<i16, kXaPcmRingFrames * 2u> pcm_ring{};
        usize pcm_read = 0u;
        usize pcm_count = 0u;
        std::array<i32, 2> hist1{};
        std::array<i32, 2> hist2{};
        f64 resample_pos = 0.0;
        f64 resample_step = 1.0;
        i16 prev_l = 0;
        i16 prev_r = 0;
        i16 curr_l = 0;
        i16 curr_r = 0;
        bool seeded = false;
        i16 vol_left = 0x3FFFu;
        i16 vol_right = 0x3FFFu;
    };

    struct StudioHdReverbState;

    void DecodeVoiceSample(Voice& v) noexcept;
    [[nodiscard]] i16 StepVoiceSample(Voice& v) noexcept;
    [[nodiscard]] static i32 StepEnvelopeAttackDecay(Voice& v, u32 ctr) noexcept;
    [[nodiscard]] static i32 StepEnvelopeSustainRelease(Voice& v, u32 ctr) noexcept;
    [[nodiscard]] static i32 StepVoiceEnvelope(Voice& v) noexcept;
    void StepSequencerFrames(u32 frames) noexcept;
    void ExecuteSeqEvent() noexcept;
    void ExecuteSeqChannelMsg(u8 cmd, u8 ch, u8 d1, u8 d2) noexcept;
    void ExecuteSeqMetaEvent() noexcept;
    void TriggerSeqNoteOn(u8 ch, u8 note, u8 velocity) noexcept;
    void PumpXaSectorsRt() noexcept;
    void DecodeXaSectorRt(const XaSectorPacket& pkt) noexcept;
    void DecodeXaUnit4BitRt(const u8* grp, usize unit, bool stereo, std::array<i16, kAdpcmBlockSamples>& out) noexcept;
    void PushXaFramesRt(const std::array<std::array<i16, kAdpcmBlockSamples>, 2>& decoded, bool stereo) noexcept;
    void PullXaSampleRt(i32& out_l, i32& out_r) noexcept;
    void ProcessReverbStudioHd(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames) noexcept;
    void ResetStudioHd() noexcept;
    [[nodiscard]] u32 ReverbProcessChunk(u32 pairs, const i16* in_l, const i16* in_r, i32* out_l, i32* out_r) noexcept;
    [[nodiscard]] i16 StepReverbNetworkScalar(u32 ch, i32 input) noexcept;

    static void SynthRenderCallback(void* userdata, float* out_interleaved, uint32_t frames, uint32_t channels,
                                    uint32_t sample_rate) noexcept;

    std::array<u8, kSpuRamBytes> m_ram{};
    std::array<Voice, kSpuVoiceCount> m_voices{};
    SpuHardwareSnapshot m_hw{};
    ReverbRuntime m_rev{};
    SequencerState m_seq{};
    XaStreamState m_xa{};
    ReverbQuality m_reverb_quality = ReverbQuality::Hardware;
    std::unique_ptr<StudioHdReverbState> m_studio_hd;
    // Host sample-rate linear resampler state for AudioSynthNode callback.
    f64 m_cb_resample_pos = 0.0;
    i16 m_cb_prev_l = 0;
    i16 m_cb_prev_r = 0;
    i16 m_cb_curr_l = 0;
    i16 m_cb_curr_r = 0;
    bool m_cb_seeded = false;
};

} // namespace bof3::media
