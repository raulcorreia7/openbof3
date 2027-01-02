#include "visual_fx_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace client {

namespace {

constexpr f32 kIntensitySubtle = 0.72f;
constexpr f32 kIntensityBalanced = 1.0f;
constexpr f32 kIntensityStrong = 1.28f;
constexpr f32 kCullMarginNorm = 0.06f;
constexpr f32 kMinTrajectoryDistSq = 4.0f;

constexpr f32 kPresenceDrag = 1.6f;
constexpr f32 kPresenceAlpha = 0.62f;
constexpr f32 kPresenceGravity = -0.10f;

struct StreamAccentTuning {
    f32 spread_x;
    f32 spread_y;
    f32 size;
    f32 life_sec;
    f32 alpha_scale;
};

constexpr StreamAccentTuning kBeamAccentTuning{0.044f, 0.024f, 0.84f, 0.28f, 0.36f};
constexpr StreamAccentTuning kElementalAccentTuning{0.08f, 0.055f, 0.60f, 0.26f, 0.60f};
constexpr f32 kStreamSpreadX = 0.085f;
constexpr f32 kStreamSpreadY = 0.065f;
constexpr f32 kStreamSize = 0.68f;
constexpr f32 kStreamLifeSec = 0.32f;
constexpr f32 kStreamAlpha = 0.68f;
constexpr f32 kAccentSpeed = 0.16f;
constexpr f32 kAccentEmissive = 0.74f;
constexpr f32 kAccentGravity = -0.14f;
constexpr f32 kAccentDrag = 2.4f;

constexpr f32 kConeTight = 0.45f;
constexpr f32 kConeWide = 1.15f;
constexpr f32 kConeHalf = 1.57f;

constexpr f32 kDefaultMotifSpeed = 0.36f;
constexpr f32 kDefaultMotifSize = 0.90f;
constexpr f32 kDefaultMotifLifeSec = 0.40f;
constexpr f32 kDefaultMotifDrag = 2.2f;
constexpr f32 kDefaultMotifEmissive = 0.80f;
constexpr usize kDefaultMotifBaseCount = 6u;
constexpr usize kDefaultMotifAccentCount = 4u;
constexpr f32 kDefaultMotifWaveRadius = 48.0f;

constexpr f32 kCustomImpulsePeakScale = 0.18f;
constexpr f32 kCustomImpulseDurationSec = 0.22f;
constexpr f32 kMaxWaveIntensityScale = 1.25f;
constexpr f32 kDefaultWaveDurationSec = 0.26f;

constexpr f32 kCombatMinIntensityInput = 0.25f;
constexpr f32 kCombatMinScale = 0.35f;
constexpr f32 kCombatMaxScale = 1.75f;
constexpr f32 kCombatPrimarySpreadX = 0.036f;
constexpr f32 kCombatPrimarySpreadY = 0.030f;
constexpr f32 kCombatPrimaryAlpha = 0.85f;
constexpr f32 kCombatAccentSpreadX = 0.045f;
constexpr f32 kCombatAccentSpreadY = 0.035f;
constexpr f32 kCombatAccentSpeedScale = 0.65f;
constexpr f32 kCombatAccentSizeScale = 0.85f;
constexpr f32 kCombatAccentLifeScale = 0.90f;
constexpr f32 kCombatAccentEmissiveScale = 0.90f;
constexpr f32 kCombatAccentAlpha = 0.78f;

struct CombatMotifPreset {
    StrView name;
    ParticleKind primary;
    ParticleKind secondary;
    PigmentPair pigment;
    LightImpulsePreset impulse = LightImpulsePreset::Custom;
    VisualLuminanceTier luminance = VisualLuminanceTier::ElementalGlow;
    f32 speed = kDefaultMotifSpeed;
    f32 size = kDefaultMotifSize;
    f32 life_sec = kDefaultMotifLifeSec;
    f32 gravity = 0.0f;
    f32 drag = kDefaultMotifDrag;
    f32 cone_rad = kPiRad;
    f32 emissive = kDefaultMotifEmissive;
    usize base_count = kDefaultMotifBaseCount;
    usize accent_count = kDefaultMotifAccentCount;
    usize beam_count = 0u;
    usize glimmer_count = 2u;
    f32 wave_intensity = 0.0f;
    f32 wave_radius = kDefaultMotifWaveRadius;
    bool velocity_aligned = false;
};

// clang-format off
constexpr std::array<CombatMotifPreset, kCombatMotifCount> kCombatMotifTable = {{
    {.name = "slash_arc", .primary = ParticleKind::SlashArc, .secondary = ParticleKind::ShimmerGlint,
     .pigment = {0xFFF0C8u, 0xE88C3Au}, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.36f, .size = 0.95f, .life_sec = 0.24f, .gravity = 0.15f, .drag = 3.6f, .cone_rad = kConeTight,
     .emissive = 0.65f, .base_count = 3u, .wave_radius = 36.0f, .velocity_aligned = true},
    {.name = "claw_rend", .primary = ParticleKind::ClawRend, .secondary = ParticleKind::ShimmerGlint,
     .pigment = {0xFFE4B8u, 0xDC4828u}, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.42f, .size = 0.90f, .life_sec = 0.26f, .gravity = 0.22f, .drag = 3.8f, .cone_rad = kConeTight,
     .emissive = 0.62f, .base_count = 4u, .accent_count = 3u, .wave_radius = 38.0f, .velocity_aligned = true},
    {.name = "heavy_slam", .primary = ParticleKind::RockDebris, .secondary = ParticleKind::ImpactRing,
     .pigment = {0xE8C888u, 0x7A5430u}, .impulse = LightImpulsePreset::Earth, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.34f, .size = 1.05f, .life_sec = 0.36f, .gravity = 0.85f, .drag = 2.8f, .cone_rad = kConeWide,
     .emissive = 0.48f, .base_count = 5u, .accent_count = 2u, .glimmer_count = 1u, .wave_intensity = 0.28f, .wave_radius = 52.0f},
    {.name = "parry_flash", .primary = ParticleKind::IceShard, .secondary = ParticleKind::StarGlimmer,
     .pigment = {0xE8F6FFu, 0x6CA8E8u}, .impulse = LightImpulsePreset::Ice, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.44f, .size = 0.65f, .life_sec = 0.22f, .gravity = 0.45f, .drag = 4.2f, .cone_rad = kConeTight,
     .emissive = 0.78f, .base_count = 4u, .accent_count = 3u, .wave_intensity = 0.16f, .wave_radius = 34.0f, .velocity_aligned = true},
    {.name = "critical_burst", .primary = ParticleKind::ShimmerGlint, .secondary = ParticleKind::ImpactRing,
     .pigment = {0xFFF6D0u, 0xFF6A28u}, .impulse = LightImpulsePreset::Fire,
     .speed = 0.48f, .size = 0.92f, .life_sec = 0.30f, .gravity = 0.35f, .drag = 3.4f,
     .emissive = 0.92f, .accent_count = 2u, .beam_count = 2u, .glimmer_count = 4u, .wave_intensity = 0.34f, .wave_radius = 58.0f, .velocity_aligned = true},
    {.name = "fire_burst", .primary = ParticleKind::FlameCinder, .secondary = ParticleKind::Ember,
     .pigment = {0xFFE07Au, 0xE83C18u}, .impulse = LightImpulsePreset::Fire,
     .speed = 0.36f, .size = 0.85f, .life_sec = 0.38f, .gravity = -0.28f, .drag = 2.4f,
     .emissive = 0.90f, .beam_count = 1u, .wave_intensity = 0.24f},
    {.name = "inferno_pillar", .primary = ParticleKind::FlameCinder, .secondary = ParticleKind::LightBeam,
     .pigment = {0xFFF098u, 0xD82810u}, .impulse = LightImpulsePreset::Fire, .luminance = VisualLuminanceTier::RadiantUltimate,
     .speed = 0.28f, .size = 1.10f, .life_sec = 0.48f, .gravity = -0.36f, .drag = 1.9f, .cone_rad = kConeTight,
     .emissive = 0.96f, .base_count = 7u, .accent_count = 3u, .beam_count = 4u, .glimmer_count = 4u, .wave_intensity = 0.36f, .wave_radius = 66.0f},
    {.name = "ice_nova", .primary = ParticleKind::IceShard, .secondary = ParticleKind::Snow,
     .pigment = {0xDCF8FFu, 0x389CF0u}, .impulse = LightImpulsePreset::Ice,
     .speed = 0.34f, .size = 0.88f, .life_sec = 0.42f, .gravity = 0.32f, .drag = 2.6f,
     .emissive = 0.84f, .beam_count = 1u, .glimmer_count = 3u, .wave_intensity = 0.24f, .wave_radius = 50.0f, .velocity_aligned = true},
    {.name = "thunder_strike", .primary = ParticleKind::LightningBolt, .secondary = ParticleKind::ArcaneSpark,
     .pigment = {0xFFF4B0u, 0x4C8AFFu}, .impulse = LightImpulsePreset::Thunder, .luminance = VisualLuminanceTier::RadiantUltimate,
     .speed = 0.52f, .size = 1.05f, .life_sec = 0.26f, .gravity = 0.04f, .drag = 3.2f, .cone_rad = kConeTight,
     .emissive = 0.98f, .base_count = 4u, .accent_count = 5u, .beam_count = 2u, .glimmer_count = 3u, .wave_intensity = 0.32f, .wave_radius = 56.0f, .velocity_aligned = true},
    {.name = "wind_cyclone", .primary = ParticleKind::LeafPetal, .secondary = ParticleKind::ShimmerGlint,
     .pigment = {0xCEFFB8u, 0x58C088u}, .impulse = LightImpulsePreset::Wind,
     .speed = 0.40f, .size = 0.82f, .life_sec = 0.44f, .gravity = -0.14f, .drag = 2.0f, .cone_rad = kConeHalf,
     .emissive = 0.78f, .beam_count = 1u, .wave_intensity = 0.18f, .wave_radius = 46.0f, .velocity_aligned = true},
    {.name = "earth_quake", .primary = ParticleKind::RockDebris, .secondary = ParticleKind::DesertSand,
     .pigment = {0xECC47Cu, 0x9C6834u}, .impulse = LightImpulsePreset::Earth,
     .speed = 0.32f, .size = 0.96f, .life_sec = 0.46f, .gravity = 0.56f, .drag = 2.4f, .cone_rad = kConeWide,
     .emissive = 0.70f, .accent_count = 5u, .wave_intensity = 0.30f, .wave_radius = 60.0f},
    {.name = "tidal_surge", .primary = ParticleKind::WaterDroplet, .secondary = ParticleKind::RainSplash,
     .pigment = {0xB8F0FFu, 0x287CE0u}, .impulse = LightImpulsePreset::Ice,
     .speed = 0.36f, .size = 0.90f, .life_sec = 0.40f, .gravity = 0.42f, .cone_rad = kConeWide,
     .emissive = 0.76f, .beam_count = 1u, .wave_intensity = 0.24f, .wave_radius = 52.0f, .velocity_aligned = true},
    {.name = "holy_radiance", .primary = ParticleKind::HolyMote, .secondary = ParticleKind::LightBeam,
     .pigment = {0xFFF8D0u, 0x7CF4B8u}, .impulse = LightImpulsePreset::Holy, .luminance = VisualLuminanceTier::RadiantUltimate,
     .speed = 0.24f, .size = 1.05f, .life_sec = 0.50f, .gravity = -0.22f, .drag = 2.0f,
     .emissive = 0.94f, .accent_count = 2u, .beam_count = 3u, .glimmer_count = 1u, .wave_intensity = 0.28f, .wave_radius = 48.0f},
    {.name = "dark_void", .primary = ParticleKind::VoidWisp, .secondary = ParticleKind::ArcaneSpark,
     .pigment = {0xC898FFu, 0x382068u}, .impulse = LightImpulsePreset::Arcane,
     .speed = 0.26f, .size = 0.94f, .life_sec = 0.46f, .gravity = -0.10f,
     .emissive = 0.82f, .base_count = 5u, .beam_count = 1u, .wave_intensity = 0.22f, .wave_radius = 50.0f},
    {.name = "breath_stream", .primary = ParticleKind::FlameCinder, .secondary = ParticleKind::CrystalSparkle,
     .pigment = {0xFFE48Cu, 0xF05828u}, .impulse = LightImpulsePreset::Fire, .luminance = VisualLuminanceTier::RadiantUltimate,
     .speed = 0.56f, .size = 0.92f, .life_sec = 0.38f, .gravity = -0.08f, .drag = 1.8f, .cone_rad = kConeTight,
     .emissive = 0.92f, .base_count = 8u, .beam_count = 1u, .wave_intensity = 0.26f, .wave_radius = 56.0f, .velocity_aligned = true},
    {.name = "heal_bloom", .primary = ParticleKind::HolyMote, .secondary = ParticleKind::StarGlimmer,
     .pigment = {kOkabeHealRgb, kOkabeRegenEndRgb}, .impulse = LightImpulsePreset::Heal,
     .speed = 0.16f, .size = 0.84f, .life_sec = 0.56f, .gravity = -0.24f, .drag = 1.8f, .cone_rad = kConeWide,
     .emissive = 0.78f, .base_count = 5u, .beam_count = 2u, .glimmer_count = 3u, .wave_radius = 42.0f},
    {.name = "revive_pillar", .primary = ParticleKind::HolyMote, .secondary = ParticleKind::LightBeam,
     .pigment = {0xFFF8D8u, 0x8CE8FFu}, .impulse = LightImpulsePreset::Holy, .luminance = VisualLuminanceTier::RadiantUltimate,
     .speed = 0.20f, .size = 1.15f, .life_sec = 0.62f, .gravity = -0.26f, .drag = 1.6f, .cone_rad = kConeTight,
     .emissive = 0.95f, .base_count = 4u, .accent_count = 4u, .beam_count = 4u, .glimmer_count = 1u, .wave_intensity = 0.28f, .wave_radius = 48.0f},
    {.name = "stat_buff_aura", .primary = ParticleKind::AuraMote, .secondary = ParticleKind::LightBeam,
     .pigment = {0xFFB068u, 0xDC4C28u}, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.18f, .size = 0.80f, .life_sec = 0.48f, .gravity = -0.20f, .drag = 1.8f, .cone_rad = kConeWide,
     .emissive = 0.68f, .base_count = 4u, .accent_count = 2u, .beam_count = 2u, .wave_radius = 38.0f},
    {.name = "ward_barrier", .primary = ParticleKind::AuraMote, .secondary = ParticleKind::LightBeam,
     .pigment = {0x8CE4FFu, 0x5C98E8u}, .impulse = LightImpulsePreset::Ice,
     .speed = 0.14f, .size = 1.00f, .life_sec = 0.52f, .gravity = -0.06f,
     .emissive = 0.82f, .base_count = 4u, .beam_count = 2u, .glimmer_count = 1u, .wave_intensity = 0.16f, .wave_radius = 44.0f},
    {.name = "stance_focus", .primary = ParticleKind::AuraMote, .secondary = ParticleKind::ShimmerGlint,
     .pigment = {0x7CEBFFu, 0x6280E8u}, .impulse = LightImpulsePreset::Arcane, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.20f, .size = 0.78f, .life_sec = 0.44f, .gravity = -0.18f, .drag = 2.0f, .cone_rad = kConeTight,
     .emissive = 0.74f, .base_count = 4u, .accent_count = 3u, .beam_count = 2u, .wave_radius = 40.0f},
    {.name = "venom_cloud", .primary = ParticleKind::VenomBubble, .secondary = ParticleKind::AuraMote,
     .pigment = {kOkabePoisonRgb, kOkabePoisonEndRgb}, .luminance = VisualLuminanceTier::NonLuminous,
     .speed = 0.14f, .size = 0.84f, .life_sec = 0.58f, .gravity = -0.14f, .drag = 1.8f,
     .emissive = 0.0f, .base_count = 5u, .accent_count = 3u, .glimmer_count = 0u, .wave_radius = 36.0f},
    {.name = "status_spiral", .primary = ParticleKind::StatusSpiral, .secondary = ParticleKind::VoidWisp,
     .pigment = {0xC498FFu, 0x624898u}, .impulse = LightImpulsePreset::Arcane, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.18f, .size = 0.90f, .life_sec = 0.52f, .gravity = -0.10f, .drag = 2.0f,
     .emissive = 0.58f, .base_count = 4u, .accent_count = 3u, .glimmer_count = 0u, .wave_radius = 38.0f},
    {.name = "sonic_pulse", .primary = ParticleKind::SoundWave, .secondary = ParticleKind::ImpactRing,
     .pigment = {0xB8F2FFu, 0x7098F0u}, .impulse = LightImpulsePreset::Wind, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.38f, .size = 1.10f, .life_sec = 0.34f, .drag = 2.4f,
     .emissive = 0.72f, .base_count = 3u, .accent_count = 2u, .wave_intensity = 0.26f, .wave_radius = 54.0f},
    {.name = "drain_siphon", .primary = ParticleKind::VoidWisp, .secondary = ParticleKind::HolyMote,
     .pigment = {0xE2A4FFu, 0x8CF4C8u}, .impulse = LightImpulsePreset::Arcane,
     .speed = 0.46f, .size = 0.78f, .life_sec = 0.40f, .gravity = -0.06f, .cone_rad = kConeTight,
     .base_count = 5u, .wave_intensity = 0.16f, .wave_radius = 44.0f, .velocity_aligned = true},
    {.name = "transform_shift", .primary = ParticleKind::AuraMote, .secondary = ParticleKind::LightBeam,
     .pigment = {0xFFD888u, 0xE86428u}, .impulse = LightImpulsePreset::Transform, .luminance = VisualLuminanceTier::RadiantUltimate,
     .speed = 0.36f, .size = 1.08f, .life_sec = 0.56f, .gravity = -0.22f,
     .emissive = 0.94f, .base_count = 7u, .accent_count = 3u, .beam_count = 4u, .glimmer_count = 1u, .wave_intensity = 0.34f, .wave_radius = 48.0f},
}};
// clang-format on

void AttachCombatMotifExtras(VisualMotifDesc& motif, const CombatMotifPreset& preset, const CombatMotifParams& params,
                             PigmentPair pigment, f32 scale) noexcept {
    motif.cascade_pigment = pigment;
    motif.beam_count = preset.beam_count;
    motif.glimmer_count = preset.glimmer_count;
    motif.cascade_emissive = preset.emissive;
    motif.cascade_animated_lifetime = true;
    motif.luminance = preset.luminance;
    if (preset.luminance != VisualLuminanceTier::NonLuminous) {
        if (preset.impulse != LightImpulsePreset::Custom) {
            motif.use_preset_impulse = true;
            motif.impulse_preset = preset.impulse;
            motif.preset_impulse_scale = std::min(scale, vfx::kMaxPresetImpulseScale);
        } else {
            motif.custom_impulse_rgb = pigment.start_rgb;
            motif.custom_impulse_radius = preset.wave_radius;
            motif.custom_impulse_peak = std::min(kCustomImpulsePeakScale * scale, vfx::kMaxCustomImpulsePeak);
            motif.custom_impulse_duration_sec = kCustomImpulseDurationSec;
        }
    }
    if (preset.wave_intensity > 0.0f) {
        motif.trigger_wave = true;
        motif.wave = ImpactPulseDesc{
            .screen_x = params.anchor.screen_x,
            .screen_y = params.anchor.screen_y,
            .intensity = preset.wave_intensity * std::min(kMaxWaveIntensityScale, scale),
            .radius = preset.wave_radius,
            .duration_sec = kDefaultWaveDurationSec,
            .color_rgb = pigment.start_rgb,
            .shockwave = true,
        };
    }
}

} // namespace

f32 VisualIntensityScale(i32 level) noexcept {
    if (level <= 0) return 0.0f;
    if (level == 1) return kIntensitySubtle;
    return level == 2 ? kIntensityBalanced : kIntensityStrong;
}

VisualViewportCoord MapScreenToVisualCoord(f32 screen_x, f32 screen_y, f32 viewport_w, f32 viewport_h) noexcept {
    const f32 logical_w = std::max(kDefaultVisualViewportW, viewport_w);
    const f32 logical_h = std::max(kDefaultVisualViewportH, viewport_h);
    const f32 margin_x = 0.5f * (logical_w - kDefaultVisualViewportW);
    const f32 raw_x = (screen_x + margin_x) / logical_w;
    const f32 raw_y = screen_y / logical_h;
    const bool in_view = raw_x >= -kCullMarginNorm && raw_x <= (1.0f + kCullMarginNorm) && raw_y >= -kCullMarginNorm &&
                         raw_y <= (1.0f + kCullMarginNorm);
    return VisualViewportCoord{raw_x, raw_y, screen_x, screen_y, in_view};
}

f32 ComputeVisualTrajectoryAngle(const VisualViewportCoord& from, const VisualViewportCoord& to,
                                 f32 fallback_rad) noexcept {
    const f32 dx = to.screen_x - from.screen_x;
    const f32 dy = to.screen_y - from.screen_y;
    return ((dx * dx) + (dy * dy) < kMinTrajectoryDistSq) ? fallback_rad : std::atan2(dy, dx);
}

f32 EvaluateImpactPulseEnvelope(f32 elapsed_sec, f32 duration_sec, f32 attack_sec, f32 decay_power) noexcept {
    if (duration_sec <= 0.0f || elapsed_sec <= 0.0f || elapsed_sec >= duration_sec) return 0.0f;
    const f32 clamped_attack = std::clamp(attack_sec, 0.0f, duration_sec);
    if (clamped_attack > 0.0f && elapsed_sec < clamped_attack) return elapsed_sec / clamped_attack;
    const f32 decay_span = duration_sec - clamped_attack;
    if (decay_span <= 0.0f) return 0.0f;
    const f32 rem = std::clamp((duration_sec - elapsed_sec) / decay_span, 0.0f, 1.0f);
    return std::pow(rem, std::clamp(decay_power, vfx::kPulseDecayPowerMin, vfx::kPulseDecayPowerMax));
}

VisualMotifDesc MakeBurstMotif(const VisualViewportCoord& anchor, const ParticleEmitParams& primary) noexcept {
    VisualMotifDesc motif{};
    motif.kind = VisualMotifKind::Burst;
    motif.emit_primary = true;
    motif.anchor = anchor;
    motif.primary = primary;
    return motif;
}

VisualMotifDesc MakePillarAndGlimmerMotif(const VisualViewportCoord& anchor, const PillarMotifSpec& spec) noexcept {
    VisualMotifDesc motif{};
    motif.kind = VisualMotifKind::PillarAndGlimmer;
    motif.anchor = anchor;
    motif.cascade_pigment = spec.pigment;
    motif.beam_count = spec.beam_count;
    motif.glimmer_count = spec.glimmer_count;
    motif.beam_alpha = spec.beam_alpha;
    motif.beam_size = kDefaultBeamSize;
    motif.glimmer_size = kDefaultGlimmerSize;
    motif.cascade_emissive = spec.emissive;
    motif.cascade_world_anchored = spec.world_anchored;
    return motif;
}

VisualMotifDesc MakeActiveSpellStreamMotif(const VisualViewportCoord& anchor, u16 element_mask, i32 level,
                                           bool spell_active) noexcept {
    const ElementalVisualSignature sig = ResolveElementalSignature(element_mask);
    VisualMotifDesc motif = MakeBurstMotif(anchor, ParticleEmitParams{
                                                       .kind = sig.primary_kind,
                                                       .layer = ParticleLayer::Effect,
                                                       .count = static_cast<usize>(std::max(0, level)) * 2u,
                                                       .origin_x = anchor.norm_x,
                                                       .origin_y = anchor.norm_y,
                                                       .spread_x = kStreamSpreadX,
                                                       .spread_y = kStreamSpreadY,
                                                       .speed = sig.speed,
                                                       .size = kStreamSize,
                                                       .life_sec = kStreamLifeSec,
                                                       .emissive = sig.emissive,
                                                       .color_rgb = sig.pigment.start_rgb,
                                                       .end_color_rgb = sig.pigment.end_rgb,
                                                       .alpha_scale = kStreamAlpha,
                                                       .gravity = sig.gravity,
                                                       .drag = sig.drag,
                                                   });
    motif.kind = VisualMotifKind::ActiveSpellStream;
    if (spell_active) {
        const StreamAccentTuning& accent = (element_mask == 0u) ? kBeamAccentTuning : kElementalAccentTuning;
        motif.emit_secondary = true;
        motif.secondary = ParticleEmitParams{
            .kind = sig.accent_kind,
            .layer = ParticleLayer::EffectFront,
            .count = static_cast<usize>(std::max(1, level)),
            .origin_x = anchor.norm_x,
            .origin_y = anchor.norm_y,
            .spread_x = accent.spread_x,
            .spread_y = accent.spread_y,
            .speed = kAccentSpeed,
            .size = accent.size,
            .life_sec = accent.life_sec,
            .emissive = kAccentEmissive,
            .color_rgb = sig.pigment.start_rgb,
            .end_color_rgb = sig.pigment.end_rgb,
            .alpha_scale = accent.alpha_scale,
            .gravity = kAccentGravity,
            .drag = kAccentDrag,
        };
    }
    return motif;
}

VisualMotifDesc MakeMicroPresenceMotif(const VisualViewportCoord& anchor, const MicroPresenceSpec& spec) noexcept {
    VisualMotifDesc motif = MakeBurstMotif(anchor, ParticleEmitParams{
                                                       .kind = spec.kind,
                                                       .layer = ParticleLayer::Effect,
                                                       .count = spec.count,
                                                       .origin_x = anchor.norm_x,
                                                       .origin_y = anchor.norm_y,
                                                       .spread_x = spec.spread_x,
                                                       .spread_y = spec.spread_y,
                                                       .speed = spec.speed,
                                                       .size = spec.size,
                                                       .life_sec = spec.life_sec,
                                                       .emissive = spec.emissive,
                                                       .color_rgb = spec.color_rgb,
                                                       .alpha_scale = kPresenceAlpha,
                                                       .gravity = kPresenceGravity,
                                                       .drag = kPresenceDrag,
                                                       .world_anchored = true,
                                                   });
    motif.kind = VisualMotifKind::MicroPresence;
    return motif;
}

StrView CombatMotifName(CombatMotifId id) noexcept {
    const usize idx = core::ToIndex(id);
    return idx < kCombatMotifTable.size() ? kCombatMotifTable[idx].name : kCombatMotifTable[0].name;
}

VisualMotifDesc MakeCombatMotif(CombatMotifId id, const CombatMotifParams& params) noexcept {
    const usize idx = core::ToIndex(id);
    const CombatMotifPreset& preset = idx < kCombatMotifTable.size() ? kCombatMotifTable[idx] : kCombatMotifTable[0];
    const f32 scale = std::clamp(VisualIntensityScale(std::max(1, params.level)) *
                                     std::max(kCombatMinIntensityInput, params.intensity),
                                 kCombatMinScale, kCombatMaxScale);
    PigmentPair pigment = preset.pigment;
    if (id == CombatMotifId::TransformShift && params.pigment_hint > 0u) {
        pigment = ResolveTransformPigment(params.pigment_hint);
    } else if (id == CombatMotifId::StatBuffAura && params.pigment_hint > 0u) {
        pigment = ResolveStatBuffPigment(params.pigment_hint);
    }
    const f32 dir = params.has_trajectory ? ComputeVisualTrajectoryAngle(params.origin, params.anchor, vfx::kUpAngle)
                                          : vfx::kUpAngle;
    const usize primary_count =
        std::max<usize>(1u, static_cast<usize>(std::lround(static_cast<f32>(preset.base_count) * scale)));
    const usize accent_count =
        std::max<usize>(1u, static_cast<usize>(std::lround(static_cast<f32>(preset.accent_count) * scale)));

    VisualMotifDesc motif = MakeBurstMotif(params.anchor, ParticleEmitParams{
                                                              .kind = preset.primary,
                                                              .layer = ParticleLayer::Effect,
                                                              .count = primary_count,
                                                              .origin_x = params.anchor.norm_x,
                                                              .origin_y = params.anchor.norm_y,
                                                              .spread_x = kCombatPrimarySpreadX,
                                                              .spread_y = kCombatPrimarySpreadY,
                                                              .speed = preset.speed * scale,
                                                              .size = preset.size,
                                                              .life_sec = preset.life_sec,
                                                              .emissive = preset.emissive,
                                                              .color_rgb = pigment.start_rgb,
                                                              .end_color_rgb = pigment.end_rgb,
                                                              .alpha_scale = kCombatPrimaryAlpha,
                                                              .dir_angle_rad = dir,
                                                              .cone_half_angle_rad = preset.cone_rad,
                                                              .gravity = preset.gravity,
                                                              .drag = preset.drag,
                                                              .velocity_aligned = preset.velocity_aligned,
                                                              .animated_lifetime = true,
                                                          });
    motif.kind = VisualMotifKind::CombatProcedural;
    motif.emit_secondary = true;
    motif.secondary = ParticleEmitParams{
        .kind = preset.secondary,
        .layer = ParticleLayer::EffectFront,
        .count = accent_count,
        .origin_x = params.anchor.norm_x,
        .origin_y = params.anchor.norm_y,
        .spread_x = kCombatAccentSpreadX,
        .spread_y = kCombatAccentSpreadY,
        .speed = preset.speed * kCombatAccentSpeedScale,
        .size = preset.size * kCombatAccentSizeScale,
        .life_sec = preset.life_sec * kCombatAccentLifeScale,
        .emissive = preset.emissive * kCombatAccentEmissiveScale,
        .color_rgb = pigment.start_rgb,
        .end_color_rgb = pigment.end_rgb,
        .alpha_scale = kCombatAccentAlpha,
        .dir_angle_rad = dir,
        .cone_half_angle_rad = preset.cone_rad,
        .gravity = preset.gravity * 0.5f,
        .drag = preset.drag,
        .velocity_aligned = preset.velocity_aligned,
        .animated_lifetime = true,
    };
    AttachCombatMotifExtras(motif, preset, params, pigment, scale);
    return motif;
}

namespace {

constexpr usize kDefaultVitalsBaseCount = 4u;
constexpr f32 kDefaultVitalsSpeed = 0.14f;
constexpr f32 kDefaultVitalsSize = 0.78f;
constexpr f32 kDefaultVitalsLifeSec = 0.52f;
constexpr f32 kDefaultVitalsGravity = -0.22f;
constexpr f32 kDefaultVitalsEmissive = 0.55f;
constexpr f32 kDefaultVitalsImpulseBase = 0.04f;

constexpr f32 kVitalsMinIntensityScale = 0.25f;
constexpr f32 kVitalsSpreadX = 0.028f;
constexpr f32 kVitalsSpreadY = 0.022f;
constexpr f32 kVitalsAlphaScale = 0.88f;

struct VitalsTuning {
    ParticleKind kind = ParticleKind::HolyMote;
    usize base_count = kDefaultVitalsBaseCount;
    usize cap_count = kMaxRegenParticles;
    u32 start_rgb = kOkabeHealRgb;
    u32 end_rgb = kOkabeRegenEndRgb;
    f32 speed = kDefaultVitalsSpeed;
    f32 size = kDefaultVitalsSize;
    f32 life_sec = kDefaultVitalsLifeSec;
    f32 gravity = kDefaultVitalsGravity;
    f32 emissive = kDefaultVitalsEmissive;
    f32 impulse_base = kDefaultVitalsImpulseBase;
    f32 impulse_cap = kMaxRegenImpulseIntensity;
};

constexpr VitalsTuning kVitalsHpRegen{
    .kind = ParticleKind::HolyMote,
    .base_count = 4u,
    .cap_count = kMaxRegenParticles,
    .start_rgb = kOkabeHealRgb,
    .end_rgb = kOkabeRegenEndRgb,
    .speed = 0.12f,
    .size = 0.72f,
    .life_sec = 0.54f,
    .gravity = -0.22f,
    .emissive = 0.50f,
    .impulse_base = 0.04f,
    .impulse_cap = kMaxRegenImpulseIntensity,
};

constexpr VitalsTuning kVitalsHeal{
    .kind = ParticleKind::HolyMote,
    .base_count = 8u,
    .cap_count = kMaxHealApParticles,
    .start_rgb = kOkabeHealRgb,
    .end_rgb = kOkabeRegenEndRgb,
    .speed = 0.16f,
    .size = 0.82f,
    .life_sec = 0.58f,
    .gravity = -0.24f,
    .emissive = 0.68f,
    .impulse_base = 0.12f,
    .impulse_cap = 0.16f,
};

constexpr VitalsTuning kVitalsApRestore{
    .kind = ParticleKind::CrystalSparkle,
    .base_count = 8u,
    .cap_count = kMaxHealApParticles,
    .start_rgb = kOkabeApLightRgb,
    .end_rgb = kOkabeApDeepRgb,
    .speed = 0.17f,
    .size = 0.80f,
    .life_sec = 0.54f,
    .gravity = -0.20f,
    .emissive = 0.64f,
    .impulse_base = 0.10f,
    .impulse_cap = 0.14f,
};

constexpr VitalsTuning kVitalsPoisonDrain{
    .kind = ParticleKind::VenomBubble,
    .base_count = 6u,
    .cap_count = kMaxHealApParticles,
    .start_rgb = kOkabePoisonRgb,
    .end_rgb = kOkabePoisonEndRgb,
    .speed = 0.14f,
    .size = 0.80f,
    .life_sec = 0.56f,
    .gravity = -0.14f,
    .emissive = 0.0f,
    .impulse_base = 0.0f,
    .impulse_cap = 0.0f,
};

constexpr VitalsTuning kVitalsDamage{
    .kind = ParticleKind::ShimmerGlint,
    .base_count = 7u,
    .cap_count = kMaxHealApParticles,
    .start_rgb = kOkabeDamageRgb,
    .end_rgb = 0x7A2E00u,
    .speed = 0.34f,
    .size = 0.86f,
    .life_sec = 0.32f,
    .gravity = 0.25f,
    .emissive = 0.72f,
    .impulse_base = 0.14f,
    .impulse_cap = 0.20f,
};

constexpr VitalsTuning kVitalsCritical{
    .kind = ParticleKind::StarGlimmer,
    .base_count = 12u,
    .cap_count = kMaxCritWeakParticles,
    .start_rgb = kOkabeCritRgb,
    .end_rgb = kOkabeDamageRgb,
    .speed = 0.44f,
    .size = 0.96f,
    .life_sec = 0.36f,
    .gravity = 0.18f,
    .emissive = 0.88f,
    .impulse_base = 0.22f,
    .impulse_cap = 0.30f,
};

constexpr std::array<VitalsTuning, 6u> kVitalsTuningTable{
    kVitalsHpRegen, kVitalsHeal, kVitalsApRestore, kVitalsPoisonDrain, kVitalsDamage, kVitalsCritical,
};

constexpr VitalsTuning ResolveVitalsTuning(VitalsFeedbackKind kind) noexcept {
    const auto idx = static_cast<usize>(kind);
    return idx < kVitalsTuningTable.size() ? kVitalsTuningTable[idx] : VitalsTuning{};
}

constexpr usize kTransformGatherCount = 8u;
constexpr usize kTransformExpandCount = 6u;
constexpr usize kTransformSettleCount = 6u;
constexpr f32 kTransformGatherEmissive = 0.65f;
constexpr f32 kTransformExpandEmissive = 0.82f;
constexpr f32 kTransformSettleEmissive = 0.45f;
constexpr f32 kTransformExpandWaveBase = 0.42f;
constexpr f32 kTransformExpandRadius = 62.0f;
constexpr f32 kTransformExpandDurationSec = 0.30f;
constexpr f32 kTransformMinIntensity = 0.25f;
constexpr f32 kTransformAlphaScale = 0.86f;
constexpr f32 kTransformExpandBounceBase = 0.24f;
constexpr u32 kTransformBounceSourceId = 0x54524E53u;

struct TransformBeatTuning {
    ParticleKind kind;
    usize count;
    f32 spread_x;
    f32 spread_y;
    f32 speed;
    f32 size;
    f32 life_sec;
    f32 gravity;
    f32 drag;
    f32 emissive;
};

constexpr TransformBeatTuning kTransformGatherTuning{
    ParticleKind::CrystalSparkle, kTransformGatherCount, 0.055f, 0.045f, 0.16f, 0.84f, 0.38f, -0.06f, 2.8f,
    kTransformGatherEmissive,
};
constexpr TransformBeatTuning kTransformExpandTuning{
    ParticleKind::SacredSigil, kTransformExpandCount, 0.032f, 0.024f, 0.28f, 1.08f, 0.46f, -0.14f, 2.0f,
    kTransformExpandEmissive,
};
constexpr TransformBeatTuning kTransformSettleTuning{
    ParticleKind::CrystalSparkle, kTransformSettleCount, 0.048f, 0.036f, 0.10f, 0.72f, 0.52f, 0.18f, 3.0f,
    kTransformSettleEmissive,
};

} // namespace

VitalsFeedbackResult EmitMinimalVitalsFeedback(WeatherParticlePool& pool, VitalsFeedbackKind kind, Vec2 screen_pos,
                                               f32 intensity, f32 viewport_w, f32 viewport_h) noexcept {
    if (intensity <= 0.0f) return {};
    const VitalsTuning tuning = ResolveVitalsTuning(kind);
    const VisualViewportCoord coord = MapScreenToVisualCoord(screen_pos.x, screen_pos.y, viewport_w, viewport_h);
    if (!coord.in_view) return {};

    const f32 clamped_scale = std::clamp(intensity, kVitalsMinIntensityScale, 2.0f);
    const auto scaled_count = static_cast<usize>(std::lround(static_cast<f32>(tuning.base_count) * clamped_scale));
    const usize count = std::clamp<usize>(scaled_count, 1u, tuning.cap_count);
    const usize emitted = pool.Emit(ParticleEmitParams{
        .kind = tuning.kind,
        .layer = ParticleLayer::EffectFront,
        .count = count,
        .origin_x = coord.norm_x,
        .origin_y = coord.norm_y,
        .spread_x = kVitalsSpreadX,
        .spread_y = kVitalsSpreadY,
        .speed = tuning.speed,
        .size = tuning.size,
        .life_sec = tuning.life_sec,
        .emissive = tuning.emissive,
        .color_rgb = tuning.start_rgb,
        .end_color_rgb = tuning.end_rgb,
        .alpha_scale = kVitalsAlphaScale,
        .dir_angle_rad = vfx::kUpAngle,
        .cone_half_angle_rad = kConeWide,
        .gravity = tuning.gravity,
        .drag = 2.0f,
        .animated_lifetime = true,
    });
    return VitalsFeedbackResult{
        .emitted_particles = emitted,
        .light_impulse_intensity = std::clamp(tuning.impulse_base * clamped_scale, 0.0f, tuning.impulse_cap),
        .start_rgb = tuning.start_rgb,
        .end_rgb = tuning.end_rgb,
    };
}

TransformShiftResult EmitTransformShiftChoreography(const TransformShiftSpec& spec, WeatherParticlePool& pool,
                                                    VisualFxSystem* fx) noexcept {
    if (!spec.anchor.in_view || spec.intensity <= 0.0f) return {};
    const f32 clamped_intensity = std::clamp(spec.intensity, kTransformMinIntensity, 2.0f);
    const f32 spill_cap = std::clamp(spec.actor_spill_cap, 0.0f, kMaxActorSpillCap);
    const u32 start_rgb = (spec.pigment.start_rgb != 0u) ? spec.pigment.start_rgb : kOkabeApLightRgb;
    const u32 end_rgb = (spec.pigment.end_rgb != 0u) ? spec.pigment.end_rgb : kOkabeGoldRgb;

    const TransformBeatTuning* beat_tuning = &kTransformSettleTuning;
    if (spec.beat == TransformBeat::Gather) {
        beat_tuning = &kTransformGatherTuning;
    } else if (spec.beat == TransformBeat::Expand) {
        beat_tuning = &kTransformExpandTuning;
    }

    const f32 emissive = spec.non_luminous ? 0.0f : beat_tuning->emissive;
    const ParticleEmitParams params{
        .kind = beat_tuning->kind,
        .layer = ParticleLayer::EffectFront,
        .count = beat_tuning->count,
        .origin_x = spec.anchor.norm_x,
        .origin_y = spec.anchor.norm_y,
        .spread_x = beat_tuning->spread_x,
        .spread_y = beat_tuning->spread_y,
        .speed = beat_tuning->speed * clamped_intensity,
        .size = beat_tuning->size,
        .life_sec = beat_tuning->life_sec,
        .emissive = emissive,
        .color_rgb = start_rgb,
        .end_color_rgb = end_rgb,
        .alpha_scale = kTransformAlphaScale,
        .gravity = beat_tuning->gravity,
        .drag = beat_tuning->drag,
        .animated_lifetime = true,
    };

    TransformShiftResult result{};
    result.emitted_particles = pool.Emit(params);
    result.applied_emissive = emissive;

    if (!spec.non_luminous && spec.beat == TransformBeat::Expand && fx != nullptr) {
        const f32 bounce_intensity = std::min(spill_cap, kTransformExpandBounceBase * clamped_intensity);
        if (bounce_intensity > 0.0f) {
            const LocalLightSlot bounce{
                .position = Vec3{spec.anchor.screen_x, spec.anchor.screen_y, 0.0f},
                .radius = kTransformExpandRadius,
                .linear_color = vfx::Rgb24ToLinearVec3(start_rgb),
                .intensity = bounce_intensity,
                .remaining_sec = kTransformExpandDurationSec,
                .duration_sec = kTransformExpandDurationSec,
                .source_id = kTransformBounceSourceId,
                .priority = LightPriorityTier::SecondaryAccent,
                .active = true,
            };
            if (fx->SubmitLocalLight(bounce)) {
                result.impulse_id = bounce.source_id;
            }
        }
        const f32 wave_peak = std::min(kMaxBattleWavePeakIntensity, kTransformExpandWaveBase * clamped_intensity);
        result.applied_wave_peak = wave_peak;
        result.wave_triggered = fx->TriggerImpactPulse(ImpactPulseDesc{
            .screen_x = spec.anchor.screen_x,
            .screen_y = spec.anchor.screen_y,
            .intensity = wave_peak,
            .radius = kTransformExpandRadius,
            .duration_sec = kTransformExpandDurationSec,
            .color_rgb = start_rgb,
            .shockwave = true,
        });
    }
    return result;
}

VisualMotifDesc MakeAliveWorldCue(AliveWorldCue cue, Vec2 screen_pos, f32 view_z) noexcept {
    auto anchor = MapScreenToVisualCoord(screen_pos.x, screen_pos.y);
    anchor.view_z = view_z;
    return MakeAliveWorldCueAt(cue, anchor);
}

VisualMotifDesc MakeAliveWorldCueAt(AliveWorldCue cue, const VisualViewportCoord& anchor) noexcept {
    constexpr f32 kMaxAliveImpulsePeak = 0.35f;
    constexpr f32 kMaxAliveImpulseRadius = 48.0f;
    constexpr f32 kAliveWaveCap = 0.14f;
    struct AliveCueSpec {
        CombatMotifId motif;
        f32 intensity;
        bool shockwave;
    };
    constexpr std::array<AliveCueSpec, 14u> kAliveCueTable{{
        {CombatMotifId::SlashArc, 0.55f, false},     // BattleAttack
        {CombatMotifId::CriticalBurst, 0.78f, true}, // BattleCrit
        {CombatMotifId::WardBarrier, 0.55f, false},  // BattleDefend
        {CombatMotifId::ParryFlash, 0.70f, false},   // BattleCounter
        {CombatMotifId::StatBuffAura, 0.55f, false}, // BattleBuff
        {CombatMotifId::StatusSpiral, 0.55f, false}, // BattleDebuff
        {CombatMotifId::StanceFocus, 0.72f, false},  // BattleExTurn
        {CombatMotifId::DrainSiphon, 0.42f, false},  // BattleLowHp
        {CombatMotifId::HolyRadiance, 0.80f, false}, // BattleLevelUp
        {CombatMotifId::HolyRadiance, 0.52f, false}, // FieldChestOpen
        {CombatMotifId::HealBloom, 0.55f, false},    // FieldSaveDiary
        {CombatMotifId::SonicPulse, 0.58f, false},   // FieldPersonalAction
        {CombatMotifId::FireBurst, 0.45f, false},    // FieldCampfire
        {CombatMotifId::WindCyclone, 0.45f, false},  // FieldDoorOpen
    }};
    const usize idx = std::min<usize>(static_cast<usize>(cue), kAliveCueTable.size() - 1u);
    const AliveCueSpec& spec = kAliveCueTable[idx];

    VisualMotifDesc desc = MakeCombatMotif(spec.motif, CombatMotifParams{
                                                           .anchor = anchor,
                                                           .intensity = spec.intensity,
                                                       });
    desc.use_preset_impulse = false;
    desc.preset_impulse_scale = 0.0f;
    desc.custom_impulse_peak = std::min(desc.custom_impulse_peak, kMaxAliveImpulsePeak);
    desc.custom_impulse_radius = std::min(desc.custom_impulse_radius, kMaxAliveImpulseRadius);
    desc.trigger_wave = spec.shockwave && desc.wave.intensity > 0.0f;
    desc.wave.intensity = desc.trigger_wave ? std::min(desc.wave.intensity, kAliveWaveCap) : 0.0f;
    desc.wave.radius = std::min(desc.wave.radius, kMaxAliveImpulseRadius);
    desc.wave.shockwave = desc.trigger_wave;
    const bool is_field_cue = static_cast<u8>(cue) >= static_cast<u8>(AliveWorldCue::FieldChestOpen);
    if (is_field_cue) {
        desc.primary.world_anchored = true;
        desc.secondary.world_anchored = true;
        desc.cascade_world_anchored = true;
    }
    return desc;
}

} // namespace client
