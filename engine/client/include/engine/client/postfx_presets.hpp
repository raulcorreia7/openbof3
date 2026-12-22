#pragma once

// Declarative post-FX pass presets (CRT, LCD, FSR1) and decoupled render-rate pacing.

#include <engine/base/scalars.hpp>
#include <engine/base/strings.hpp>

#include <vector>

namespace client {

using namespace core;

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

[[nodiscard]] StrView postfx_preset_name(PostFxPresetId id) noexcept;
[[nodiscard]] PostFxChain build_postfx_preset(PostFxPresetId id, f32 sharpness = 0.25f);

enum class PresentRateMode : u8 {
    MatchDisplay = 0,
    FixedCap,
    Uncapped,
};

struct RenderPacingConfig {
    f64 sim_hz = 60.0;
    f64 present_hz = 120.0;
    PresentRateMode mode = PresentRateMode::FixedCap;
    u32 max_sim_catchup = 6u;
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

    void configure(RenderPacingConfig config) noexcept;
    void reset() noexcept;

    [[nodiscard]] RenderPacingStep advance(f64 elapsed_seconds) noexcept;
    [[nodiscard]] f64 sim_dt() const noexcept { return sim_dt_; }
    [[nodiscard]] f64 present_dt_target() const noexcept { return present_dt_target_; }
    [[nodiscard]] f64 interp_alpha() const noexcept;

private:
    RenderPacingConfig config_{};
    f64 sim_dt_ = 1.0 / 60.0;
    f64 present_dt_target_ = 1.0 / 120.0;
    f64 sim_accum_ = 0.0;
    f64 present_accum_ = 0.0;
};

} // namespace client
