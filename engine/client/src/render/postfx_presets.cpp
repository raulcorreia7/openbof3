#include <engine/client/postfx_presets.hpp>

#include <algorithm>
#include <cmath>

namespace client {
namespace {

inline constexpr f64 kDefaultSimHz = 60.0;
inline constexpr f64 kDefaultPresentHz = 120.0;
inline constexpr f64 kMaxElapsedClampSec = 0.5;
inline constexpr f32 kDefaultFsr1Scale = 1.0f;

[[nodiscard]] f64 SanitizeHz(f64 hz, f64 fallback) noexcept {
    return (std::isfinite(hz) && hz > 0.0) ? hz : fallback;
}

[[nodiscard]] f32 SanitizeSharpness(f32 value) noexcept {
    return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.25f;
}

} // namespace

StrView PostfxPresetName(PostFxPresetId id) noexcept {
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

PostFxChain BuildPostfxPreset(PostFxPresetId id, f32 sharpness) {
    const f32 sharp = SanitizeSharpness(sharpness);
    PostFxChain chain{};
    chain.id = id;
    chain.name = PostfxPresetName(id);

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
    Configure(config);
}

void RenderRatePacer::Configure(RenderPacingConfig config) noexcept {
    config.sim_hz = SanitizeHz(config.sim_hz, kDefaultSimHz);
    config.present_hz = SanitizeHz(config.present_hz, kDefaultPresentHz);
    config.max_sim_catchup = config.max_sim_catchup > 0u ? config.max_sim_catchup : 1u;
    m_config = config;
    m_sim_dt = 1.0 / m_config.sim_hz;
    m_present_dt_target = 1.0 / m_config.present_hz;
}

void RenderRatePacer::Reset() noexcept {
    m_sim_accum = 0.0;
    m_present_accum = 0.0;
}

f64 RenderRatePacer::InterpAlpha() const noexcept {
    if (!std::isfinite(m_sim_dt) || m_sim_dt <= 0.0 || !std::isfinite(m_sim_accum)) return 0.0;
    return std::clamp(m_sim_accum / m_sim_dt, 0.0, 1.0);
}

RenderPacingStep RenderRatePacer::Advance(f64 elapsed_seconds) noexcept {
    RenderPacingStep step{};
    if (!std::isfinite(elapsed_seconds) || elapsed_seconds <= 0.0) {
        step.interp_alpha = InterpAlpha();
        return step;
    }
    const f64 clamped = std::min(elapsed_seconds, kMaxElapsedClampSec);
    m_sim_accum += clamped;
    while (m_sim_accum >= m_sim_dt && step.sim_ticks < m_config.max_sim_catchup) {
        m_sim_accum -= m_sim_dt;
        ++step.sim_ticks;
    }
    if (m_sim_accum >= m_sim_dt) {
        m_sim_accum = std::fmod(m_sim_accum, m_sim_dt);
    }

    if (m_config.mode == PresentRateMode::FixedCap) {
        m_present_accum += clamped;
        if (m_present_accum + 1e-9 >= m_present_dt_target) {
            step.should_present = true;
            step.present_dt = m_present_accum;
            m_present_accum = std::fmod(m_present_accum, m_present_dt_target);
        }
    } else {
        step.should_present = true;
        step.present_dt = clamped;
        m_present_accum = 0.0;
    }

    step.interp_alpha = InterpAlpha();
    return step;
}

} // namespace client
