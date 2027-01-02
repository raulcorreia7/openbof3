#include "visual_fx_internal.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

namespace {

constexpr f32 kMinPulseDurationSec = 0.01f;
constexpr f32 kPulseProgressFloor = 0.001f;
constexpr f32 kPulseIntensityMax = kMaxBattleWavePeakIntensity;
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

constexpr CascadeLayerTuning kBeamTuning{ParticleKind::LightBeam, 0.022f, 0.012f, 0.12f, 0.34f, 0.13f, -0.16f, 1.8f};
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
    const ParticleEmitParams particles{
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
        .sampled_cue = motif.primary.sampled_cue,
    };
    return pool.EmitCue(particles, motif.anchor.view_z);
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
    const bool casts_shadow = motif.luminance == VisualLuminanceTier::ElementalGlow ||
                              motif.luminance == VisualLuminanceTier::RadiantUltimate;
    const LocalLightSlot slot{
        .position = Vec3{motif.anchor.norm_x * m_viewport_w, motif.anchor.norm_y * m_viewport_h, motif.anchor.view_z},
        .radius = radius * (m_viewport_h / kDefaultVisualViewportH),
        .linear_color = vfx::Rgb24ToLinearVec3(rgb),
        .intensity = peak,
        .remaining_sec = duration,
        .duration_sec = duration,
        .source_id = impulse_id,
        .priority = LightPriorityTier::SecondaryAccent,
        .casts_shadow = casts_shadow,
        .frame_owned = false,
        .active = true,
        .sampled_cue = motif.primary.sampled_cue,
    };
    return SubmitLocalLight(slot) ? impulse_id : 0u;
}

VisualDispatchResult VisualFxSystem::Dispatch(const VisualMotifDesc& motif, WeatherParticlePool& pool,
                                              VisualDispatchGates gates) noexcept {
    if (m_policy.vanilla_disabled || !motif.anchor.in_view) return {};
    VisualDispatchResult res{};
    if (gates.allow_particles) {
        if (motif.emit_primary) res.emitted_particles += pool.EmitCue(motif.primary, motif.anchor.view_z);
        if (motif.emit_secondary) res.emitted_particles += pool.EmitCue(motif.secondary, motif.anchor.view_z);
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
        .sampled_cue = pulse.sampled_cue,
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

static void ClearActiveSlots(auto& slots, usize& count, auto member) noexcept {
    for (auto& slot : slots) {
        if (!slot.active || !(slot.*member)) continue;
        slot = {};
        --count;
    }
}

void VisualFxSystem::ClearFrameLocalLights() noexcept {
    ClearActiveSlots(m_local_lights, m_local_light_count, &LocalLightSlot::frame_owned);
}

void VisualFxSystem::ClearSampledCues() noexcept {
    ClearActiveSlots(m_local_lights, m_local_light_count, &LocalLightSlot::sampled_cue);
    ClearActiveSlots(m_impact_pulses, m_active_pulse_count, &ImpactPulse::sampled_cue);
}

bool VisualFxSystem::HasTimedLocalLights() const noexcept {
    if (m_local_light_count == 0u) return false;
    return std::ranges::any_of(m_local_lights,
                               [](const LocalLightSlot& slot) { return slot.active && slot.duration_sec > 0.0f; });
}

bool VisualFxSystem::SubmitLocalLight(const LocalLightSlot& light) noexcept {
    if (m_policy.vanilla_disabled || !light.active || light.intensity <= 0.0f || light.radius <= 0.0f) return false;
    if (light.source_id != 0u) {
        for (LocalLightSlot& slot : m_local_lights) {
            if (slot.active && slot.source_id == light.source_id && slot.priority == light.priority &&
                slot.frame_owned == light.frame_owned) {
                slot = light;
                return true;
            }
        }
    }
    usize empty_idx = m_local_lights.size();
    usize weakest_accent_idx = m_local_lights.size();
    f32 weakest_accent_intensity = 0.0f;
    usize weakest_world_idx = m_local_lights.size();
    f32 weakest_world_intensity = 0.0f;
    for (usize i = 0u; i < m_local_lights.size(); ++i) {
        const LocalLightSlot& slot = m_local_lights[i];
        if (!slot.active) {
            if (empty_idx == m_local_lights.size()) empty_idx = i;
            continue;
        }
        if (slot.priority == LightPriorityTier::SecondaryAccent) {
            if (weakest_accent_idx == m_local_lights.size() || slot.intensity < weakest_accent_intensity) {
                weakest_accent_idx = i;
                weakest_accent_intensity = slot.intensity;
            }
        } else {
            if (weakest_world_idx == m_local_lights.size() || slot.intensity < weakest_world_intensity) {
                weakest_world_idx = i;
                weakest_world_intensity = slot.intensity;
            }
        }
    }
    if (empty_idx < m_local_lights.size()) {
        m_local_lights[empty_idx] = light;
        ++m_local_light_count;
        return true;
    }
    if (light.priority == LightPriorityTier::PersistentWorld) {
        if (weakest_accent_idx < m_local_lights.size()) {
            m_local_lights[weakest_accent_idx] = light;
            return true;
        }
        if (weakest_world_idx < m_local_lights.size() && light.intensity > weakest_world_intensity) {
            m_local_lights[weakest_world_idx] = light;
            return true;
        }
        return false;
    }
    if (weakest_accent_idx < m_local_lights.size() && light.intensity > weakest_accent_intensity) {
        m_local_lights[weakest_accent_idx] = light;
        return true;
    }
    return false;
}

void VisualFxSystem::ClearShadowCasters() noexcept {
    m_shadow_casters.clear();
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
    try {
        if (m_shadow_casters.empty()) m_shadow_casters.reserve(kInitialShadowCasterReserve);
        m_shadow_casters.push_back(caster);
        ++m_shadow_caster_count;
        return true;
    } catch (...) {
        return false;
    }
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

void FlashSafetyGovernor::PruneExpired(f64 wall_clock_sec) noexcept {
    usize write_idx = 0u;
    for (usize i = 0u; i < m_count; ++i) {
        const f64 elapsed = wall_clock_sec - m_timestamps[i];
        if (elapsed >= 0.0 && elapsed < kFlashWindowSec) {
            m_timestamps[write_idx++] = m_timestamps[i];
        }
    }
    m_count = write_idx;
}

FlashDecision FlashSafetyGovernor::TryApprove(const FlashRequest& req) noexcept {
    PruneExpired(req.wall_clock_sec);
    if (req.flash_reduction || req.intensity <= 0.0f) {
        return FlashDecision{.allowed = false, .flashes_in_window = m_count};
    }
    if (m_count >= kMaxFlashesPerSecond) {
        return FlashDecision{.allowed = false, .flashes_in_window = m_count};
    }
    m_timestamps[m_count++] = req.wall_clock_sec;
    return FlashDecision{
        .allowed = true,
        .clamped_intensity = std::clamp(req.intensity, 0.0f, kMaxBattleWavePeakIntensity),
        .clamped_area_ratio = std::clamp(req.screen_area_ratio, 0.0f, kMaxSafeFlashAreaRatio),
        .flashes_in_window = m_count,
    };
}

usize FlashSafetyGovernor::FlashesInWindow(f64 wall_clock_sec) const noexcept {
    usize count = 0u;
    for (usize i = 0u; i < m_count; ++i) {
        const f64 elapsed = wall_clock_sec - m_timestamps[i];
        if (elapsed >= 0.0 && elapsed < kFlashWindowSec) {
            ++count;
        }
    }
    return count;
}

void FlashSafetyGovernor::Reset() noexcept {
    m_timestamps = {};
    m_count = 0u;
}

namespace {

constexpr f32 kShakeNoiseFreqHz = 18.0f;
constexpr f32 kShakeAxisPhaseOffset = 31.7f;
constexpr u32 kShakeSeedX = 0x27D4EB2Du;
constexpr u32 kShakeSeedY = 0x165667B1u;

constexpr u32 kHashShiftHigh = 16u;
constexpr u32 kHashShiftMid = 15u;
constexpr u32 kHashMulA = 0x7FEB352Du;
constexpr u32 kHashMulB = 0x846CA68Bu;
constexpr u32 kHashLow16Mask = 0xFFFFu;
constexpr f32 kHashHalfRange = 32767.5f;
constexpr f32 kPerlinFadeA = 6.0f;
constexpr f32 kPerlinFadeB = 15.0f;
constexpr f32 kPerlinFadeC = 10.0f;
constexpr f32 kMsPerSec = 1000.0f;
constexpr u8 kNoActivePriority = 255u;

[[nodiscard]] f32 Gradient1D(i32 lattice, u32 seed) noexcept {
    u32 h = static_cast<u32>(lattice) ^ seed;
    h ^= h >> kHashShiftHigh;
    h *= kHashMulA;
    h ^= h >> kHashShiftMid;
    h *= kHashMulB;
    h ^= h >> kHashShiftHigh;
    const f32 unit = static_cast<f32>(h & kHashLow16Mask) / kHashHalfRange;
    return unit - 1.0f;
}

[[nodiscard]] f32 Perlin1D(f32 x, u32 seed) noexcept {
    const f32 floor_f = std::floor(x);
    const i32 i0 = static_cast<i32>(floor_f);
    const f32 t = x - floor_f;
    const f32 fade = t * t * t * (t * (t * kPerlinFadeA - kPerlinFadeB) + kPerlinFadeC);
    const f32 g0 = Gradient1D(i0, seed) * t;
    const f32 g1 = Gradient1D(i0 + 1, seed) * (t - 1.0f);
    return std::clamp((g0 + fade * (g1 - g0)) * 2.0f, -1.0f, 1.0f);
}

constexpr f32 kFatigueChargePerMs = 0.00045f;
constexpr f32 kFatigueRecoveryPerMs = 0.00030f;
constexpr f32 kMaxFatigueAttenuation = 0.55f;

// clang-format off
constexpr std::array<HapticCueDef, kHapticCueCount> kHapticCueTable = {{
    {.kind = HapticCueKind::UiTick,
     .priority = HapticPriority::P2_Ui,
     .cooldown_ms = 45.0f,
     .step_count = 1u,
     .steps = {{
         {.low = 0.0f, .high = 0.25f, .trigger_l = 0.0f, .trigger_r = 0.0f, .duration_ms = kHapticQuantumMs},
     }}},
    {.kind = HapticCueKind::LightHit,
     .priority = HapticPriority::P1_Impact,
     .cooldown_ms = kHapticMinLfCooldownMs,
     .step_count = 2u,
     .steps = {{
         {.low = 0.35f, .high = 0.55f, .trigger_l = 0.20f, .trigger_r = 0.20f, .duration_ms = kErmSafeLowDurationMs},
         {.low = 0.0f, .high = 0.20f, .trigger_l = 0.0f, .trigger_r = 0.0f, .duration_ms = kHapticQuantumMs},
     }}},
    {.kind = HapticCueKind::HeavyHit,
     .priority = HapticPriority::P1_Impact,
     .cooldown_ms = 120.0f,
     .step_count = 3u,
     .steps = {{
         {.low = 0.75f, .high = 0.65f, .trigger_l = 0.45f, .trigger_r = 0.45f, .duration_ms = 50.1f},
         {.low = 0.45f, .high = 0.35f, .trigger_l = 0.20f, .trigger_r = 0.20f, .duration_ms = kErmSafeLowDurationMs},
         {.low = 0.0f, .high = 0.15f, .trigger_l = 0.0f, .trigger_r = 0.0f, .duration_ms = kHapticQuantumMs},
     }}},
    {.kind = HapticCueKind::CritImpact,
     .priority = HapticPriority::P0_Critical,
     .cooldown_ms = 150.0f,
     .step_count = 3u,
     .steps = {{
         {.low = 0.95f, .high = 0.90f, .trigger_l = 0.70f, .trigger_r = 0.70f, .duration_ms = 50.1f},
         {.low = 0.65f, .high = 0.55f, .trigger_l = 0.35f, .trigger_r = 0.35f, .duration_ms = 50.1f},
         {.low = 0.30f, .high = 0.25f, .trigger_l = 0.0f, .trigger_r = 0.0f, .duration_ms = kErmSafeLowDurationMs},
     }}},
    {.kind = HapticCueKind::HealPulse,
     .priority = HapticPriority::P2_Ui,
     .cooldown_ms = 80.0f,
     .step_count = 2u,
     .steps = {{
         {.low = 0.0f, .high = 0.30f, .trigger_l = 0.15f, .trigger_r = 0.15f, .duration_ms = 33.4f},
         {.low = 0.0f, .high = 0.18f, .trigger_l = 0.0f, .trigger_r = 0.0f, .duration_ms = 33.4f},
     }}},
    {.kind = HapticCueKind::RegenMote,
     .priority = HapticPriority::P3_Ambient,
     .cooldown_ms = 60.0f,
     .step_count = 1u,
     .steps = {{
         {.low = 0.0f, .high = 0.14f, .trigger_l = 0.0f, .trigger_r = 0.0f, .duration_ms = kHapticQuantumMs},
     }}},
    {.kind = HapticCueKind::TransformShift,
     .priority = HapticPriority::P0_Critical,
     .cooldown_ms = kHapticTransformShiftCooldownMs,
     .step_count = 6u,
     .steps = {{
         {.low = 0.0f, .high = 0.20f, .trigger_l = 0.10f, .trigger_r = 0.10f, .duration_ms = 33.4f},
         {.low = 0.25f, .high = 0.32f, .trigger_l = 0.18f, .trigger_r = 0.18f, .duration_ms = kErmSafeLowDurationMs},
         {.low = 0.42f, .high = 0.46f, .trigger_l = 0.28f, .trigger_r = 0.28f, .duration_ms = kErmSafeLowDurationMs},
         {.low = 0.60f, .high = 0.62f, .trigger_l = 0.40f, .trigger_r = 0.40f, .duration_ms = 50.1f},
         {.low = 0.78f, .high = 0.78f, .trigger_l = 0.55f, .trigger_r = 0.55f, .duration_ms = 50.1f},
         {.low = 0.92f, .high = 0.92f, .trigger_l = 0.65f, .trigger_r = 0.65f, .duration_ms = 66.8f},
     }}},
    {.kind = HapticCueKind::TransformRevert,
     .priority = HapticPriority::P1_Impact,
     .cooldown_ms = kHapticTransformRevertCooldownMs,
     .step_count = 4u,
     .steps = {{
         {.low = 0.65f, .high = 0.55f, .trigger_l = 0.30f, .trigger_r = 0.30f, .duration_ms = 50.1f},
         {.low = 0.42f, .high = 0.38f, .trigger_l = 0.15f, .trigger_r = 0.15f, .duration_ms = kErmSafeLowDurationMs},
         {.low = 0.22f, .high = 0.22f, .trigger_l = 0.0f, .trigger_r = 0.0f, .duration_ms = kErmSafeLowDurationMs},
         {.low = 0.0f, .high = 0.12f, .trigger_l = 0.0f, .trigger_r = 0.0f, .duration_ms = kHapticQuantumMs},
     }}},
}};
// clang-format on

} // namespace

void KinestheticsState::TriggerHitstop(HitstopTier tier, bool hitstop_enabled) noexcept {
    if (!hitstop_enabled || tier == HitstopTier::None) return;
    f32 add_ms = HitstopDurationMs(tier);
    if (tier == HitstopTier::Light) {
        const f32 budget_left = std::max(0.0f, kHitstopLightComboCapMs - m_light_combo_accum_ms);
        add_ms = std::min(add_ms, budget_left);
        m_light_combo_accum_ms += add_ms;
    }
    AddHitstopMs(add_ms, hitstop_enabled);
}

void KinestheticsState::AddHitstopMs(f32 duration_ms, bool hitstop_enabled) noexcept {
    if (!hitstop_enabled || duration_ms <= 0.0f) return;
    m_hitstop_remaining_ms = std::min(kMaxHitstopMs, m_hitstop_remaining_ms + duration_ms);
}

void KinestheticsState::AddTrauma(const TraumaShakeRequest& req) noexcept {
    if (req.amount <= 0.0f) return;
    const f32 dist = std::max(0.0f, req.distance);
    const f32 falloff = std::max(0.0f, req.distance_falloff);
    const f32 dist_scale = 1.0f / (1.0f + dist * falloff);
    m_trauma = std::clamp(m_trauma + (req.amount * dist_scale), 0.0f, 1.0f);
    m_grounded_bias = req.grounded_hit;
}

void KinestheticsState::Step(f32 dt_sec) noexcept {
    if (dt_sec <= 0.0f) return;
    m_hitstop_remaining_ms = std::max(0.0f, m_hitstop_remaining_ms - (dt_sec * kMsPerSec));
    if (m_hitstop_remaining_ms <= 0.0f) {
        m_light_combo_accum_ms = 0.0f;
    }
    m_noise_time_sec += dt_sec;
    m_trauma = std::max(0.0f, m_trauma - (kDefaultTraumaDecayPerSec * dt_sec));
}

TraumaShakeOutput KinestheticsState::EvaluateShake(f32 screen_shake_scale, bool reduced_motion,
                                                   f32 max_offset_px) const noexcept {
    if (reduced_motion || screen_shake_scale <= 0.0f || m_trauma <= 0.0f || max_offset_px <= 0.0f) {
        return TraumaShakeOutput{.offset_px = Vec2{0.0f, 0.0f}, .trauma = m_trauma, .shake_intensity = 0.0f};
    }
    const f32 shake = m_trauma * m_trauma * std::clamp(screen_shake_scale, 0.0f, 1.0f);
    const f32 sample_t = m_noise_time_sec * kShakeNoiseFreqHz;
    const f32 nx = Perlin1D(sample_t, kShakeSeedX);
    const f32 ny = Perlin1D(sample_t + kShakeAxisPhaseOffset, kShakeSeedY);
    const f32 y_bias = m_grounded_bias ? kGroundedVerticalShakeBias : 1.0f;
    const f32 ox = std::clamp(nx * shake * max_offset_px, -max_offset_px, max_offset_px);
    const f32 oy = std::clamp(ny * shake * max_offset_px * y_bias, -max_offset_px, max_offset_px);
    return TraumaShakeOutput{.offset_px = Vec2{ox, oy}, .trauma = m_trauma, .shake_intensity = shake};
}

void KinestheticsState::Reset() noexcept {
    m_hitstop_remaining_ms = 0.0f;
    m_light_combo_accum_ms = 0.0f;
    m_trauma = 0.0f;
    m_noise_time_sec = 0.0f;
    m_grounded_bias = true;
}

const HapticCueDef& ResolveHapticCueDef(HapticCueKind kind) noexcept {
    const usize idx = core::ToIndex(kind);
    return idx < kHapticCueTable.size() ? kHapticCueTable[idx] : kHapticCueTable[0];
}

bool HapticFeedbackMixer::Trigger(HapticCueKind kind, f32 intensity) noexcept {
    if (!m_config.enabled || m_config.master_strength <= 0.0f || intensity <= 0.0f) return false;
    const usize idx = core::ToIndex(kind);
    if (idx >= kHapticCueCount || m_cooldowns_ms[idx] > 0.0f) return false;
    const HapticCueDef& def = ResolveHapticCueDef(kind);
    if (def.priority == HapticPriority::P3_Ambient && m_ambient_duck_remaining_ms > 0.0f) return false;

    usize slot = m_voices.size();
    usize lowest_idx = 0u;
    u8 lowest_prio = 0u;
    for (usize i = 0u; i < m_voices.size(); ++i) {
        if (!m_voices[i].active) {
            slot = i;
            break;
        }
        const u8 prio = std::to_underlying(m_voices[i].priority);
        if (prio >= lowest_prio) {
            lowest_prio = prio;
            lowest_idx = i;
        }
    }
    if (slot >= m_voices.size()) {
        if (std::to_underlying(def.priority) > lowest_prio) return false;
        slot = lowest_idx;
    }
    m_voices[slot] = ActiveVoice{
        .kind = kind,
        .priority = def.priority,
        .intensity = std::clamp(intensity, 0.0f, 1.0f),
        .step_index = 0u,
        .step_elapsed_ms = 0.0f,
        .active = true,
    };
    m_cooldowns_ms[idx] = def.cooldown_ms;
    if (def.priority == HapticPriority::P0_Critical || def.priority == HapticPriority::P1_Impact) {
        m_ambient_duck_remaining_ms = kHapticAmbientDuckBufferMs;
    }
    return true;
}

void HapticFeedbackMixer::AdvanceVoices(f32 dt_ms) noexcept {
    if (dt_ms <= 0.0f) return;
    for (ActiveVoice& voice : m_voices) {
        if (!voice.active) continue;
        const HapticCueDef& def = ResolveHapticCueDef(voice.kind);
        voice.step_elapsed_ms += dt_ms;
        while (voice.active && voice.step_index < def.step_count &&
               voice.step_elapsed_ms >= def.steps[voice.step_index].duration_ms) {
            voice.step_elapsed_ms -= def.steps[voice.step_index].duration_ms;
            ++voice.step_index;
            if (voice.step_index >= def.step_count) {
                voice.active = false;
            }
        }
    }
}

HapticFeedbackMixer::MixedChannels HapticFeedbackMixer::MixActiveVoices() noexcept {
    u8 best_prio = kNoActivePriority;
    for (const ActiveVoice& voice : m_voices) {
        if (!voice.active) continue;
        if (voice.priority == HapticPriority::P0_Critical || voice.priority == HapticPriority::P1_Impact) {
            m_ambient_duck_remaining_ms = kHapticAmbientDuckBufferMs;
        }
    }
    for (const ActiveVoice& voice : m_voices) {
        if (!voice.active) continue;
        if (voice.priority == HapticPriority::P3_Ambient && m_ambient_duck_remaining_ms > 0.0f) continue;
        best_prio = std::min(best_prio, std::to_underlying(voice.priority));
    }
    if (best_prio == kNoActivePriority) return {};

    MixedChannels out{};
    for (const ActiveVoice& voice : m_voices) {
        if (!voice.active || std::to_underlying(voice.priority) != best_prio) continue;
        const HapticCueDef& def = ResolveHapticCueDef(voice.kind);
        if (voice.step_index >= def.step_count) continue;
        const HapticStep& s = def.steps[voice.step_index];
        const f32 safe_low = (s.duration_ms < kErmMinLowDurationMs) ? 0.0f : s.low;
        out.low = std::max(out.low, safe_low * voice.intensity);
        out.high = std::max(out.high, s.high * voice.intensity);
        out.trig_l = std::max(out.trig_l, s.trigger_l * voice.intensity);
        out.trig_r = std::max(out.trig_r, s.trigger_r * voice.intensity);
        out.any = true;
    }
    return out;
}

HapticMotorFrame HapticFeedbackMixer::Step(f32 dt_ms) noexcept {
    const f32 step_ms = std::max(0.0f, dt_ms);
    for (f32& cd : m_cooldowns_ms) {
        cd = std::max(0.0f, cd - step_ms);
    }
    m_ambient_duck_remaining_ms = std::max(0.0f, m_ambient_duck_remaining_ms - step_ms);

    if (!m_config.enabled || m_config.master_strength <= 0.0f) {
        m_voices = {};
        const bool emit_stop = m_was_active;
        m_was_active = false;
        return HapticMotorFrame{.is_stop_frame = emit_stop, .active = false};
    }

    MixedChannels mix = MixActiveVoices();
    AdvanceVoices(step_ms);

    if (!mix.any) {
        m_fatigue_load = std::max(0.0f, m_fatigue_load - (step_ms * kFatigueRecoveryPerMs));
        m_fatigue_gain = m_config.fatigue_governor_enabled ? (1.0f - kMaxFatigueAttenuation * m_fatigue_load) : 1.0f;
        const bool emit_stop = m_was_active;
        m_was_active = false;
        return HapticMotorFrame{.is_stop_frame = emit_stop, .active = false};
    }

    const f32 gain = std::clamp(m_config.master_strength, 0.0f, 1.0f) * m_fatigue_gain;
    f32 low = std::clamp(mix.low * gain, 0.0f, 1.0f);
    f32 high = std::clamp(mix.high * gain, 0.0f, 1.0f);
    f32 trig_l = std::clamp(mix.trig_l * gain, 0.0f, 1.0f);
    f32 trig_r = std::clamp(mix.trig_r * gain, 0.0f, 1.0f);

    if (!m_config.has_trigger_motors) {
        high = std::min(1.0f, high + std::max(trig_l, trig_r) * kHapticTriggerFoldGain);
        trig_l = 0.0f;
        trig_r = 0.0f;
    }

    const f32 energy = std::max(low, high);
    m_fatigue_load = std::clamp(m_fatigue_load + (energy * step_ms * kFatigueChargePerMs), 0.0f, 1.0f);
    m_fatigue_gain = m_config.fatigue_governor_enabled ? (1.0f - kMaxFatigueAttenuation * m_fatigue_load) : 1.0f;
    m_was_active = true;

    return HapticMotorFrame{
        .low_u16 = NormalizeHapticToU16(low),
        .high_u16 = NormalizeHapticToU16(high),
        .trigger_l_u16 = NormalizeHapticToU16(trig_l),
        .trigger_r_u16 = NormalizeHapticToU16(trig_r),
        .is_stop_frame = false,
        .active = true,
    };
}

void HapticFeedbackMixer::Reset() noexcept {
    m_voices = {};
    m_cooldowns_ms = {};
    m_ambient_duck_remaining_ms = 0.0f;
    m_fatigue_load = 0.0f;
    m_fatigue_gain = 1.0f;
    m_was_active = false;
}

} // namespace client
