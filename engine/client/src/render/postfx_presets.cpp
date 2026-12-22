#include <engine/client/postfx_presets.hpp>

#include <algorithm>
#include <cmath>

namespace client {
namespace {

inline constexpr f64 kDefaultSimHz = 60.0;
inline constexpr f64 kDefaultPresentHz = 120.0;
inline constexpr f64 kMaxElapsedClampSec = 0.5;
inline constexpr f32 kDefaultFsr1Scale = 1.0f;

[[nodiscard]] f64 sanitize_hz(f64 hz, f64 fallback) noexcept {
    return (std::isfinite(hz) && hz > 0.0) ? hz : fallback;
}

[[nodiscard]] f32 sanitize_sharpness(f32 value) noexcept {
    return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.25f;
}

} // namespace

StrView postfx_preset_name(PostFxPresetId id) noexcept {
    switch (id) {
    case PostFxPresetId::None:
        return "none";
    case PostFxPresetId::CrtSubtle:
        return "crt_subtle";
    case PostFxPresetId::CrtHeavy:
        return "crt_heavy";
    case PostFxPresetId::LcdGrid:
        return "lcd_grid";
    case PostFxPresetId::Fsr1Sharp:
        return "fsr1_sharp";
    case PostFxPresetId::Fsr1Balanced:
        return "fsr1_balanced";
    }
    return "none";
}

PostFxChain build_postfx_preset(PostFxPresetId id, f32 sharpness) {
    const f32 sharp = sanitize_sharpness(sharpness);
    PostFxChain chain{};
    chain.id = id;
    chain.name = postfx_preset_name(id);

    switch (id) {
    case PostFxPresetId::None:
        break;
    case PostFxPresetId::CrtSubtle:
        chain.passes.push_back(PostFxPassDesc{
            .pass_name = "crt_subtle",
            .shader_key = "post_crt",
            .scale_x = 1.0f,
            .scale_y = 1.0f,
            .param0 = 0.22f,
            .param1 = 0.10f,
            .param2 = 0.02f,
            .param3 = 1.05f,
            .requires_linear_input = true,
        });
        break;
    case PostFxPresetId::CrtHeavy:
        chain.passes.push_back(PostFxPassDesc{
            .pass_name = "crt_heavy",
            .shader_key = "post_crt_heavy",
            .scale_x = 1.0f,
            .scale_y = 1.0f,
            .param0 = 0.50f,
            .param1 = 0.28f,
            .param2 = 0.06f,
            .param3 = 1.12f,
            .requires_linear_input = true,
        });
        break;
    case PostFxPresetId::LcdGrid:
        chain.passes.push_back(PostFxPassDesc{
            .pass_name = "lcd_grid",
            .shader_key = "post_lcd",
            .scale_x = 1.0f,
            .scale_y = 1.0f,
            .param0 = 0.35f,
            .param1 = 0.15f,
            .param2 = 1.0f,
            .param3 = 0.0f,
            .requires_linear_input = false,
        });
        break;
    case PostFxPresetId::Fsr1Sharp:
    case PostFxPresetId::Fsr1Balanced: {
        const f32 rcas_strength = id == PostFxPresetId::Fsr1Sharp ? std::max(sharp, 0.50f) : sharp;
        chain.passes.push_back(PostFxPassDesc{
            .pass_name = "fsr1_easu",
            .shader_key = "post_fsr_easu",
            .scale_x = kDefaultFsr1Scale,
            .scale_y = kDefaultFsr1Scale,
            .param0 = 0.0f,
            .param1 = 0.0f,
            .param2 = 0.0f,
            .param3 = 0.0f,
            .requires_linear_input = false,
        });
        chain.passes.push_back(PostFxPassDesc{
            .pass_name = "fsr1_rcas",
            .shader_key = "post_fsr_rcas",
            .scale_x = kDefaultFsr1Scale,
            .scale_y = kDefaultFsr1Scale,
            .param0 = rcas_strength,
            .param1 = 0.0f,
            .param2 = 0.0f,
            .param3 = 0.0f,
            .requires_linear_input = false,
        });
        break;
    }
    }
    return chain;
}

RenderRatePacer::RenderRatePacer(RenderPacingConfig config) noexcept {
    configure(config);
}

void RenderRatePacer::configure(RenderPacingConfig config) noexcept {
    config.sim_hz = sanitize_hz(config.sim_hz, kDefaultSimHz);
    config.present_hz = sanitize_hz(config.present_hz, kDefaultPresentHz);
    config.max_sim_catchup = config.max_sim_catchup > 0u ? config.max_sim_catchup : 1u;
    config_ = config;
    sim_dt_ = 1.0 / config_.sim_hz;
    present_dt_target_ = 1.0 / config_.present_hz;
}

void RenderRatePacer::reset() noexcept {
    sim_accum_ = 0.0;
    present_accum_ = 0.0;
}

f64 RenderRatePacer::interp_alpha() const noexcept {
    if (!std::isfinite(sim_dt_) || sim_dt_ <= 0.0 || !std::isfinite(sim_accum_)) return 0.0;
    return std::clamp(sim_accum_ / sim_dt_, 0.0, 1.0);
}

RenderPacingStep RenderRatePacer::advance(f64 elapsed_seconds) noexcept {
    RenderPacingStep step{};
    if (!std::isfinite(elapsed_seconds) || elapsed_seconds <= 0.0) {
        step.interp_alpha = interp_alpha();
        return step;
    }
    const f64 clamped = std::min(elapsed_seconds, kMaxElapsedClampSec);
    sim_accum_ += clamped;
    while (sim_accum_ >= sim_dt_ && step.sim_ticks < config_.max_sim_catchup) {
        sim_accum_ -= sim_dt_;
        ++step.sim_ticks;
    }
    if (sim_accum_ >= sim_dt_) {
        sim_accum_ = std::fmod(sim_accum_, sim_dt_);
    }

    if (config_.mode == PresentRateMode::FixedCap) {
        present_accum_ += clamped;
        if (present_accum_ + 1e-9 >= present_dt_target_) {
            step.should_present = true;
            step.present_dt = present_accum_;
            present_accum_ = std::fmod(present_accum_, present_dt_target_);
        }
    } else {
        step.should_present = true;
        step.present_dt = clamped;
        present_accum_ = 0.0;
    }

    step.interp_alpha = interp_alpha();
    return step;
}

} // namespace client
