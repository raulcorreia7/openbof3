#include "visual_fx_internal.hpp"

#include <algorithm>

namespace client {

namespace {

constexpr f32 kMinPulseDurationSec = 0.01f;
constexpr f32 kPulseProgressFloor = 0.001f;
constexpr f32 kPulseIntensityMax = 0.55f;
constexpr f32 kPulseRadiusMin = 12.0f;
constexpr f32 kPulseRadiusMax = 160.0f;

constexpr f32 kMinPresetImpulseScale = 0.01f;
constexpr f32 kMinCustomImpulsePeak = 0.01f;
constexpr f32 kFallbackImpulseRadius = 42.0f;
constexpr f32 kFallbackImpulsePeakBase = 0.16f;
constexpr f32 kFallbackImpulseDurationSec = 0.22f;
constexpr f32 kMinCustomImpulseRadius = 28.0f;

struct CascadeLayerTuning {
    ParticleKind kind;
    f32 spread_x;
    f32 spread_y;
    f32 speed;
    f32 life_sec;
    f32 cone_half_angle_rad;
    f32 gravity;
    f32 drag;
};

constexpr CascadeLayerTuning kBeamTuning{ParticleKind::LightBeam, 0.032f, 0.016f, 0.12f, 0.34f, 0.18f, -0.16f, 1.8f};
constexpr CascadeLayerTuning kGlimmerTuning{
    ParticleKind::StarGlimmer, 0.044f, 0.034f, 0.22f, 0.28f, 0.95f, -0.18f, 2.8f};
constexpr f32 kGlimmerEmissiveScale = 0.90f;
constexpr f32 kGlimmerAlpha = 0.76f;

struct CascadeLayerSpec {
    CascadeLayerTuning tuning{};
    usize count = 0u;
    f32 size = 1.0f;
    f32 emissive = kDefaultCascadeEmissive;
    f32 alpha_scale = kDefaultBeamAlpha;
};

[[nodiscard]] usize EmitCascadeLayer(const VisualMotifDesc& motif, const CascadeLayerSpec& spec,
                                     WeatherParticlePool& pool) noexcept {
    return pool.Emit(ParticleEmitParams{
        .kind = spec.tuning.kind,
        .layer = ParticleLayer::EffectFront,
        .count = spec.count,
        .origin_x = motif.anchor.norm_x,
        .origin_y = motif.anchor.norm_y,
        .spread_x = spec.tuning.spread_x,
        .spread_y = spec.tuning.spread_y,
        .speed = spec.tuning.speed,
        .size = spec.size,
        .life_sec = spec.tuning.life_sec,
        .emissive = spec.emissive,
        .color_rgb = motif.cascade_pigment.start_rgb,
        .end_color_rgb = motif.cascade_pigment.end_rgb,
        .alpha_scale = spec.alpha_scale,
        .dir_angle_rad = vfx::kUpAngle,
        .cone_half_angle_rad = spec.tuning.cone_half_angle_rad,
        .gravity = spec.tuning.gravity,
        .drag = spec.tuning.drag,
        .world_anchored = motif.cascade_world_anchored,
        .animated_lifetime = motif.cascade_animated_lifetime,
    });
}

[[nodiscard]] usize EmitCascade(const VisualMotifDesc& motif, WeatherParticlePool& pool) noexcept {
    usize emitted = 0u;
    if (motif.beam_count > 0u) {
        emitted += EmitCascadeLayer(
            motif, {kBeamTuning, motif.beam_count, motif.beam_size, motif.cascade_emissive, motif.beam_alpha}, pool);
    }
    if (motif.glimmer_count > 0u) {
        emitted += EmitCascadeLayer(motif,
                                    {kGlimmerTuning, motif.glimmer_count, motif.glimmer_size,
                                     motif.cascade_emissive * kGlimmerEmissiveScale, kGlimmerAlpha},
                                    pool);
    }
    return emitted;
}

} // namespace

void VisualFxSystem::SetPolicy(const VisualFxPolicy& policy) noexcept {
    m_policy = policy;
    if (m_policy.vanilla_disabled) {
        ClearImpactPulses();
        ClearLocalLights();
        ClearShadowCasters();
    }
}

void VisualFxSystem::SetViewportSize(f32 width, f32 height) noexcept {
    m_viewport_w = std::max(kDefaultVisualViewportW, width);
    m_viewport_h = std::max(kDefaultVisualViewportH, height);
}

VisualViewportCoord VisualFxSystem::MapScreen(f32 screen_x, f32 screen_y) const noexcept {
    return MapScreenToVisualCoord(screen_x, screen_y, m_viewport_w, m_viewport_h);
}

u32 VisualFxSystem::DispatchMotifImpulse(const VisualMotifDesc& motif) noexcept {
    if (motif.luminance == VisualLuminanceTier::NonLuminous) return 0u;
    f32 radius = 0.0f;
    f32 peak = 0.0f;
    f32 duration = 0.0f;
    u32 rgb = motif.custom_impulse_rgb & vfx::kRgbMask;

    if (motif.use_preset_impulse && motif.preset_impulse_scale > kMinPresetImpulseScale) {
        const f32 clamped_scale = std::min(motif.preset_impulse_scale, vfx::kMaxPresetImpulseScale);
        radius = kFallbackImpulseRadius;
        peak = std::min(kFallbackImpulsePeakBase * clamped_scale, vfx::kMaxCustomImpulsePeak);
        duration = kFallbackImpulseDurationSec;
        rgb = vfx::ImpulsePresetRgb(motif.impulse_preset, motif.custom_impulse_rgb);
    } else if (motif.custom_impulse_peak > kMinCustomImpulsePeak) {
        radius = std::max(kMinCustomImpulseRadius, motif.custom_impulse_radius);
        peak = std::min(motif.custom_impulse_peak, vfx::kMaxCustomImpulsePeak);
        duration = std::clamp(motif.custom_impulse_duration_sec, vfx::kPulseDurationMinSec, vfx::kPulseDurationMaxSec);
    } else {
        return 0u;
    }

    const u32 impulse_id = m_next_impulse_id++;
    const LocalLightSlot slot{
        .position = Vec3{motif.anchor.screen_x, motif.anchor.screen_y, 0.0f},
        .radius = radius,
        .linear_color = vfx::Rgb24ToLinearVec3(rgb),
        .intensity = peak,
        .remaining_sec = duration,
        .duration_sec = duration,
        .source_id = impulse_id,
        .active = true,
    };
    return SubmitLocalLight(slot) ? impulse_id : 0u;
}

VisualDispatchResult VisualFxSystem::Dispatch(const VisualMotifDesc& motif, WeatherParticlePool& pool,
                                              VisualDispatchGates gates) noexcept {
    if (m_policy.vanilla_disabled || !motif.anchor.in_view) return {};
    VisualDispatchResult res{};
    if (gates.allow_particles) {
        if (motif.emit_primary && motif.primary.count > 0u) res.emitted_particles += pool.Emit(motif.primary);
        if (motif.emit_secondary && motif.secondary.count > 0u) res.emitted_particles += pool.Emit(motif.secondary);
    }
    if (m_policy.flash_reduction) return res;
    if (gates.allow_particles && !m_policy.reduced_motion) res.emitted_particles += EmitCascade(motif, pool);
    if (gates.allow_impulses) res.impulse_id = DispatchMotifImpulse(motif);
    if (gates.allow_waves && !m_policy.reduced_motion && motif.trigger_wave &&
        motif.wave.intensity > vfx::kMinPulseIntensity) {
        res.wave_triggered = TriggerImpactPulse(motif.wave);
    }
    return res;
}

bool VisualFxSystem::TriggerImpactPulse(const ImpactPulseDesc& pulse) noexcept {
    if (m_policy.vanilla_disabled || pulse.intensity <= vfx::kMinPulseIntensity ||
        pulse.duration_sec <= kMinPulseDurationSec) {
        return false;
    }
    usize target = m_impact_pulses.size();
    f32 max_prog = -1.0f;
    usize evict = 0u;
    for (usize i = 0u; i < m_impact_pulses.size(); ++i) {
        if (!m_impact_pulses[i].active) {
            target = i;
            break;
        }
        const f32 prog =
            m_impact_pulses[i].elapsed_sec / std::max(kPulseProgressFloor, m_impact_pulses[i].duration_sec);
        if (prog > max_prog) {
            max_prog = prog;
            evict = i;
        }
    }
    if (target >= m_impact_pulses.size()) {
        target = evict;
    } else {
        ++m_active_pulse_count;
    }
    const f32 duration = std::clamp(pulse.duration_sec, vfx::kPulseDurationMinSec, vfx::kPulseDurationMaxSec);
    m_impact_pulses[target] = ImpactPulse{
        .screen_x = pulse.screen_x,
        .screen_y = pulse.screen_y,
        .peak_intensity = std::clamp(pulse.intensity, 0.0f, kPulseIntensityMax),
        .current_intensity = 0.0f,
        .radius = std::clamp(pulse.radius, kPulseRadiusMin, kPulseRadiusMax),
        .elapsed_sec = 0.0f,
        .duration_sec = duration,
        .attack_sec = std::clamp(pulse.attack_sec, 0.0f, duration),
        .decay_power = std::clamp(pulse.decay_power, vfx::kPulseDecayPowerMin, vfx::kPulseDecayPowerMax),
        .color_rgb = pulse.color_rgb & vfx::kRgbMask,
        .shockwave = pulse.shockwave,
        .active = true,
    };
    return true;
}

void VisualFxSystem::ClearImpactPulses() noexcept {
    m_impact_pulses = {};
    m_active_pulse_count = 0u;
}

void VisualFxSystem::StepLocalLights(f32 dt_sec) noexcept {
    if (m_local_light_count == 0u) return;
    usize active = 0u;
    for (LocalLightSlot& slot : m_local_lights) {
        if (!slot.active) continue;
        if (slot.duration_sec > 0.0f) {
            slot.remaining_sec -= dt_sec;
            if (slot.remaining_sec <= 0.0f) {
                slot = {};
                continue;
            }
        }
        ++active;
    }
    m_local_light_count = active;
}

void VisualFxSystem::Step(f32 dt_sec) noexcept {
    if (dt_sec <= 0.0f) return;
    if (m_policy.vanilla_disabled) {
        ClearImpactPulses();
        ClearLocalLights();
        return;
    }
    if (m_active_pulse_count > 0u) {
        usize active = 0u;
        for (ImpactPulse& pulse : m_impact_pulses) {
            if (!pulse.active) continue;
            pulse.elapsed_sec += dt_sec;
            if (pulse.elapsed_sec >= pulse.duration_sec) {
                pulse = {};
                continue;
            }
            pulse.current_intensity =
                pulse.peak_intensity *
                EvaluateImpactPulseEnvelope(pulse.elapsed_sec, pulse.duration_sec, pulse.attack_sec, pulse.decay_power);
            ++active;
        }
        m_active_pulse_count = active;
    }
    StepLocalLights(dt_sec);
}

bool VisualFxSystem::QueryPeakImpactPulse(ImpactPulse& out) const noexcept {
    if (m_active_pulse_count == 0u) return false;
    bool found = false;
    for (const ImpactPulse& pulse : m_impact_pulses) {
        if (!pulse.active) continue;
        if (!found || pulse.current_intensity > out.current_intensity ||
            (pulse.current_intensity == out.current_intensity && pulse.peak_intensity > out.peak_intensity)) {
            out = pulse;
            found = true;
        }
    }
    return found;
}

void VisualFxSystem::ClearLocalLights() noexcept {
    m_local_lights = {};
    m_local_light_count = 0u;
}

bool VisualFxSystem::SubmitLocalLight(const LocalLightSlot& light) noexcept {
    if (m_policy.vanilla_disabled || !light.active || light.intensity <= 0.0f || light.radius <= 0.0f) return false;
    usize target = m_local_lights.size();
    usize weakest_idx = 0u;
    f32 weakest_intensity = m_local_lights[0].intensity;
    for (usize i = 0u; i < m_local_lights.size(); ++i) {
        if (!m_local_lights[i].active) {
            target = i;
            break;
        }
        if (m_local_lights[i].intensity < weakest_intensity) {
            weakest_intensity = m_local_lights[i].intensity;
            weakest_idx = i;
        }
    }
    if (target < m_local_lights.size()) {
        m_local_lights[target] = light;
        ++m_local_light_count;
        return true;
    }
    if (light.intensity <= weakest_intensity) return false;
    m_local_lights[weakest_idx] = light;
    return true;
}

void VisualFxSystem::ClearShadowCasters() noexcept {
    m_shadow_casters = {};
    m_shadow_caster_count = 0u;
}

bool VisualFxSystem::SubmitShadowCaster(const ShadowCasterDesc& caster) noexcept {
    if (m_policy.vanilla_disabled || !caster.active || caster.radius <= 0.0f) return false;
    for (ShadowCasterDesc& slot : m_shadow_casters) {
        if (slot.active && caster.entity_id != 0u && slot.entity_id == caster.entity_id) {
            slot = caster;
            return true;
        }
    }
    for (ShadowCasterDesc& slot : m_shadow_casters) {
        if (!slot.active) {
            slot = caster;
            ++m_shadow_caster_count;
            return true;
        }
    }
    return false;
}

bool VisualFxSystem::TryConsumeEventSequence(u64 event_seq) noexcept {
    if (event_seq == 0u) return true;
    if (event_seq <= m_last_event_seq) return false;
    m_last_event_seq = event_seq;
    return true;
}

void VisualFxSystem::ClearOnSceneCut() noexcept {
    ClearImpactPulses();
    ClearLocalLights();
    ClearShadowCasters();
    m_last_event_seq = 0u;
}

void VisualFxSystem::Reset() noexcept {
    ClearOnSceneCut();
}

FilteredRumble FilterRumbleOutput(const FeedbackGatePolicy& policy, FeedbackCategory category, f32 low_freq,
                                  f32 high_freq, u32 duration_ms) noexcept {
    if (policy.vanilla || !policy.focused || policy.resimulating || duration_ms == 0u) return {};
    const bool category_enabled = (category == FeedbackCategory::Combat && policy.combat_vib) ||
                                  (category == FeedbackCategory::Field && policy.field_vib) ||
                                  (category == FeedbackCategory::Ui && policy.ui_vib);
    if (!category_enabled) return {};
    const f32 strength = std::clamp(policy.vibration_strength, 0.0f, 1.0f);
    if (strength <= 0.0f) return {};
    const f32 scaled_low = std::clamp(low_freq, 0.0f, 1.0f) * strength;
    const f32 scaled_high = std::clamp(high_freq, 0.0f, 1.0f) * strength;
    if (scaled_low <= 0.0f && scaled_high <= 0.0f) return {};
    return FilteredRumble{
        .low_frequency = scaled_low,
        .high_frequency = scaled_high,
        .duration_ms = duration_ms,
        .active = true,
    };
}

} // namespace client
