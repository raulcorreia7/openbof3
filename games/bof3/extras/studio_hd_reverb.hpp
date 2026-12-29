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
using ::core::usize;

class StudioHdReverb {
public:
    static constexpr usize kLines = 8u;
    static constexpr usize kMaxDelay = 4096u;
    static constexpr usize kVelvetTaps = 8u;
    static constexpr f32 kSampleRateHz = 44100.0f;
    static constexpr f32 kWetHighPassHz = 240.00f;

    StudioHdReverb() noexcept {
        m_wet_hpf_l.Configure(kWetHighPassHz, kSampleRateHz);
        m_wet_hpf_r.Configure(kWetHighPassHz, kSampleRateHz);
    }

    void Reset() noexcept;

    // Processes a stereo i16 input block into i32 wet outputs using runtime-selected SIMD.
    void ProcessBlock(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames, i16 v_wall,
                      i16 v_iir) noexcept;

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
    ::core::dsp::FirstOrderHighPass m_wet_hpf_l{};
    ::core::dsp::FirstOrderHighPass m_wet_hpf_r{};

    friend struct StudioHdSimdOps;
};

} // namespace bof3::extras
