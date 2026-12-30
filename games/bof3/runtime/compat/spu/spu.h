#pragma once

#include <engine/core/scalars.hpp>

#include "compat/spu/audio.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace psx {

inline constexpr usize kSPURamSize = 512U * 1024U;
inline constexpr usize kSPUNumVoices = 24U;
inline constexpr u32 kSPUSampleRate = 44100U;
inline constexpr usize kSPURegHalfwords = 0x100U;
inline constexpr usize kSPURegBytes = kSPURegHalfwords * sizeof(u16);

using SPUCdPullFn = usize (*)(i16* out, usize frames);
using SPUWriteObserver = void (*)(u32 reg_offset, u16 value, void* user);

enum class AdsrPhase : u8 {
    Attack = 0,
    Decay = 1,
    Sustain = 2,
    Release = 3,
    Off = 4,
};

enum class ReverbQuality : u8 {
    Hardware = 0,
    StudioHd = 1,
};

enum class ReverbSimdKernel : u8 {
    Auto = 0,
    Scalar = 1,
    Sse2 = 2,
    Avx2 = 3,
    Neon = 4,
};

struct VolumeSweep {
    i16 current = 0;
    i64 wait = 0;
};

inline constexpr usize kSPUVoiceCacheLine = 64U;
inline constexpr usize kSPUVoiceWideAlign = 8U;
inline constexpr usize kSPUVoiceWideTailPadding = 63U;
inline constexpr usize kSPUVoiceNarrowTailPadding = 7U;
inline constexpr usize kSPUVoiceTailPadding =
    alignof(i64) == kSPUVoiceWideAlign ? kSPUVoiceWideTailPadding : kSPUVoiceNarrowTailPadding;

struct alignas(kSPUVoiceCacheLine) SPUVoice {
    u32 cur_addr = 0U;
    u32 repeat_addr = 0U;
    u32 counter = 0U;
    i32 env_level = 0;
    i64 env_wait = 0;
    VolumeSweep vol_l{};
    VolumeSweep vol_r{};
    std::array<i16, 28> samples{};
    std::array<i16, 4> history{};
    i16 adpcm_prev1 = 0;
    i16 adpcm_prev2 = 0;
    u8 block_flags = 0U;
    u8 pushed = 0U;
    AdsrPhase env_phase = AdsrPhase::Off;
    bool loop_addr_written = false;
    bool ended = false;
    std::array<std::byte, kSPUVoiceTailPadding> padding{};
};

struct SPUReverbState {
    u32 cursor = 0U;
    std::array<std::array<std::array<i16, 64>, 2>, 2> input_half{};
    std::array<std::array<i16, 64>, 2> output_ring{};
    std::array<u32, 2> output_ticks{};
};

class SPU {
public:
    SPU();
    ~SPU();
    SPU(const SPU&) = delete;
    SPU& operator=(const SPU&) = delete;
    SPU(SPU&&) = delete;
    SPU& operator=(SPU&&) = delete;

    void Init();
    void Reset(bool hot);
    void BindExternalRegs(u16* regs);

    void WriteReg(u32 reg_offset, u16 value);
    [[nodiscard]] u16 ReadReg(u32 reg_offset) const;

    void SetTransferAddr(u32 addr);
    void FifoWrite(u16 word);
    void MemRead(u32 offset, void* dst, u32 size) const;
    void MemWrite(u32 offset, const void* src, u32 size);

    void PullSamples(i16* out, int frames, SPUCdPullFn cd_pull);
    void PullSamplesFloat(float* out, int frames, SPUCdPullFn cd_pull);

    void SetMusicVolume(float volume) noexcept;
    void SetSfxVolume(float volume) noexcept;
    void SetMusicVoiceMask(u32 mask) noexcept;
    void MarkNextKeyOnMusic(usize voice) noexcept;
    void SetReverbQuality(ReverbQuality quality) noexcept;
    void SetVoiceInterpolation(VoiceInterpolation mode) noexcept;
    void SetMixQuality(MixQuality quality) noexcept;
    void SetStereoWidth(float width) noexcept;

    [[nodiscard]] ReverbQuality GetReverbQuality() const noexcept { return m_reverb_quality; }

    [[nodiscard]] VoiceInterpolation GetVoiceInterpolation() const noexcept { return m_voice_interpolation; }

    [[nodiscard]] MixQuality GetMixQuality() const noexcept { return m_mix_quality; }

    [[nodiscard]] float GetStereoWidth() const noexcept { return m_stereo_width; }

    [[nodiscard]] u8* Ram() {
        m_reverb_zero_base = static_cast<u32>(kSPURamSize);
        m_reverb_ram_scanned = false;
        return m_ram.data();
    }

    [[nodiscard]] const u8* Ram() const { return m_ram.data(); }

    [[nodiscard]] u32 ActiveVoiceCount() const;

    [[nodiscard]] bool Initialized() const { return m_initialized; }

    [[nodiscard]] static usize SnapshotSize();
    [[nodiscard]] bool CaptureSnapshot(void* dst, usize size) const;
    [[nodiscard]] bool RestoreSnapshot(const void* src, usize size);

private:
    void SetRegRaw(usize index, u16 value);
    void SyncExternalRegs() const;
    void WriteVoiceReg(usize voice, usize field, usize idx, u16 value);
    void WriteControlReg(usize idx, u16 value);
    void ApplyVoiceMask(usize base_v, usize count, u16 value, bool key_on);
    void KeyOnVoice(usize voice);
    void KeyOffVoice(usize voice);
    void DecodeBlock(usize voice);
    void NextBlock(usize voice);
    void RebuildVoiceWindow(usize voice) noexcept;
    void StepEnvelopeSlow(usize voice);
    void AdvanceNoiseSilent(int block);
    [[nodiscard]] i16 StepNoise();
    [[nodiscard]] u32 ReverbBase() const;
    void InvalidateReverbZero(u32 offset, u32 size) noexcept;
    struct DecodedBlockCache;
    struct ReverbBlockParams;
    struct StudioHdReverbState;
    [[nodiscard]] ReverbBlockParams BuildReverbBlockParams() const noexcept;
    template <bool WriteEnabled> [[nodiscard]] i16 ReverbNetworkImpl(int ch, i32 input, const ReverbBlockParams& rp);
    [[nodiscard]] i16 ReverbNetwork(int ch, i32 input, const ReverbBlockParams& rp);
    [[nodiscard]] i32 ReverbDownsample(int ch, u32 centre, ReverbSimdKernel kernel) const;
    [[nodiscard]] i32 ReverbUpsample(int ch, bool on_output_frame, ReverbSimdKernel kernel) const;
    [[nodiscard]] std::pair<i32, i32> ReverbTick(i32 in_left, i32 in_right, const ReverbBlockParams& rp);
    void AdvanceReverbCursor(u32 base, u32 pairs) noexcept;
    void ResetReverbCaches(u32 zero_base, u16 quiet_in, bool out_zero, bool ram_scanned) noexcept;
    void AdvanceDormantReverb(int block, const ReverbBlockParams& rp) noexcept;
    [[nodiscard]] bool TrySkipDormantReverb(i32* out_l, i32* out_r, int block, const ReverbBlockParams& rp,
                                            bool in_zero) noexcept;
    template <bool WriteEnabled, bool ZeroInput, auto FirFn>
    i32 ReverbProcessChunk(usize pairs, const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                           const ReverbBlockParams& rp) noexcept;
    template <bool WriteEnabled, bool ZeroInput>
    int ReverbProcessPairsScalar(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int pos, int block,
                                 const ReverbBlockParams& rp) noexcept;
    template <bool WriteEnabled, bool ZeroInput>
    int ReverbProcessPairsSse2(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int pos, int block,
                               const ReverbBlockParams& rp) noexcept;
    template <bool WriteEnabled, bool ZeroInput>
    int ReverbProcessPairsAvx2(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int pos, int block,
                               const ReverbBlockParams& rp) noexcept;
    template <bool WriteEnabled, bool ZeroInput>
    int ReverbProcessPairsNeon(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int pos, int block,
                               const ReverbBlockParams& rp) noexcept;
    using ReverbPairsFn = int (SPU::*)(const i16*, const i16*, i32*, i32*, int, int, const ReverbBlockParams&) noexcept;
    [[nodiscard]] static const std::array<ReverbPairsFn, 4>& GetReverbPairsTable(ReverbSimdKernel kernel) noexcept;
    void ReverbProcessHardware(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int block,
                               const ReverbBlockParams& rp);
    template <typename InSample, typename OutSample>
    void ReverbProcessStudioHdImpl(const InSample* in_l, const InSample* in_r, OutSample* out_l, OutSample* out_r,
                                   int block, const ReverbBlockParams& rp) noexcept;
    void ReverbProcessStudioHd(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int block,
                               const ReverbBlockParams& rp) noexcept;
    void ReverbProcessStudioHdFloat(const float* in_l, const float* in_r, float* out_l, float* out_r, int block,
                                    const ReverbBlockParams& rp) noexcept;
    void ReverbProcessBlock(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, int block,
                            const ReverbBlockParams& rp);
    template <typename OutSample> void PullSamplesImpl(OutSample* out, int frames, SPUCdPullFn cd_pull);
    template <typename OutSample> void RenderBlockImpl(OutSample* out, int block, SPUCdPullFn cd_pull);
    void RenderBlock(i16* out, int block, SPUCdPullFn cd_pull);
    void RenderBlockFloat(float* out, int block, SPUCdPullFn cd_pull);
    struct VoiceBlockCtx;
    struct VoiceBlockCtxFloat;
    struct VoiceBlockParams;
    [[nodiscard]] VoiceBlockParams BuildVoiceBlockParams(usize voice) const noexcept;
    template <bool ReverbSend>
    void RenderSimpleVoiceChunk(usize voice, int start, int count, const VoiceBlockCtx& ctx, i32 vl_cur, i32 vr_cur,
                                u32 step);
    template <VoiceInterpolation Interp, bool ReverbSend>
    void RenderSimpleVoiceChunkFloat(usize voice, int start, int count, const VoiceBlockCtxFloat& ctx, i32 vl_cur,
                                     i32 vr_cur, int bus_gain, u32 step) noexcept;
    [[nodiscard]] float SampleVoiceFloat(usize voice, usize idx, u32 counter, ReverbSimdKernel kernel) const noexcept;
    [[nodiscard]] bool AdvanceToReadyBlock(usize voice);
    [[nodiscard]] i64 StationarySustainCycles(usize voice) const noexcept;
    void EmitSimpleVoiceRun(usize voice, int start, int run, const VoiceBlockCtx& ctx, i32 vl_cur, i32 vr_cur,
                            u32 step);
    void EmitSimpleVoiceRunFloat(usize voice, int start, int run, const VoiceBlockCtxFloat& ctx, i32 vl_cur, i32 vr_cur,
                                 int bus_gain, u32 step) noexcept;
    [[nodiscard]] bool StepSimpleVoiceEnvelope(usize voice, int run, i64& stuck_cycles);
    template <typename Ctx>
    void RenderSimpleVoiceBlockImpl(usize voice, int block, const Ctx& ctx, const VoiceBlockParams& p);
    void RenderSimpleVoiceBlock(usize voice, int block, const VoiceBlockCtx& ctx, const VoiceBlockParams& p);
    void RenderSimpleVoiceBlockFloat(usize voice, int block, const VoiceBlockCtxFloat& ctx, const VoiceBlockParams& p);
    template <typename OutSample, bool SimpleVoice, typename Ctx>
    [[nodiscard]] bool RenderVoiceFrameImpl(usize voice, int i, const Ctx& ctx, const VoiceBlockParams& p,
                                            ReverbSimdKernel kernel);
    template <typename OutSample, bool SimpleVoice, typename Ctx>
    void RenderVoiceBlockImpl(usize voice, int block, const Ctx& ctx);
    void RenderVoiceBlock(usize voice, int block, const VoiceBlockCtx& ctx);
    void RenderVoiceBlockFloat(usize voice, int block, const VoiceBlockCtxFloat& ctx);

    struct VoiceCaptureBufs {
        i16* v1 = nullptr;
        i16* v3 = nullptr;
    };

    template <typename SampleT, typename Ctx>
    void RenderActiveVoicesImpl(int block, SampleT* dry_l, SampleT* dry_r, SampleT* rev_l, SampleT* rev_r,
                                VoiceCaptureBufs cap);
    void RenderActiveVoices(int block, i32* dry_l, i32* dry_r, i32* rev_l, i32* rev_r, i16* cap_v1, i16* cap_v3);
    void RenderActiveVoicesFloat(int block, float* dry_l, float* dry_r, float* rev_l, float* rev_r, i16* cap_v1,
                                 i16* cap_v3);
    struct MixBlockParams;
    [[nodiscard]] MixBlockParams BuildMixBlockParams() const noexcept;
    void FillNoiseBuffer(int block, u32 noise_mask, i16* noise_buf);
    void MixOneFrame(i16* out, usize idx, const MixBlockParams& p, const ReverbBlockParams& rp, i32 dl, i32 dr, i32 rl,
                     i32 rr, i16 cd_l, i16 cd_r, i16 cap_v1, i16 cap_v3);
    static void MixBlockPrepareReverbInputs(int block, const MixBlockParams& params, const i32* dry_l, const i32* dry_r,
                                            const i32* rev_l, const i32* rev_r, const i16* cd_pcm, i32* mix_dl,
                                            i32* mix_dr, i16* rev_in_l, i16* rev_in_r) noexcept;
    void MixBlockWithReverb(i16* out, int block, const MixBlockParams& params, const ReverbBlockParams& rp,
                            const i32* dry_l, const i32* dry_r, const i32* rev_l, const i32* rev_r, const i16* cd_pcm,
                            const i16* cap_v1, const i16* cap_v3);
    void MixBlockOutput(i16* out, int block, const i32* dry_l, const i32* dry_r, const i32* rev_l, const i32* rev_r,
                        const i16* cd_pcm, const i16* cap_v1, const i16* cap_v3);
    void MixBlockRunReverbFloat(int block, bool reverb_active, const ReverbBlockParams& rp, const float* rev_in_fl,
                                const float* rev_in_fr, float* rev_out_fl, float* rev_out_fr);
    void MixBlockOutputFloat(float* out, int block, const float* dry_l, const float* dry_r, const float* rev_l,
                             const float* rev_r, const i16* cd_pcm, const i16* cap_v1, const i16* cap_v3);
    void ApplyMasteringFloat(float* interleaved_stereo, int frames) noexcept;
    void WriteCapture(u32 idx, i16 value);

    static constexpr usize kVoiceWindowSize = 40U;
    alignas(64) std::array<u8, kSPURamSize> m_ram{};
    alignas(64) std::array<SPUVoice, kSPUNumVoices> m_voices{};
    alignas(64) std::array<std::array<i16, kVoiceWindowSize>, kSPUNumVoices> m_voice_window{};
    std::array<u16, kSPURegHalfwords> m_regs{};
    u16* m_external_regs = nullptr;
    u32 m_active_mask = 0U;
    u32 m_transfer_addr = 0U;
    u32 m_ticks = 0U;
    u16 m_capture_pos = 0U;
    i16 m_noise_level = 1;
    i32 m_noise_timer = 0;
    VolumeSweep m_main_vol_l{};
    VolumeSweep m_main_vol_r{};
    SPUReverbState m_reverb{};
    i32 m_music_gain_q8 = 256;
    i32 m_sfx_gain_q8 = 256;
    u32 m_music_voice_mask = 0U;
    u32 m_next_keyon_music_mask = 0U;
    u32 m_reverb_zero_base = static_cast<u32>(kSPURamSize);
    u16 m_reverb_quiet_in = 0U;
    u8 m_reverb_quiet_blocks = 0U;
    bool m_reverb_out_zero = false;
    bool m_reverb_ram_scanned = false;
    ReverbQuality m_reverb_quality = ReverbQuality::Hardware;
    VoiceInterpolation m_voice_interpolation = VoiceInterpolation::Gaussian;
    MixQuality m_mix_quality = MixQuality::Hardware16;
    float m_stereo_width = 1.0F;
    std::array<float, 2> m_dc_x_prev{};
    std::array<float, 2> m_dc_y_prev{};
    std::unique_ptr<DecodedBlockCache> m_block_cache;
    std::unique_ptr<StudioHdReverbState> m_studio_hd;
    bool m_initialized = false;
};

using SPUDrainFn = void (*)() noexcept;

SPU& GlobalSPU();
[[nodiscard]] ReverbSimdKernel ActiveReverbSimdKernel() noexcept;
void SetSPUWorkerDrainFn(SPUDrainFn fn) noexcept;
void DrainSPUWorker() noexcept;
void SetGlobalSPUWriteObserver(SPUWriteObserver observer, void* user = nullptr);

} // namespace psx
