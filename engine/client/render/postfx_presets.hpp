#pragma once

// Declarative post-FX pass presets (CRT, LCD, FSR1) and decoupled render-rate pacing.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace client {

using core::f32;
using core::f64;
using core::StrView;
using core::u32;
using core::u8;

enum class PostFxPresetId : u8 {
    None = 0,
    CrtSubtle,
    CrtHeavy,
    LcdGrid,
    Fsr1Sharp,
    Fsr1Balanced,
};

struct PostFxPassDesc {
    StrView pass_name;
    StrView shader_key;
    f32 scale_x = 1.0f;
    f32 scale_y = 1.0f;
    f32 param0 = 0.0f;
    f32 param1 = 0.0f;
    f32 param2 = 0.0f;
    f32 param3 = 0.0f;
    bool requires_linear_input = false;
};

struct PostFxChain {
    PostFxPresetId id = PostFxPresetId::None;
    StrView name;
    std::vector<PostFxPassDesc> passes;
};

inline constexpr f32 kDefaultPostfxSharpness = 0.25f;
inline constexpr f64 kDefaultPacingSimHz = 60.0;
inline constexpr f64 kDefaultPacingPresentHz = 120.0;
inline constexpr u32 kDefaultMaxSimCatchup = 6u;

[[nodiscard]] StrView PostfxPresetName(PostFxPresetId id) noexcept;
[[nodiscard]] PostFxChain BuildPostfxPreset(PostFxPresetId id, f32 sharpness = kDefaultPostfxSharpness);

enum class PresentRateMode : u8 {
    MatchDisplay = 0,
    FixedCap,
    Uncapped,
};

struct RenderPacingConfig {
    f64 sim_hz = kDefaultPacingSimHz;
    f64 present_hz = kDefaultPacingPresentHz;
    PresentRateMode mode = PresentRateMode::FixedCap;
    u32 max_sim_catchup = kDefaultMaxSimCatchup;
};

struct RenderPacingStep {
    u32 sim_ticks = 0u;
    bool should_present = false;
    f64 interp_alpha = 0.0;
    f64 present_dt = 0.0;
};

// Decouples fixed-timestep simulation from presentation rate while keeping
// interpolation alpha purely driven by the simulation accumulator.
class RenderRatePacer {
public:
    explicit RenderRatePacer(RenderPacingConfig config = {}) noexcept;

    void Configure(RenderPacingConfig config) noexcept;
    void Reset() noexcept;

    [[nodiscard]] RenderPacingStep Advance(f64 elapsed_seconds) noexcept;
    [[nodiscard]] f64 SimDt() const noexcept { return m_sim_dt; }
    [[nodiscard]] f64 PresentDtTarget() const noexcept { return m_present_dt_target; }
    [[nodiscard]] f64 InterpAlpha() const noexcept;

private:
    RenderPacingConfig m_config{};
    f64 m_sim_dt = 1.0 / kDefaultPacingSimHz;
    f64 m_present_dt_target = 1.0 / kDefaultPacingPresentHz;
    f64 m_sim_accum = 0.0;
    f64 m_present_accum = 0.0;
};

} // namespace client
