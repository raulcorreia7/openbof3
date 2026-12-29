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

constexpr StreamAccentTuning kBeamAccentTuning{0.06f, 0.03f, 0.92f, 0.30f, 0.34f};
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

constexpr f32 kCustomImpulsePeakScale = 0.18f;
constexpr f32 kCustomImpulseDurationSec = 0.22f;
constexpr f32 kMaxWaveIntensityScale = 1.25f;
constexpr f32 kDefaultWaveDurationSec = 0.26f;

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
    f32 drag = 2.2f;
    f32 cone_rad = kPiRad;
    f32 emissive = 0.80f;
    usize base_count = 6u;
    usize accent_count = 4u;
    usize beam_count = 0u;
    usize glimmer_count = 2u;
    f32 wave_intensity = 0.0f;
    f32 wave_radius = 48.0f;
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
    {.name = "holy_radiance", .primary = ParticleKind::HolyMote, .secondary = ParticleKind::SacredSigil,
     .pigment = {0xFFF8D0u, 0x7CF4B8u}, .impulse = LightImpulsePreset::Holy, .luminance = VisualLuminanceTier::RadiantUltimate,
     .speed = 0.24f, .size = 1.05f, .life_sec = 0.50f, .gravity = -0.22f, .drag = 2.0f,
     .emissive = 0.94f, .accent_count = 2u, .beam_count = 3u, .glimmer_count = 4u, .wave_intensity = 0.30f, .wave_radius = 62.0f},
    {.name = "dark_void", .primary = ParticleKind::VoidWisp, .secondary = ParticleKind::ArcaneSpark,
     .pigment = {0xC898FFu, 0x382068u}, .impulse = LightImpulsePreset::Arcane,
     .speed = 0.26f, .size = 0.94f, .life_sec = 0.46f, .gravity = -0.10f,
     .emissive = 0.82f, .base_count = 5u, .beam_count = 1u, .wave_intensity = 0.22f, .wave_radius = 50.0f},
    {.name = "breath_stream", .primary = ParticleKind::FlameCinder, .secondary = ParticleKind::CrystalSparkle,
     .pigment = {0xFFE48Cu, 0xF05828u}, .impulse = LightImpulsePreset::Fire, .luminance = VisualLuminanceTier::RadiantUltimate,
     .speed = 0.56f, .size = 0.92f, .life_sec = 0.38f, .gravity = -0.08f, .drag = 1.8f, .cone_rad = kConeTight,
     .emissive = 0.92f, .base_count = 8u, .beam_count = 1u, .wave_intensity = 0.26f, .wave_radius = 56.0f, .velocity_aligned = true},
    {.name = "heal_bloom", .primary = ParticleKind::HolyMote, .secondary = ParticleKind::StarGlimmer,
     .pigment = {0xA4FFD0u, 0xFFF2A8u}, .impulse = LightImpulsePreset::Heal,
     .speed = 0.16f, .size = 0.84f, .life_sec = 0.56f, .gravity = -0.24f, .drag = 1.8f, .cone_rad = kConeWide,
     .emissive = 0.78f, .base_count = 5u, .beam_count = 2u, .glimmer_count = 3u, .wave_radius = 42.0f},
    {.name = "revive_pillar", .primary = ParticleKind::SacredSigil, .secondary = ParticleKind::HolyMote,
     .pigment = {0xFFF8D8u, 0x8CE8FFu}, .impulse = LightImpulsePreset::Holy, .luminance = VisualLuminanceTier::RadiantUltimate,
     .speed = 0.20f, .size = 1.15f, .life_sec = 0.62f, .gravity = -0.26f, .drag = 1.6f, .cone_rad = kConeTight,
     .emissive = 0.95f, .base_count = 3u, .accent_count = 6u, .beam_count = 4u, .glimmer_count = 5u, .wave_intensity = 0.32f, .wave_radius = 64.0f},
    {.name = "stat_buff_aura", .primary = ParticleKind::AuraMote, .secondary = ParticleKind::LightBeam,
     .pigment = {0xFFB068u, 0xDC4C28u}, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.18f, .size = 0.80f, .life_sec = 0.48f, .gravity = -0.20f, .drag = 1.8f, .cone_rad = kConeWide,
     .emissive = 0.68f, .base_count = 4u, .accent_count = 2u, .beam_count = 2u, .wave_radius = 38.0f},
    {.name = "ward_barrier", .primary = ParticleKind::ShieldHex, .secondary = ParticleKind::StarGlimmer,
     .pigment = {0x8CE4FFu, 0x5C98E8u}, .impulse = LightImpulsePreset::Ice,
     .speed = 0.14f, .size = 1.08f, .life_sec = 0.52f, .gravity = -0.06f,
     .emissive = 0.82f, .base_count = 3u, .beam_count = 1u, .glimmer_count = 3u, .wave_intensity = 0.16f, .wave_radius = 44.0f},
    {.name = "stance_focus", .primary = ParticleKind::AuraMote, .secondary = ParticleKind::ShimmerGlint,
     .pigment = {0x7CEBFFu, 0x6280E8u}, .impulse = LightImpulsePreset::Arcane, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.20f, .size = 0.78f, .life_sec = 0.44f, .gravity = -0.18f, .drag = 2.0f, .cone_rad = kConeTight,
     .emissive = 0.74f, .base_count = 4u, .accent_count = 3u, .beam_count = 2u, .wave_radius = 40.0f},
    {.name = "venom_cloud", .primary = ParticleKind::VenomBubble, .secondary = ParticleKind::AuraMote,
     .pigment = {0x9BC44Eu, 0x4E6828u}, .luminance = VisualLuminanceTier::NonLuminous,
     .speed = 0.14f, .size = 0.84f, .life_sec = 0.58f, .gravity = -0.14f, .drag = 1.8f,
     .emissive = 0.30f, .base_count = 5u, .accent_count = 3u, .glimmer_count = 0u, .wave_radius = 36.0f},
    {.name = "status_spiral", .primary = ParticleKind::StatusSpiral, .secondary = ParticleKind::VoidWisp,
     .pigment = {0xC498FFu, 0x624898u}, .impulse = LightImpulsePreset::Arcane, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.18f, .size = 0.90f, .life_sec = 0.52f, .gravity = -0.10f, .drag = 2.0f,
     .emissive = 0.58f, .base_count = 4u, .accent_count = 3u, .glimmer_count = 1u, .wave_radius = 38.0f},
    {.name = "sonic_pulse", .primary = ParticleKind::SoundWave, .secondary = ParticleKind::ImpactRing,
     .pigment = {0xB8F2FFu, 0x7098F0u}, .impulse = LightImpulsePreset::Wind, .luminance = VisualLuminanceTier::SubtleGlint,
     .speed = 0.38f, .size = 1.10f, .life_sec = 0.34f, .drag = 2.4f,
     .emissive = 0.72f, .base_count = 3u, .accent_count = 2u, .wave_intensity = 0.26f, .wave_radius = 54.0f},
    {.name = "drain_siphon", .primary = ParticleKind::VoidWisp, .secondary = ParticleKind::HolyMote,
     .pigment = {0xE2A4FFu, 0x8CF4C8u}, .impulse = LightImpulsePreset::Arcane,
     .speed = 0.46f, .size = 0.78f, .life_sec = 0.40f, .gravity = -0.06f, .cone_rad = kConeTight,
     .base_count = 5u, .wave_intensity = 0.16f, .wave_radius = 44.0f, .velocity_aligned = true},
    {.name = "transform_shift", .primary = ParticleKind::AuraMote, .secondary = ParticleKind::SacredSigil,
     .pigment = {0xFFD888u, 0xE86428u}, .impulse = LightImpulsePreset::Transform, .luminance = VisualLuminanceTier::RadiantUltimate,
     .speed = 0.36f, .size = 1.08f, .life_sec = 0.56f, .gravity = -0.22f,
     .emissive = 0.94f, .base_count = 7u, .accent_count = 3u, .beam_count = 4u, .glimmer_count = 5u, .wave_intensity = 0.38f, .wave_radius = 68.0f},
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
    const f32 scale =
        std::clamp(VisualIntensityScale(std::max(1, params.level)) * std::max(0.25f, params.intensity), 0.35f, 1.75f);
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

} // namespace client
