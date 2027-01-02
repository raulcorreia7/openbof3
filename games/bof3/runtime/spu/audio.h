#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <span>
#include <vector>

namespace psx {

enum class FastForwardAudioMode : i32 {
    TimeStretch = 0,
    PitchShift = 1,
    Mute = 2,
};

enum class VoiceInterpolation : u8 {
    Gaussian = 0,
    CubicHermite = 1,
    Sinc8 = 2,
};

enum class MixQuality : u8 {
    Hardware16 = 0,
    StudioFloat32 = 1,
};

inline constexpr u32 kAudioSampleRate = 44100u;
inline constexpr usize kAdpcmBlockBytes = 16u;
inline constexpr usize kAdpcmBlockSamples = 28u;

struct AudioStats {
    f32 ring_fill_ms = 0.0f;
    f32 ring_fill_pct = 0.0f;
    f32 hardware_period_ms = 0.0f;
    f32 total_latency_ms = 0.0f;
    f32 target_fill_ms = 0.0f;
    f32 drc_ratio = 1.0f;
    f32 spu_pull_us = 0.0f;
    u32 device_sample_rate = 0u;
    u32 underruns = 0u;
    u32 overflows = 0u;
    u32 dropped_frames = 0u;
    u32 active_voices = 0u;
};

using SPUWriteObserverFn = void (*)(u32 reg_offset, u16 value, void* user);
using SndSnapshotSizeFn = usize (*)();
using SndCaptureSnapshotFn = i32 (*)(void* dst, usize size);
using SndValidateSnapshotFn = i32 (*)(const void* src, usize size);
using SndRestoreSnapshotFn = i32 (*)(const void* src, usize size);

using SPUAudioReadyFn = void (*)(std::span<const i16> pcm, f64 factor, void* user);

void InitSPU();
void ResetAudioClock() noexcept;
void DrainSPUWorker() noexcept;
void PumpAudioVBlank(std::vector<i16>& out);
void PumpAudioVBlankAsync(std::vector<i16>& out, SPUAudioReadyFn on_ready, void* user, f64 factor);

// Zero-allocation 44.1 kHz stereo interleaved (L/R) PCM ring for EngineAudio::submit_pcm.
void PumpAudioVBlankToRing() noexcept;
[[nodiscard]] usize DrainStereoPcm(i16* dst, usize max_frames) noexcept;
[[nodiscard]] usize PumpAndDrainStereoPcm(i16* dst, usize max_frames) noexcept;
[[nodiscard]] usize BufferedStereoFrames() noexcept;
void ClearStereoPcmRing() noexcept;

void SetAudioMusicVolume(f32 volume);
void SetAudioSfxVolume(f32 volume);
void SetAudioVoiceInterpolation(VoiceInterpolation mode) noexcept;
void SetAudioMixQuality(MixQuality quality) noexcept;
void SetAudioStereoWidth(f32 width) noexcept;
[[nodiscard]] u32 ActiveSPUVoices() noexcept;
[[nodiscard]] bool CaptureSPUSnapshot(std::vector<u8>& spu_out);
[[nodiscard]] bool RestoreSPUSnapshot(std::span<const u8> spu_in);
void SetSndSnapshotHooks(SndSnapshotSizeFn size_fn, SndCaptureSnapshotFn capture_fn, SndValidateSnapshotFn validate_fn,
                         SndRestoreSnapshotFn restore_fn) noexcept;
[[nodiscard]] bool CaptureSndSnapshot(std::vector<u8>& out);
[[nodiscard]] bool ValidateSndSnapshot(std::span<const u8> in) noexcept;
[[nodiscard]] bool RestoreSndSnapshot(std::span<const u8> in);
void SetSPUWriteObserver(SPUWriteObserverFn observer, void* user = nullptr);
void DecodeAdpcmBlock(const u8* block, i16& prev1, i16& prev2, std::array<i16, kAdpcmBlockSamples>& out) noexcept;

} // namespace psx
