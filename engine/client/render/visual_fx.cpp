#include <engine/client/render/visual_fx.hpp>
#include <engine/core/math/color.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace client {

namespace {

constexpr f32 kUpAngle = -std::numbers::pi_v<f32> * 0.5f;
constexpr f32 kIntensitySubtle = 0.72f;
constexpr f32 kIntensityBalanced = 1.0f;
constexpr f32 kIntensityStrong = 1.28f;
constexpr f32 kMaxCustomImpulsePeak = 0.24f;
constexpr f32 kMaxPresetImpulseScale = 1.35f;

constexpr f32 kCullMarginNorm = 0.06f;
constexpr f32 kNormXMin = 0.04f;
constexpr f32 kNormXMax = 0.96f;
constexpr f32 kNormYMin = 0.06f;
constexpr f32 kNormYMax = 0.94f;
constexpr f32 kMinTrajectoryDistSq = 4.0f;

constexpr u32 kRgbMask = 0xFFFFFFu;
constexpr f32 kMinPulseIntensity = 0.001f;
constexpr f32 kMinPulseDurationSec = 0.01f;
constexpr f32 kPulseProgressFloor = 0.001f;
constexpr f32 kPulseIntensityMax = 0.55f;
constexpr f32 kPulseRadiusMin = 12.0f;
constexpr f32 kPulseRadiusMax = 160.0f;
constexpr f32 kPulseDurationMinSec = 0.05f;
constexpr f32 kPulseDurationMaxSec = 2.0f;
constexpr f32 kPulseDecayPowerMin = 0.5f;
constexpr f32 kPulseDecayPowerMax = 6.0f;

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

constexpr f32 kMoteSpreadX = 0.032f;
constexpr f32 kMoteSpreadY = 0.028f;
constexpr f32 kMoteSize = 0.62f;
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

constexpr f32 kHintNone = 0.0f;
constexpr f32 kHintFire = 1.0f;
constexpr f32 kHintIce = 2.0f;
constexpr f32 kHintThunder = 3.0f;
constexpr f32 kHintWind = 4.0f;
constexpr f32 kHintEarth = 5.0f;
constexpr f32 kHintHoly = 6.0f;
constexpr f32 kHintArcane = 3.0f;

constexpr f32 kFireGravity = -0.28f;
constexpr f32 kIceGravity = 0.42f;
constexpr f32 kThunderGravity = 0.04f;
constexpr f32 kWindGravity = -0.12f;
constexpr f32 kHolyGravity = -0.22f;
constexpr f32 kEarthGravity = 0.46f;
constexpr f32 kArcaneGravity = -0.14f;
constexpr f32 kWindEmissive = 0.80f;
constexpr f32 kEarthEmissive = 0.78f;

struct ElementSignatureSpec {
    ElementKind element = ElementKind::Neutral;
    f32 hint = 0.0f;
    ParticleKind primary = ParticleKind::HolyMote;
    ParticleKind accent = ParticleKind::StarGlimmer;
    LightImpulsePreset preset = LightImpulsePreset::Holy;
    PigmentPair pigment{};
    f32 gravity = kDefaultElementGravity;
    f32 emissive = kDefaultElementEmissive;
};

constexpr ElementalVisualSignature MakeSignature(const ElementSignatureSpec& spec) noexcept {
    return ElementalVisualSignature{
        .element = spec.element,
        .shader_element_hint = spec.hint,
        .primary_kind = spec.primary,
        .accent_kind = spec.accent,
        .impulse_preset = spec.preset,
        .pigment = spec.pigment,
        .gravity = spec.gravity,
        .drag = kDefaultElementDrag,
        .speed = kDefaultElementSpeed,
        .emissive = spec.emissive,
    };
}

constexpr ElementalVisualSignature kNeutralSignature = MakeSignature(ElementSignatureSpec{
    ElementKind::Neutral, kHintNone, ParticleKind::HolyMote, ParticleKind::LightBeam, LightImpulsePreset::Holy,
    PigmentPair{0xFFF4C8u, 0x8CE8FFu}, kDefaultElementGravity, kDefaultElementEmissive});

struct ElementMaskRule {
    u16 mask;
    ElementKind kind;
};

constexpr std::array<ElementMaskRule, 7u> kElementMaskRules = {{
    {kElementBitFire, ElementKind::Fire},
    {kElementBitIce, ElementKind::Ice},
    {kElementBitThunder, ElementKind::Thunder},
    {kElementBitWind, ElementKind::Wind},
    {kElementBitHoly, ElementKind::Holy},
    {kElementBitEarth, ElementKind::Earth},
    {kElementBitArcane, ElementKind::Arcane},
}};

constexpr std::array<ElementalVisualSignature, 8u> kElementSignatures = {{
    kNeutralSignature,
    MakeSignature(ElementSignatureSpec{ElementKind::Fire, kHintFire, ParticleKind::FlameCinder,
                                       ParticleKind::StarGlimmer, LightImpulsePreset::Fire,
                                       PigmentPair{0xFFE07Au, 0xE83C18u}, kFireGravity, kDefaultElementEmissive}),
    MakeSignature(ElementSignatureSpec{ElementKind::Ice, kHintIce, ParticleKind::IceShard, ParticleKind::StarGlimmer,
                                       LightImpulsePreset::Ice, PigmentPair{0xDCF8FFu, 0x389CF0u}, kIceGravity,
                                       kDefaultElementEmissive}),
    MakeSignature(ElementSignatureSpec{ElementKind::Thunder, kHintThunder, ParticleKind::ArcaneSpark,
                                       ParticleKind::StarGlimmer, LightImpulsePreset::Thunder,
                                       PigmentPair{0xFFF2A8u, 0x4C8AFFu}, kThunderGravity, kDefaultElementEmissive}),
    MakeSignature(ElementSignatureSpec{ElementKind::Wind, kHintWind, ParticleKind::LeafPetal, ParticleKind::StarGlimmer,
                                       LightImpulsePreset::Wind, PigmentPair{0xCEFFB8u, 0x58C088u}, kWindGravity,
                                       kWindEmissive}),
    MakeSignature(ElementSignatureSpec{ElementKind::Holy, kHintHoly, ParticleKind::HolyMote, ParticleKind::StarGlimmer,
                                       LightImpulsePreset::Holy, PigmentPair{0xFFF8D0u, 0x7CF4B8u}, kHolyGravity,
                                       kDefaultElementEmissive}),
    MakeSignature(ElementSignatureSpec{ElementKind::Earth, kHintEarth, ParticleKind::DesertSand,
                                       ParticleKind::StarGlimmer, LightImpulsePreset::Earth,
                                       PigmentPair{0xECC47Cu, 0x9C6834u}, kEarthGravity, kEarthEmissive}),
    MakeSignature(ElementSignatureSpec{ElementKind::Arcane, kHintArcane, ParticleKind::CrystalSparkle,
                                       ParticleKind::StarGlimmer, LightImpulsePreset::Arcane,
                                       PigmentPair{0xDCB8FFu, 0x6268E8u}, kArcaneGravity, kDefaultElementEmissive}),
}};

constexpr f32 kTransformShaderKind = 3.0f;
constexpr f32 kWardShaderKind = 2.0f;
constexpr f32 kStanceShaderKind = 1.5f;
constexpr f32 kStatBuffShaderKind = 1.0f;
constexpr f32 kAilmentShaderKind = 1.0f;
constexpr f32 kStanceIdleBeamStrength = 0.72f;
constexpr u8 kStanceFocusHintMin = 10u;

constexpr PigmentPair kWardPigment{0x8CE4FFu, 0x5C98E8u};
constexpr PigmentPair kStanceFocusPigment{0x7CEBFFu, 0x6280E8u};
constexpr PigmentPair kStanceDefaultPigment{0xFFE694u, 0xF08C34u};
constexpr PigmentPair kPoisonPigment{0x9BC44Eu, 0x4E6828u};
constexpr PigmentPair kCursePigment{0x9480B8u, 0x463864u};

[[nodiscard]] ActorAuraSignature MakeAura(AuraTier tier, f32 shader_kind, f32 beam_strength,
                                          PigmentPair pigment) noexcept {
    return ActorAuraSignature{
        .tier = tier,
        .priority = static_cast<i32>(tier),
        .shader_kind = shader_kind,
        .beam_strength = beam_strength,
        .pigment = pigment,
        .active = true,
    };
}

constexpr u32 kImpulseRgbFire = 0xFF8C3Au;
constexpr u32 kImpulseRgbIce = 0x7AD8FFu;
constexpr u32 kImpulseRgbThunder = 0xFFE878u;
constexpr u32 kImpulseRgbWind = 0x98F0B4u;
constexpr u32 kImpulseRgbHoly = 0xFFF4C8u;
constexpr u32 kImpulseRgbEarth = 0xD8A85Cu;
constexpr u32 kImpulseRgbArcane = 0xC498FFu;
constexpr u32 kImpulseRgbTransform = 0xFFD888u;
constexpr u32 kImpulseRgbHeal = 0x8CF4C8u;

[[nodiscard]] u32 ImpulsePresetRgb(LightImpulsePreset preset, u32 custom_rgb) noexcept {
    switch (preset) {
    case LightImpulsePreset::Fire:
        return kImpulseRgbFire;
    case LightImpulsePreset::Ice:
        return kImpulseRgbIce;
    case LightImpulsePreset::Thunder:
        return kImpulseRgbThunder;
    case LightImpulsePreset::Wind:
        return kImpulseRgbWind;
    case LightImpulsePreset::Holy:
        return kImpulseRgbHoly;
    case LightImpulsePreset::Earth:
        return kImpulseRgbEarth;
    case LightImpulsePreset::Arcane:
        return kImpulseRgbArcane;
    case LightImpulsePreset::Transform:
        return kImpulseRgbTransform;
    case LightImpulsePreset::Heal:
        return kImpulseRgbHeal;
    case LightImpulsePreset::Custom:
        return custom_rgb & kRgbMask;
    }
    return custom_rgb & kRgbMask;
}

[[nodiscard]] Vec3 Rgb24ToLinearVec3(u32 rgb) noexcept {
    const Vec3 srgb = UnpackRgb24(rgb);
    return Vec3{
        core::SrgbToLinear(srgb.x),
        core::SrgbToLinear(srgb.y),
        core::SrgbToLinear(srgb.z),
    };
}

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
        .dir_angle_rad = kUpAngle,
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
            motif,
            CascadeLayerSpec{kBeamTuning, motif.beam_count, motif.beam_size, motif.cascade_emissive, motif.beam_alpha},
            pool);
    }
    if (motif.glimmer_count > 0u) {
        emitted += EmitCascadeLayer(motif,
                                    CascadeLayerSpec{kGlimmerTuning, motif.glimmer_count, motif.glimmer_size,
                                                     motif.cascade_emissive * kGlimmerEmissiveScale, kGlimmerAlpha},
                                    pool);
    }
    return emitted;
}

struct CombatMotifPreset {
    StrView name;
    ParticleKind primary;
    ParticleKind secondary;
    PigmentPair pigment;
    LightImpulsePreset impulse;
    VisualLuminanceTier luminance;
    f32 speed;
    f32 size;
    f32 life_sec;
    f32 gravity;
    f32 drag;
    f32 cone_rad;
    f32 emissive;
    usize base_count;
    usize accent_count;
    usize beam_count;
    usize glimmer_count;
    f32 wave_intensity;
    f32 wave_radius;
    bool velocity_aligned;
};

constexpr f32 kConeTight = 0.45f;
constexpr f32 kConeWide = 1.15f;
constexpr f32 kConeHalf = 1.57f;
constexpr std::array<CombatMotifPreset, kCombatMotifCount> kCombatMotifTable = {{
    {"slash_arc",
     ParticleKind::SlashArc,
     ParticleKind::ShimmerGlint,
     {0xFFF0C8u, 0xE88C3Au},
     LightImpulsePreset::Custom,
     VisualLuminanceTier::SubtleGlint,
     0.36f,
     0.95f,
     0.24f,
     0.15f,
     3.6f,
     kConeTight,
     0.65f,
     3u,
     4u,
     0u,
     2u,
     0.0f,
     36.0f,
     true},
    {"claw_rend",
     ParticleKind::ClawRend,
     ParticleKind::ShimmerGlint,
     {0xFFE4B8u, 0xDC4828u},
     LightImpulsePreset::Custom,
     VisualLuminanceTier::SubtleGlint,
     0.42f,
     0.90f,
     0.26f,
     0.22f,
     3.8f,
     kConeTight,
     0.62f,
     4u,
     3u,
     0u,
     2u,
     0.0f,
     38.0f,
     true},
    {"heavy_slam",
     ParticleKind::RockDebris,
     ParticleKind::ImpactRing,
     {0xE8C888u, 0x7A5430u},
     LightImpulsePreset::Earth,
     VisualLuminanceTier::SubtleGlint,
     0.34f,
     1.05f,
     0.36f,
     0.85f,
     2.8f,
     kConeWide,
     0.48f,
     5u,
     2u,
     0u,
     1u,
     0.28f,
     52.0f,
     false},
    {"parry_flash",
     ParticleKind::IceShard,
     ParticleKind::StarGlimmer,
     {0xE8F6FFu, 0x6CA8E8u},
     LightImpulsePreset::Ice,
     VisualLuminanceTier::SubtleGlint,
     0.44f,
     0.65f,
     0.22f,
     0.45f,
     4.2f,
     kConeTight,
     0.78f,
     4u,
     3u,
     0u,
     2u,
     0.16f,
     34.0f,
     true},
    {"critical_burst",
     ParticleKind::ShimmerGlint,
     ParticleKind::ImpactRing,
     {0xFFF6D0u, 0xFF6A28u},
     LightImpulsePreset::Fire,
     VisualLuminanceTier::ElementalGlow,
     0.48f,
     0.92f,
     0.30f,
     0.35f,
     3.4f,
     kPiRad,
     0.92f,
     6u,
     2u,
     2u,
     4u,
     0.34f,
     58.0f,
     true},
    {"fire_burst",
     ParticleKind::FlameCinder,
     ParticleKind::Ember,
     {0xFFE07Au, 0xE83C18u},
     LightImpulsePreset::Fire,
     VisualLuminanceTier::ElementalGlow,
     0.36f,
     0.85f,
     0.38f,
     -0.28f,
     2.4f,
     kPiRad,
     0.90f,
     6u,
     4u,
     1u,
     2u,
     0.24f,
     48.0f,
     false},
    {"inferno_pillar",
     ParticleKind::FlameCinder,
     ParticleKind::LightBeam,
     {0xFFF098u, 0xD82810u},
     LightImpulsePreset::Fire,
     VisualLuminanceTier::RadiantUltimate,
     0.28f,
     1.10f,
     0.48f,
     -0.36f,
     1.9f,
     kConeTight,
     0.96f,
     7u,
     3u,
     4u,
     4u,
     0.36f,
     66.0f,
     false},
    {"ice_nova",
     ParticleKind::IceShard,
     ParticleKind::Snow,
     {0xDCF8FFu, 0x389CF0u},
     LightImpulsePreset::Ice,
     VisualLuminanceTier::ElementalGlow,
     0.34f,
     0.88f,
     0.42f,
     0.32f,
     2.6f,
     kPiRad,
     0.84f,
     6u,
     4u,
     1u,
     3u,
     0.24f,
     50.0f,
     true},
    {"thunder_strike",
     ParticleKind::LightningBolt,
     ParticleKind::ArcaneSpark,
     {0xFFF4B0u, 0x4C8AFFu},
     LightImpulsePreset::Thunder,
     VisualLuminanceTier::RadiantUltimate,
     0.52f,
     1.05f,
     0.26f,
     0.04f,
     3.2f,
     kConeTight,
     0.98f,
     4u,
     5u,
     2u,
     3u,
     0.32f,
     56.0f,
     true},
    {"wind_cyclone",
     ParticleKind::LeafPetal,
     ParticleKind::ShimmerGlint,
     {0xCEFFB8u, 0x58C088u},
     LightImpulsePreset::Wind,
     VisualLuminanceTier::ElementalGlow,
     0.40f,
     0.82f,
     0.44f,
     -0.14f,
     2.0f,
     kConeHalf,
     0.78f,
     6u,
     4u,
     1u,
     2u,
     0.18f,
     46.0f,
     true},
    {"earth_quake",
     ParticleKind::RockDebris,
     ParticleKind::DesertSand,
     {0xECC47Cu, 0x9C6834u},
     LightImpulsePreset::Earth,
     VisualLuminanceTier::ElementalGlow,
     0.32f,
     0.96f,
     0.46f,
     0.56f,
     2.4f,
     kConeWide,
     0.70f,
     6u,
     5u,
     0u,
     2u,
     0.30f,
     60.0f,
     false},
    {"tidal_surge",
     ParticleKind::WaterDroplet,
     ParticleKind::RainSplash,
     {0xB8F0FFu, 0x287CE0u},
     LightImpulsePreset::Ice,
     VisualLuminanceTier::ElementalGlow,
     0.36f,
     0.90f,
     0.40f,
     0.42f,
     2.2f,
     kConeWide,
     0.76f,
     6u,
     4u,
     1u,
     2u,
     0.24f,
     52.0f,
     true},
    {"holy_radiance",
     ParticleKind::HolyMote,
     ParticleKind::SacredSigil,
     {0xFFF8D0u, 0x7CF4B8u},
     LightImpulsePreset::Holy,
     VisualLuminanceTier::RadiantUltimate,
     0.24f,
     1.05f,
     0.50f,
     -0.22f,
     2.0f,
     kPiRad,
     0.94f,
     6u,
     2u,
     3u,
     4u,
     0.30f,
     62.0f,
     false},
    {"dark_void",
     ParticleKind::VoidWisp,
     ParticleKind::ArcaneSpark,
     {0xC898FFu, 0x382068u},
     LightImpulsePreset::Arcane,
     VisualLuminanceTier::ElementalGlow,
     0.26f,
     0.94f,
     0.46f,
     -0.10f,
     2.2f,
     kPiRad,
     0.82f,
     5u,
     4u,
     1u,
     2u,
     0.22f,
     50.0f,
     false},
    {"breath_stream",
     ParticleKind::FlameCinder,
     ParticleKind::CrystalSparkle,
     {0xFFE48Cu, 0xF05828u},
     LightImpulsePreset::Fire,
     VisualLuminanceTier::RadiantUltimate,
     0.56f,
     0.92f,
     0.38f,
     -0.08f,
     1.8f,
     kConeTight,
     0.92f,
     8u,
     4u,
     1u,
     2u,
     0.26f,
     56.0f,
     true},
    {"heal_bloom",
     ParticleKind::HolyMote,
     ParticleKind::StarGlimmer,
     {0xA4FFD0u, 0xFFF2A8u},
     LightImpulsePreset::Heal,
     VisualLuminanceTier::ElementalGlow,
     0.16f,
     0.84f,
     0.56f,
     -0.24f,
     1.8f,
     kConeWide,
     0.78f,
     5u,
     4u,
     2u,
     3u,
     0.0f,
     42.0f,
     false},
    {"revive_pillar",
     ParticleKind::SacredSigil,
     ParticleKind::HolyMote,
     {0xFFF8D8u, 0x8CE8FFu},
     LightImpulsePreset::Holy,
     VisualLuminanceTier::RadiantUltimate,
     0.20f,
     1.15f,
     0.62f,
     -0.26f,
     1.6f,
     kConeTight,
     0.95f,
     3u,
     6u,
     4u,
     5u,
     0.32f,
     64.0f,
     false},
    {"stat_buff_aura",
     ParticleKind::AuraMote,
     ParticleKind::LightBeam,
     {0xFFB068u, 0xDC4C28u},
     LightImpulsePreset::Custom,
     VisualLuminanceTier::SubtleGlint,
     0.18f,
     0.80f,
     0.48f,
     -0.20f,
     1.8f,
     kConeWide,
     0.68f,
     4u,
     2u,
     2u,
     2u,
     0.0f,
     38.0f,
     false},
    {"ward_barrier",
     ParticleKind::ShieldHex,
     ParticleKind::StarGlimmer,
     {0x8CE4FFu, 0x5C98E8u},
     LightImpulsePreset::Ice,
     VisualLuminanceTier::ElementalGlow,
     0.14f,
     1.08f,
     0.52f,
     -0.06f,
     2.2f,
     kPiRad,
     0.82f,
     3u,
     4u,
     1u,
     3u,
     0.16f,
     44.0f,
     false},
    {"stance_focus",
     ParticleKind::AuraMote,
     ParticleKind::ShimmerGlint,
     {0x7CEBFFu, 0x6280E8u},
     LightImpulsePreset::Arcane,
     VisualLuminanceTier::SubtleGlint,
     0.20f,
     0.78f,
     0.44f,
     -0.18f,
     2.0f,
     kConeTight,
     0.74f,
     4u,
     3u,
     2u,
     2u,
     0.0f,
     40.0f,
     false},
    {"venom_cloud",
     ParticleKind::VenomBubble,
     ParticleKind::AuraMote,
     {0x9BC44Eu, 0x4E6828u},
     LightImpulsePreset::Custom,
     VisualLuminanceTier::NonLuminous,
     0.14f,
     0.84f,
     0.58f,
     -0.14f,
     1.8f,
     kPiRad,
     0.30f,
     5u,
     3u,
     0u,
     0u,
     0.0f,
     36.0f,
     false},
    {"status_spiral",
     ParticleKind::StatusSpiral,
     ParticleKind::VoidWisp,
     {0xC498FFu, 0x624898u},
     LightImpulsePreset::Arcane,
     VisualLuminanceTier::SubtleGlint,
     0.18f,
     0.90f,
     0.52f,
     -0.10f,
     2.0f,
     kPiRad,
     0.58f,
     4u,
     3u,
     0u,
     1u,
     0.0f,
     38.0f,
     false},
    {"sonic_pulse",
     ParticleKind::SoundWave,
     ParticleKind::ImpactRing,
     {0xB8F2FFu, 0x7098F0u},
     LightImpulsePreset::Wind,
     VisualLuminanceTier::SubtleGlint,
     0.38f,
     1.10f,
     0.34f,
     0.0f,
     2.4f,
     kPiRad,
     0.72f,
     3u,
     2u,
     0u,
     2u,
     0.26f,
     54.0f,
     false},
    {"drain_siphon",
     ParticleKind::VoidWisp,
     ParticleKind::HolyMote,
     {0xE2A4FFu, 0x8CF4C8u},
     LightImpulsePreset::Arcane,
     VisualLuminanceTier::ElementalGlow,
     0.46f,
     0.78f,
     0.40f,
     -0.06f,
     2.2f,
     kConeTight,
     0.80f,
     5u,
     4u,
     0u,
     2u,
     0.16f,
     44.0f,
     true},
    {"transform_shift",
     ParticleKind::AuraMote,
     ParticleKind::SacredSigil,
     {0xFFD888u, 0xE86428u},
     LightImpulsePreset::Transform,
     VisualLuminanceTier::RadiantUltimate,
     0.36f,
     1.08f,
     0.56f,
     -0.22f,
     2.2f,
     kPiRad,
     0.94f,
     7u,
     3u,
     4u,
     5u,
     0.38f,
     68.0f,
     false},
}};

} // namespace

PigmentPair ResolveTransformPigment(u8 form_index) noexcept {
    constexpr std::array<PigmentPair, kTransformPaletteCount> kPalette = {{
        {0xDCEEFFu, 0x7AA6E8u}, {0xFFD488u, 0xD8682Cu}, {0xE0F2FFu, 0x6C9CE8u}, {0xE8C884u, 0x9E6E38u},
        {0xFFF4C8u, 0x7AE4FFu}, {0xFFD474u, 0x58B8FFu}, {0xFFE07Au, 0xE83818u}, {0xFFAE70u, 0x984830u},
        {0xFF8450u, 0xC82028u}, {0xFFDCA0u, 0xE07834u}, {0x9EF2E0u, 0x6C98FFu}, {0xA68CE8u, 0x42306Cu},
        {0xBEE8FFu, 0x5C8CE0u}, {0xEAD294u, 0x9A723Cu}, {0xB8F6B4u, 0x5AC890u}, {0xB8F0FFu, 0x7098F0u},
        {0xC4E8FFu, 0x7C88F0u}, {0xFFD088u, 0xD06034u}, {0xFFE098u, 0xC84E28u}, {0xB8ECFFu, 0x5E7EE8u},
        {0xE2C4FFu, 0x6280E8u}, {0xC8FFE0u, 0x5AC89Au}, {0xD8FFBAu, 0x64C87Au}, {0xD8F4FFu, 0x5098E0u},
        {0xE0EEFFu, 0x86A4D8u}, {0xFF9A40u, 0xC83A20u},
    }};
    return form_index < kPalette.size() ? kPalette[form_index] : kPalette[0];
}

PigmentPair ResolveStatBuffPigment(u8 stat_index) noexcept {
    constexpr std::array<PigmentPair, kStatBuffPaletteCount> kPalette = {{
        {0xFFB068u, 0xDC4C28u},
        {0xEAD288u, 0xA48844u},
        {0x9EF6C8u, 0x4CC89Eu},
        {0x96DCFFu, 0x6280E8u},
    }};
    return stat_index < kPalette.size() ? kPalette[stat_index] : kPalette[0];
}

ElementalVisualSignature ResolveElementalSignature(ElementKind element) noexcept {
    const usize idx = core::ToIndex(element);
    return idx < kElementSignatures.size() ? kElementSignatures[idx] : kNeutralSignature;
}

ElementalVisualSignature ResolveElementalSignature(u16 element_mask) noexcept {
    for (const ElementMaskRule& rule : kElementMaskRules) {
        if ((element_mask & rule.mask) != 0u) {
            return ResolveElementalSignature(rule.kind);
        }
    }
    return kNeutralSignature;
}

ActorAuraSignature ResolveActorAuraSignature(const ActorAuraInput& actor) noexcept {
    if ((actor.aura_flags & kAuraFlagActive) == 0u) {
        return {};
    }
    if ((actor.aura_flags & kAuraFlagTransform) != 0u) {
        return MakeAura(AuraTier::Transform, kTransformShaderKind, 1.0f,
                        ResolveTransformPigment(actor.form_or_stat_hint));
    }
    if ((actor.aura_flags & kAuraFlagWard) != 0u) {
        return MakeAura(AuraTier::Ward, kWardShaderKind, 1.0f, kWardPigment);
    }
    if ((actor.aura_flags & kAuraFlagStance) != 0u) {
        const bool focus_palette = actor.stance_focused || actor.form_or_stat_hint >= kStanceFocusHintMin;
        return MakeAura(AuraTier::Stance, kStanceShaderKind, actor.stance_focused ? 1.0f : kStanceIdleBeamStrength,
                        focus_palette ? kStanceFocusPigment : kStanceDefaultPigment);
    }
    if ((actor.aura_flags & kAuraFlagStatBuff) != 0u) {
        return MakeAura(AuraTier::StatBuff, kStatBuffShaderKind, kDefaultAuraBeamStrength,
                        ResolveStatBuffPigment(actor.form_or_stat_hint));
    }
    if ((actor.aura_flags & kAuraFlagPoisoned) != 0u) {
        return MakeAura(AuraTier::Ailment, kAilmentShaderKind, 0.0f, kPoisonPigment);
    }
    if ((actor.aura_flags & kAuraFlagCurse) != 0u) {
        return MakeAura(AuraTier::Ailment, kAilmentShaderKind, 0.0f, kCursePigment);
    }
    return {};
}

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
    return VisualViewportCoord{
        .norm_x = raw_x,
        .norm_y = raw_y,
        .screen_x = screen_x,
        .screen_y = screen_y,
        .in_view = in_view,
    };
}

VisualViewportCoord MapOptionalScreenToVisualCoord(const OptionalCoordSpec& spec) noexcept {
    if (spec.raw_x == spec.unset_sentinel || spec.raw_y == spec.unset_sentinel) {
        const f32 logical_w = std::max(kDefaultVisualViewportW, spec.viewport_w);
        const f32 logical_h = std::max(kDefaultVisualViewportH, spec.viewport_h);
        const f32 margin_x = 0.5f * (logical_w - kDefaultVisualViewportW);
        return VisualViewportCoord{
            .norm_x = std::clamp((spec.fallback_x + margin_x) / logical_w, kNormXMin, kNormXMax),
            .norm_y = std::clamp(spec.fallback_y / logical_h, kNormYMin, kNormYMax),
            .screen_x = spec.fallback_x,
            .screen_y = spec.fallback_y,
            .in_view = true,
        };
    }
    return MapScreenToVisualCoord(static_cast<f32>(spec.raw_x), static_cast<f32>(spec.raw_y), spec.viewport_w,
                                  spec.viewport_h);
}

f32 ComputeVisualTrajectoryAngle(const VisualViewportCoord& from, const VisualViewportCoord& to,
                                 f32 fallback_rad) noexcept {
    const f32 dx = to.screen_x - from.screen_x;
    const f32 dy = to.screen_y - from.screen_y;
    if ((dx * dx) + (dy * dy) < kMinTrajectoryDistSq) {
        return fallback_rad;
    }
    return std::atan2(dy, dx);
}

f32 EvaluateImpactPulseEnvelope(f32 elapsed_sec, f32 duration_sec, f32 attack_sec, f32 decay_power) noexcept {
    if (duration_sec <= 0.0f || elapsed_sec <= 0.0f || elapsed_sec >= duration_sec) {
        return 0.0f;
    }
    const f32 clamped_attack = std::clamp(attack_sec, 0.0f, duration_sec);
    if (clamped_attack > 0.0f && elapsed_sec < clamped_attack) {
        return elapsed_sec / clamped_attack;
    }
    const f32 decay_span = duration_sec - clamped_attack;
    if (decay_span <= 0.0f) {
        return 0.0f;
    }
    const f32 rem = std::clamp((duration_sec - elapsed_sec) / decay_span, 0.0f, 1.0f);
    const f32 power = std::clamp(decay_power, kPulseDecayPowerMin, kPulseDecayPowerMax);
    return std::pow(rem, power);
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

VisualMotifDesc MakeSustainedMoteMotif(const VisualViewportCoord& anchor, const SustainedMoteSpec& spec) noexcept {
    VisualMotifDesc motif = MakeBurstMotif(anchor, ParticleEmitParams{
                                                       .kind = spec.kind,
                                                       .layer = ParticleLayer::Effect,
                                                       .count = 1u,
                                                       .origin_x = anchor.norm_x,
                                                       .origin_y = anchor.norm_y,
                                                       .spread_x = kMoteSpreadX,
                                                       .spread_y = kMoteSpreadY,
                                                       .speed = spec.speed,
                                                       .size = kMoteSize,
                                                       .life_sec = spec.life_sec,
                                                       .emissive = spec.emissive,
                                                       .color_rgb = spec.pigment.start_rgb,
                                                       .end_color_rgb = spec.pigment.end_rgb,
                                                       .alpha_scale = spec.alpha_scale,
                                                       .dir_angle_rad = kUpAngle,
                                                       .cone_half_angle_rad = kPiRad,
                                                       .gravity = spec.gravity,
                                                       .drag = kPresenceDrag,
                                                   });
    motif.kind = VisualMotifKind::SustainedMote;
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

namespace {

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
            motif.preset_impulse_scale = std::min(scale, kMaxPresetImpulseScale);
        } else {
            constexpr f32 kCustomImpulsePeakPerScale = 0.18f;
            constexpr f32 kCustomImpulseDurationSec = 0.22f;
            motif.custom_impulse_rgb = pigment.start_rgb;
            motif.custom_impulse_radius = preset.wave_radius;
            motif.custom_impulse_peak = std::min(kCustomImpulsePeakPerScale * scale, kMaxCustomImpulsePeak);
            motif.custom_impulse_duration_sec = kCustomImpulseDurationSec;
        }
    }
    if (preset.wave_intensity > 0.0f) {
        constexpr f32 kMaxWaveScale = 1.25f;
        constexpr f32 kWaveDurationSec = 0.26f;
        motif.trigger_wave = true;
        motif.wave = ImpactPulseDesc{
            .screen_x = params.anchor.screen_x,
            .screen_y = params.anchor.screen_y,
            .intensity = preset.wave_intensity * std::min(kMaxWaveScale, scale),
            .radius = preset.wave_radius,
            .duration_sec = kWaveDurationSec,
            .color_rgb = pigment.start_rgb,
            .shockwave = true,
        };
    }
}

} // namespace

VisualMotifDesc MakeCombatMotif(CombatMotifId id, const CombatMotifParams& params) noexcept {
    constexpr f32 kPrimarySpreadX = 0.036f;
    constexpr f32 kPrimarySpreadY = 0.030f;
    constexpr f32 kPrimaryAlphaScale = 0.85f;
    constexpr f32 kSecondarySpreadX = 0.045f;
    constexpr f32 kSecondarySpreadY = 0.035f;
    constexpr f32 kSecondarySpeedFactor = 0.65f;
    constexpr f32 kSecondarySizeFactor = 0.85f;
    constexpr f32 kSecondaryLifeFactor = 0.90f;
    constexpr f32 kSecondaryEmissiveFactor = 0.90f;
    constexpr f32 kSecondaryAlphaScale = 0.78f;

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
    const f32 dir =
        params.has_trajectory ? ComputeVisualTrajectoryAngle(params.origin, params.anchor, kUpAngle) : kUpAngle;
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
                                                              .spread_x = kPrimarySpreadX,
                                                              .spread_y = kPrimarySpreadY,
                                                              .speed = preset.speed * scale,
                                                              .size = preset.size,
                                                              .life_sec = preset.life_sec,
                                                              .emissive = preset.emissive,
                                                              .color_rgb = pigment.start_rgb,
                                                              .end_color_rgb = pigment.end_rgb,
                                                              .alpha_scale = kPrimaryAlphaScale,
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
        .spread_x = kSecondarySpreadX,
        .spread_y = kSecondarySpreadY,
        .speed = preset.speed * kSecondarySpeedFactor,
        .size = preset.size * kSecondarySizeFactor,
        .life_sec = preset.life_sec * kSecondaryLifeFactor,
        .emissive = preset.emissive * kSecondaryEmissiveFactor,
        .color_rgb = pigment.start_rgb,
        .end_color_rgb = pigment.end_rgb,
        .alpha_scale = kSecondaryAlphaScale,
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
    if (motif.luminance == VisualLuminanceTier::NonLuminous) {
        return 0u;
    }
    f32 radius = 0.0f;
    f32 peak = 0.0f;
    f32 duration = 0.0f;
    u32 rgb = motif.custom_impulse_rgb & kRgbMask;

    if (motif.use_preset_impulse && motif.preset_impulse_scale > kMinPresetImpulseScale) {
        const f32 clamped_scale = std::min(motif.preset_impulse_scale, kMaxPresetImpulseScale);
        radius = kFallbackImpulseRadius;
        peak = std::min(kFallbackImpulsePeakBase * clamped_scale, kMaxCustomImpulsePeak);
        duration = kFallbackImpulseDurationSec;
        rgb = ImpulsePresetRgb(motif.impulse_preset, motif.custom_impulse_rgb);
    } else if (motif.custom_impulse_peak > kMinCustomImpulsePeak) {
        radius = std::max(kMinCustomImpulseRadius, motif.custom_impulse_radius);
        peak = std::min(motif.custom_impulse_peak, kMaxCustomImpulsePeak);
        duration = std::clamp(motif.custom_impulse_duration_sec, kPulseDurationMinSec, kPulseDurationMaxSec);
    } else {
        return 0u;
    }

    const u32 impulse_id = m_next_impulse_id++;
    const LocalLightSlot slot{
        .position = Vec3{motif.anchor.screen_x, motif.anchor.screen_y, 0.0f},
        .radius = radius,
        .linear_color = Rgb24ToLinearVec3(rgb),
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
    if (m_policy.vanilla_disabled || !motif.anchor.in_view) {
        return {};
    }
    VisualDispatchResult res{};
    if (gates.allow_particles) {
        if (motif.emit_primary && motif.primary.count > 0u) {
            res.emitted_particles += pool.Emit(motif.primary);
        }
        if (motif.emit_secondary && motif.secondary.count > 0u) {
            res.emitted_particles += pool.Emit(motif.secondary);
        }
    }
    if (m_policy.flash_reduction) {
        return res;
    }
    if (gates.allow_particles && !m_policy.reduced_motion) {
        res.emitted_particles += EmitCascade(motif, pool);
    }
    if (gates.allow_impulses) {
        res.impulse_id = DispatchMotifImpulse(motif);
    }
    if (gates.allow_waves && !m_policy.reduced_motion && motif.trigger_wave &&
        motif.wave.intensity > kMinPulseIntensity) {
        res.wave_triggered = TriggerImpactPulse(motif.wave);
    }
    return res;
}

bool VisualFxSystem::TriggerImpactPulse(const ImpactPulseDesc& pulse) noexcept {
    if (m_policy.vanilla_disabled || pulse.intensity <= kMinPulseIntensity ||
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
    const f32 duration = std::clamp(pulse.duration_sec, kPulseDurationMinSec, kPulseDurationMaxSec);
    const f32 attack = std::clamp(pulse.attack_sec, 0.0f, duration);
    const f32 decay_pow = std::clamp(pulse.decay_power, kPulseDecayPowerMin, kPulseDecayPowerMax);
    const f32 peak = std::clamp(pulse.intensity, 0.0f, kPulseIntensityMax);

    m_impact_pulses[target] = ImpactPulse{
        .screen_x = pulse.screen_x,
        .screen_y = pulse.screen_y,
        .peak_intensity = peak,
        .current_intensity = 0.0f,
        .radius = std::clamp(pulse.radius, kPulseRadiusMin, kPulseRadiusMax),
        .elapsed_sec = 0.0f,
        .duration_sec = duration,
        .attack_sec = attack,
        .decay_power = decay_pow,
        .color_rgb = pulse.color_rgb & kRgbMask,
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
            const f32 env =
                EvaluateImpactPulseEnvelope(pulse.elapsed_sec, pulse.duration_sec, pulse.attack_sec, pulse.decay_power);
            pulse.current_intensity = pulse.peak_intensity * env;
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
        const bool stronger =
            !found || pulse.current_intensity > out.current_intensity ||
            (pulse.current_intensity == out.current_intensity && pulse.peak_intensity > out.peak_intensity);
        if (stronger) {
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
    if (m_policy.vanilla_disabled || !light.active || light.intensity <= 0.0f || light.radius <= 0.0f) {
        return false;
    }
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
    if (light.intensity <= weakest_intensity) {
        return false;
    }
    m_local_lights[weakest_idx] = light;
    return true;
}

void VisualFxSystem::ClearShadowCasters() noexcept {
    m_shadow_casters = {};
    m_shadow_caster_count = 0u;
}

bool VisualFxSystem::SubmitShadowCaster(const ShadowCasterDesc& caster) noexcept {
    if (m_policy.vanilla_disabled || !caster.active || caster.radius <= 0.0f) {
        return false;
    }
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

void VisualFxSystem::Reset() noexcept {
    ClearImpactPulses();
    ClearLocalLights();
    ClearShadowCasters();
}

} // namespace client
