#pragma once

// Opt-in 8x8 Hadamard FDN + Dark Velvet Noise StudioHd reverb (strictly outside classic SPU hardware state).
// Runtime-dispatched 8-wide SIMD (AVX2+FMA / AVX2 / SSE2 / NEON / WASM / Scalar).

#include <engine/core/audio_dsp.hpp>
#include <engine/core/scalars.hpp>

#include <array>

namespace bof3::extras {

using ::core::cstr;
using ::core::f32;
using ::core::i16;
using ::core::i32;
using ::core::u32;
using ::core::u8;
using ::core::usize;

// Explicit audio cue priority buckets for non-pumping StudioFloat32 ducking and chaos suppression.
enum class AudioCuePriority : u8 {
    High = 0u,
    Normal = 1u,
    Low = 2u,
    Cull = 3u,
};

// Priority-tagged non-pumping ducking envelope (smooth 500..1000 ms release; Low/Cull never pump).
class PriorityDuckingEnvelope {
public:
    static constexpr f32 kDefaultSampleRateHz = 44100.0f;
    static constexpr f32 kHighDuckGain = 0.52f;
    static constexpr f32 kNormalDuckGain = 0.78f;
    static constexpr f32 kHighAttackMs = 22.0f;
    static constexpr f32 kHighHoldMs = 100.0f;
    static constexpr f32 kHighReleaseMs = 650.0f;
    static constexpr f32 kNormalAttackMs = 30.0f;
    static constexpr f32 kNormalHoldMs = 60.0f;
    static constexpr f32 kNormalReleaseMs = 520.0f;

    PriorityDuckingEnvelope() noexcept { Configure(kDefaultSampleRateHz); }

    void Configure(f32 sample_rate_hz) noexcept;
    void Reset() noexcept;
    void Trigger(AudioCuePriority priority) noexcept;
    [[nodiscard]] f32 Step() noexcept;
    [[nodiscard]] f32 CurrentGain() const noexcept { return m_gain; }
    [[nodiscard]] bool IsActive() const noexcept { return m_hold_frames > 0u || m_gain < 0.9999f; }

private:
    f32 m_sample_rate_hz = kDefaultSampleRateHz;
    f32 m_gain = 1.0f;
    f32 m_target_gain = 1.0f;
    f32 m_attack_coeff = 0.0f;
    f32 m_release_coeff = 0.0f;
    f32 m_high_attack_coeff = 0.0f;
    f32 m_high_release_coeff = 0.0f;
    f32 m_normal_attack_coeff = 0.0f;
    f32 m_normal_release_coeff = 0.0f;
    u32 m_high_hold_frames = 4410u;
    u32 m_normal_hold_frames = 2646u;
    u32 m_hold_frames = 0u;
};

class StudioHdReverb {
public:
    static constexpr usize kLines = 8u;
    static constexpr usize kMaxDelay = 4096u;
    static constexpr usize kVelvetTaps = 8u;
    static constexpr f32 kSampleRateHz = 44100.0f;
    static constexpr f32 kWetHighPassHz = 240.00f;
    static constexpr f32 kMinWetHighPassHz = 200.0f;
    static constexpr f32 kMaxWetHighPassHz = 350.0f;
    static constexpr f32 kMinTailDuckGain = 0.25f;

    StudioHdReverb() noexcept { Configure(kSampleRateHz, kWetHighPassHz); }

    void Configure(f32 sample_rate_hz, f32 wet_highpass_hz = kWetHighPassHz) noexcept;
    void Reset() noexcept;

    // Priority-tagged non-pumping reverb tail ducking (default gain 1.0f keeps baseline output 0-LSB identical).
    void SetTailDuckGain(f32 target_gain) noexcept;
    void TriggerTailDuck(AudioCuePriority priority) noexcept;
    [[nodiscard]] f32 TailDuckGain() const noexcept { return m_tail_duck_gain; }

    // Processes a stereo i16 input block into i32 wet outputs using runtime-selected SIMD.
    void ProcessBlock(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames, i16 v_wall,
                      i16 v_iir) noexcept;

    // Processes a stereo float32 input block into float32 wet outputs with wet-only HPF and tail ducking.
    void ProcessBlockF32(const f32* in_l, const f32* in_r, f32* out_l, f32* out_r, u32 frames, f32 feedback,
                         f32 damp) noexcept;

    // Exact scalar single-frame reference step (for differential SIMD parity tests).
    void StepStereoScalar(f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l, f32& out_r) noexcept;

    // Runtime-dispatched SIMD single-frame step.
    void StepStereoSimd(f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l, f32& out_r) noexcept;

    [[nodiscard]] static cstr SimdTargetName() noexcept;

private:
    alignas(32) std::array<std::array<f32, kMaxDelay>, kLines> m_delay_buf{};
    alignas(32) std::array<usize, kLines> m_write_pos{};
    alignas(32) std::array<f32, kLines> m_damp_state{};
    alignas(32) std::array<f32, kMaxDelay> m_velvet_buf{};
    usize m_velvet_pos = 0u;
    f32 m_velvet_lp = 0.0f;
    f32 m_sample_rate_hz = kSampleRateHz;
    f32 m_wet_hpf_hz = kWetHighPassHz;
    f32 m_tail_duck_gain = 1.0f;
    f32 m_tail_duck_target = 1.0f;
    f32 m_tail_duck_smooth = 0.0f;
    ::core::dsp::FirstOrderHighPass m_wet_hpf_l{};
    ::core::dsp::FirstOrderHighPass m_wet_hpf_r{};
    PriorityDuckingEnvelope m_tail_ducker{};

    friend struct StudioHdSimdOps;
};

} // namespace bof3::extras
