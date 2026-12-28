#include <engine/client/render/weather_particles.hpp>
#include <engine/core/toml/toml.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace client {

namespace {

constexpr f32 kPi = std::numbers::pi_v<f32>;
constexpr f32 kPi2 = 2.0f * kPi;
constexpr f32 kMaxDtSec = 0.1f;
constexpr f32 kMinLifeSec = 0.05f;
constexpr f32 kMaxIntensity = 2.0f;
constexpr f64 kMaxLightGain = 4.0;
constexpr f32 kByteMax = 255.0f;
constexpr f32 kInv255 = 1.0f / 255.0f;
constexpr f32 kSplashGroundMinY = 0.62f;
constexpr f32 kSplashGroundMaxY = 0.96f;
constexpr f32 kMinEmissiveForLight = 0.35f;
constexpr u32 kRgbMask = 0xFFFFFFu;
constexpr u32 kChannelMask = 0xFFu;
constexpr u32 kRedShift = 16u;
constexpr u32 kGreenShift = 8u;
constexpr u32 kDecimalBase = 10u;

// Xorshift32 parameters and 24-bit mantissa normalization.
constexpr u32 kRngShiftA = 13u;
constexpr u32 kRngShiftB = 17u;
constexpr u32 kRngShiftC = 5u;
constexpr f32 kInv24BitRange = 1.0f / 16777216.0f;

// Particle bit flags.
constexpr u8 kParticleFlagVelocityAligned = 1u << 0u;
constexpr u8 kParticleFlagWorldAnchored = 1u << 1u;
constexpr u8 kParticleFlagOklabShift = 1u << 2u;
constexpr u8 kParticleFlagAnimatedLifetime = 1u << 3u;
constexpr f32 kAnimatedKindFracBase = 0.125f;
constexpr f32 kAnimatedKindFracSpan = 0.25f;

// Emission and simulation constants.
constexpr f32 kFrontLayerChance = 0.35f;
constexpr f32 kEmitMinSizeScale = 0.25f;
constexpr f32 kEmitDefaultSize = 6.0f;
constexpr f32 kEmitRainVx = -0.10f;
constexpr f32 kEmitRainMinSpeed = 0.9f;
constexpr f32 kEmitRainWidth = 2.2f;
constexpr f32 kEmitRainHeight = 20.0f;
constexpr f32 kEmitSandMinSpeed = 0.6f;
constexpr f32 kEmitSandVyMin = -0.04f;
constexpr f32 kEmitSandVyMax = 0.06f;
constexpr f32 kEmitSandWidth = 18.0f;
constexpr f32 kEmitSandHeight = 2.5f;
constexpr f32 kEmitSplashWidth = 12.0f;
constexpr f32 kEmitSplashHeight = 6.0f;
constexpr f32 kEmitBeamWidth = 5.5f;
constexpr f32 kEmitBeamHeight = 28.0f;
constexpr f32 kEmitStarScale = 1.15f;
constexpr f32 kEmitRingScale = 1.45f;
constexpr f32 kEmitSlashStretchX = 1.65f;
constexpr f32 kEmitSlashHeightY = 0.72f;
constexpr f32 kEmitSlashAlignedY = 1.15f;
constexpr f32 kEmitSlashMinW = 9.0f;
constexpr f32 kEmitSlashMinH = 6.0f;
constexpr f32 kEmitDefaultAlpha = 0.64f;
constexpr f32 kEmitSpeedMinMul = 0.45f;
constexpr f32 kEmitSpeedMaxMul = 1.15f;
constexpr f32 kVelocityStretchX = 1.85f;
constexpr f32 kVelocityStretchY = 0.48f;
constexpr f32 kFullConeThreshold = kPi - 1.0e-4f;
constexpr f32 kMinVelAlignLenSq = 1.0e-4f;
constexpr f32 kMinAlphaScale = 0.1f;
constexpr f32 kMaxAlphaScale = 1.5f;
constexpr f32 kColorEps = 1.0e-4f;

constexpr f32 kSnowSwayFreq = 2.4f;
constexpr f32 kSnowSwayAmp = 0.08f;
constexpr f32 kFireflySwayFreqX = 1.8f;
constexpr f32 kFireflySwayFreqY = 2.2f;
constexpr f32 kFireflySwayAmp = 0.05f;
constexpr f32 kRainSplashChanceRate = 4.5f;
constexpr f32 kRainSplashInitW = 10.0f;
constexpr f32 kRainSplashInitH = 5.0f;
constexpr f32 kRainSplashLife = 0.24f;
constexpr f32 kRainSplashR = 0.82f;
constexpr f32 kRainSplashG = 0.91f;
constexpr f32 kRainSplashB = 1.0f;
constexpr f32 kRainSplashA = 0.55f;
constexpr f32 kRainSplashGrowX = 26.0f;
constexpr f32 kRainSplashGrowY = 13.0f;
constexpr f32 kBoundsMin = -0.25f;
constexpr f32 kBoundsMaxX = 1.25f;
constexpr f32 kBoundsMaxY = 1.2f;

constexpr f32 kMinVisibleAlpha = 0.004f;
constexpr f32 kTwinkleBase = 0.55f;
constexpr f32 kTwinkleAmp = 0.45f;
constexpr f32 kTwinkleFreq = 7.5f;
constexpr f32 kFadeInEnd = 0.12f;
constexpr f32 kFadeOutSpan = 1.0f - kFadeInEnd;
constexpr f32 kFadeOutDenom = kFadeOutSpan * kFadeOutSpan * kFadeOutSpan;
constexpr f32 kSmoothstepThree = 3.0f;

constexpr f32 kLightIntensityScale = 0.20f;
constexpr f32 kLightIntensityMax = 0.42f;
constexpr f32 kLightIntensityMin = 0.02f;
constexpr f32 kLightRadiusBase = 28.0f;
constexpr f32 kLightRadiusSizeScale = 2.5f;

// IEC 61966-2-1 sRGB transfer constants.
constexpr f32 kSrgbLinearCut = 0.04045f;
constexpr f32 kLinearSrgbCut = 0.0031308f;
constexpr f32 kSrgbLinearDiv = 12.92f;
constexpr f32 kSrgbCurveOff = 0.055f;
constexpr f32 kSrgbCurveDiv = 1.055f;
constexpr f32 kSrgbExp = 2.4f;
constexpr f32 kInvSrgbExp = 1.0f / 2.4f;

// Bjorn Ottosson exact 3x3 Oklab matrices (including corrected blue-channel M sign -0.7034186147f).
struct Matrix3 {
    Vec3 row0;
    Vec3 row1;
    Vec3 row2;
};

constexpr Matrix3 kLinearToLms{
    Vec3{0.4122214708f, 0.5363325363f, 0.0514459929f},
    Vec3{0.2119034982f, 0.6806995451f, 0.1073969566f},
    Vec3{0.0883024619f, 0.2817188376f, 0.6299787005f},
};
constexpr Matrix3 kLmsCbrtToOklab{
    Vec3{0.2104542553f, 0.7936177850f, -0.0040720468f},
    Vec3{1.9779984951f, -2.4285922050f, 0.4505937099f},
    Vec3{0.0259040371f, 0.7827717662f, -0.8086757660f},
};
constexpr Matrix3 kOklabToLmsCbrt{
    Vec3{1.0f, 0.3963377774f, 0.2158037573f},
    Vec3{1.0f, -0.1055613458f, -0.0638541728f},
    Vec3{1.0f, -0.0894841775f, -1.2914855480f},
};
constexpr Matrix3 kLmsToLinear{
    Vec3{4.0767416621f, -3.3077115913f, 0.2309699292f},
    Vec3{-1.2684380046f, 2.6097574011f, -0.3413193965f},
    Vec3{-0.0041960863f, -0.7034186147f, 1.7076147010f},
};

struct Range {
    f32 lo = 0.0f;
    f32 hi = 0.0f;
};

struct RainSpec {
    f32 wind_bias = 0.0f;
    Range vy{};
    f32 sx = 0.0f;
    f32 sy = 0.0f;
    f32 alpha = 0.0f;
};

constexpr Range kRainXRange{-0.08f, 1.18f};
constexpr f32 kRainStartY = -0.06f;
constexpr Range kRainLifeRange{0.65f, 0.95f};
constexpr f32 kRainBaseR = 0.72f;
constexpr f32 kRainBaseG = 0.84f;
constexpr RainSpec kRainNormal{-0.10f, {1.05f, 1.40f}, 2.0f, 18.0f, 0.34f};
constexpr RainSpec kRainStorm{-0.32f, {1.45f, 1.85f}, 2.6f, 24.0f, 0.44f};

struct SnowSpec {
    Range size{};
    f32 wind_bias = 0.0f;
    Range vy{};
    f32 alpha = 0.0f;
};

constexpr Range kSnowXRange{-0.10f, 1.15f};
constexpr f32 kSnowStartY = -0.04f;
constexpr Range kSnowLifeRange{3.2f, 5.8f};
constexpr f32 kSnowBaseR = 0.96f;
constexpr f32 kSnowBaseG = 0.98f;
constexpr SnowSpec kSnowNormal{{2.4f, 5.2f}, -0.04f, {0.11f, 0.22f}, 0.46f};
constexpr SnowSpec kSnowBlizzard{{3.0f, 6.2f}, -0.45f, {0.32f, 0.52f}, 0.54f};

constexpr Range kFireflySize{6.0f, 10.5f};
constexpr Range kFireflyX{0.05f, 0.95f};
constexpr Range kFireflyY{0.15f, 0.88f};
constexpr Range kFireflyVx{-0.03f, 0.03f};
constexpr Range kFireflyVy{-0.03f, 0.02f};
constexpr Range kFireflyLife{3.5f, 6.5f};
constexpr f32 kFireflyG = 0.92f;
constexpr f32 kFireflyB = 0.42f;
constexpr f32 kFireflyAlpha = 0.64f;
constexpr f32 kFireflyEmissive = 0.68f;

constexpr Range kEmberSize{3.5f, 7.2f};
constexpr Range kEmberX{0.02f, 0.98f};
constexpr Range kEmberY{0.75f, 1.05f};
constexpr Range kEmberVxBias{-0.08f, 0.10f};
constexpr Range kEmberVy{-0.34f, -0.14f};
constexpr Range kEmberLife{1.8f, 3.6f};
constexpr f32 kEmberG = 0.48f;
constexpr f32 kEmberB = 0.16f;
constexpr f32 kEmberAlpha = 0.68f;

struct SandSpec {
    Range vx{};
    Range vy{};
    f32 sx = 0.0f;
    f32 sy = 0.0f;
    Range life{};
    f32 r = 0.0f;
    f32 g = 0.0f;
    f32 b = 0.0f;
    f32 alpha = 0.0f;
};

constexpr f32 kSandstormStartX = -0.06f;
constexpr Range kSandYRange{0.05f, 0.95f};
constexpr SandSpec kSandstormSpec{{0.85f, 1.45f}, {-0.04f, 0.09f}, 22.0f, 2.8f, {0.85f, 1.35f},
                                  0.86f,          0.69f,           0.42f, 0.42f};
constexpr SandSpec kDustSpec{{0.05f, 0.14f}, {-0.02f, 0.03f}, 7.0f, 3.2f, {2.8f, 5.2f}, 0.84f, 0.78f, 0.64f, 0.28f};

constexpr Range kCrystalSize{5.5f, 10.0f};
constexpr f32 kCrystalCyanChance = 0.65f;
constexpr Range kCrystalX{0.06f, 0.94f};
constexpr Range kCrystalY{0.10f, 0.90f};
constexpr Range kCrystalVx{-0.02f, 0.02f};
constexpr Range kCrystalVy{-0.07f, -0.02f};
constexpr Range kCrystalLife{1.8f, 3.8f};
constexpr f32 kCrystalCyanR = 0.45f;
constexpr f32 kCrystalCyanG = 0.95f;
constexpr f32 kCrystalGoldG = 0.86f;
constexpr f32 kCrystalGoldB = 0.48f;
constexpr f32 kCrystalAlpha = 0.68f;
constexpr f32 kCrystalEmissive = 0.65f;

constexpr Range kLeafSize{5.5f, 9.0f};
constexpr f32 kLeafPetalChance = 0.45f;
constexpr Range kLeafX{-0.05f, 1.05f};
constexpr f32 kLeafStartY = -0.04f;
constexpr Range kLeafVxBias{-0.06f, 0.08f};
constexpr Range kLeafVy{0.11f, 0.20f};
constexpr f32 kLeafAspect = 0.75f;
constexpr Range kLeafLife{3.5f, 6.2f};
constexpr f32 kPetalR = 0.96f;
constexpr f32 kPetalG = 0.68f;
constexpr f32 kPetalB = 0.74f;
constexpr f32 kLeafR = 0.62f;
constexpr f32 kLeafG = 0.80f;
constexpr f32 kLeafB = 0.36f;
constexpr f32 kLeafAlpha = 0.58f;

// Ambient spawn rates (particles/sec at intensity = 1.0).
constexpr f32 kRateRain = 140.0f;
constexpr f32 kRateStorm = 260.0f;
constexpr f32 kRateSnow = 42.0f;
constexpr f32 kRateBlizzard = 125.0f;
constexpr f32 kRateDust = 16.0f;
constexpr f32 kRateFireflies = 10.0f;
constexpr f32 kRateEmbers = 36.0f;
constexpr f32 kRateSandstorm = 165.0f;
constexpr f32 kRateCrystal = 24.0f;
constexpr f32 kRateLeaves = 14.0f;

[[nodiscard]] constexpr f32 DotRow(Vec3 row, Vec3 v) noexcept {
    return (row.x * v.x) + (row.y * v.y) + (row.z * v.z);
}

[[nodiscard]] f32 SrgbChannelToLinear(f32 c) noexcept {
    const f32 v = std::clamp(c, 0.0f, 1.0f);
    return v <= kSrgbLinearCut ? (v / kSrgbLinearDiv) : std::pow((v + kSrgbCurveOff) / kSrgbCurveDiv, kSrgbExp);
}

[[nodiscard]] f32 LinearChannelToSrgb(f32 c) noexcept {
    const f32 v = std::clamp(c, 0.0f, 1.0f);
    return v <= kLinearSrgbCut ? (v * kSrgbLinearDiv) : ((kSrgbCurveDiv * std::pow(v, kInvSrgbExp)) - kSrgbCurveOff);
}

[[nodiscard]] bool EqualsAsciiIgnoreCase(StrView lhs, StrView rhs) noexcept {
    if (lhs.size() != rhs.size()) return false;
    for (usize i = 0u; i < lhs.size(); ++i) {
        const core::c8 ca = lhs[i];
        const core::c8 cb = rhs[i];
        const core::c8 la = (ca >= 'A' && ca <= 'Z') ? static_cast<core::c8>(ca + ('a' - 'A')) : ca;
        const core::c8 lb = (cb >= 'A' && cb <= 'Z') ? static_cast<core::c8>(cb + ('a' - 'A')) : cb;
        if (la != lb) return false;
    }
    return true;
}

[[nodiscard]] f32 SpawnRateFor(const WeatherConfig& cfg) noexcept {
    if (!cfg.enabled || cfg.intensity <= 0.0f) return 0.0f;
    const f32 scale = std::clamp(cfg.intensity, 0.0f, kMaxIntensity);
    switch (cfg.preset) {
    case WeatherPreset::Rain:
        return kRateRain * scale;
    case WeatherPreset::Storm:
        return kRateStorm * scale;
    case WeatherPreset::Snow:
        return kRateSnow * scale;
    case WeatherPreset::Blizzard:
        return kRateBlizzard * scale;
    case WeatherPreset::Dust:
        return kRateDust * scale;
    case WeatherPreset::Fireflies:
        return kRateFireflies * scale;
    case WeatherPreset::Embers:
        return kRateEmbers * scale;
    case WeatherPreset::Sandstorm:
        return kRateSandstorm * scale;
    case WeatherPreset::Crystal:
        return kRateCrystal * scale;
    case WeatherPreset::Leaves:
        return kRateLeaves * scale;
    case WeatherPreset::Clear:
        return 0.0f;
    }
    return 0.0f;
}

void EmitQuad(MutSpan<WeatherParticleVertex> out, usize& written, const QuadEmitSpec& spec) noexcept {
    const f32 x0 = spec.center.x - spec.half_size.x;
    const f32 x1 = spec.center.x + spec.half_size.x;
    const f32 y0 = spec.center.y - spec.half_size.y;
    const f32 y1 = spec.center.y + spec.half_size.y;
    out[written++] = WeatherParticleVertex{x0,         y0,         0.0f,       0.0f,      spec.rgb.x,
                                           spec.rgb.y, spec.rgb.z, spec.alpha, spec.kind, spec.emissive};
    out[written++] = WeatherParticleVertex{x1,         y0,         1.0f,       0.0f,      spec.rgb.x,
                                           spec.rgb.y, spec.rgb.z, spec.alpha, spec.kind, spec.emissive};
    out[written++] = WeatherParticleVertex{x1,         y1,         1.0f,       1.0f,      spec.rgb.x,
                                           spec.rgb.y, spec.rgb.z, spec.alpha, spec.kind, spec.emissive};
    out[written++] = WeatherParticleVertex{x0,         y1,         0.0f,       1.0f,      spec.rgb.x,
                                           spec.rgb.y, spec.rgb.z, spec.alpha, spec.kind, spec.emissive};
}

void EmitRotatedQuad(MutSpan<WeatherParticleVertex> out, usize& written, const QuadEmitSpec& spec) noexcept {
    const f32 ax = spec.dir.x * spec.half_size.x;
    const f32 ay = spec.dir.y * spec.half_size.x;
    const f32 bx = -spec.dir.y * spec.half_size.y;
    const f32 by = spec.dir.x * spec.half_size.y;
    out[written++] = WeatherParticleVertex{spec.center.x - ax - bx,
                                           spec.center.y - ay - by,
                                           0.0f,
                                           0.0f,
                                           spec.rgb.x,
                                           spec.rgb.y,
                                           spec.rgb.z,
                                           spec.alpha,
                                           spec.kind,
                                           spec.emissive};
    out[written++] = WeatherParticleVertex{spec.center.x + ax - bx,
                                           spec.center.y + ay - by,
                                           1.0f,
                                           0.0f,
                                           spec.rgb.x,
                                           spec.rgb.y,
                                           spec.rgb.z,
                                           spec.alpha,
                                           spec.kind,
                                           spec.emissive};
    out[written++] = WeatherParticleVertex{spec.center.x + ax + bx,
                                           spec.center.y + ay + by,
                                           1.0f,
                                           1.0f,
                                           spec.rgb.x,
                                           spec.rgb.y,
                                           spec.rgb.z,
                                           spec.alpha,
                                           spec.kind,
                                           spec.emissive};
    out[written++] = WeatherParticleVertex{spec.center.x - ax + bx,
                                           spec.center.y - ay + by,
                                           0.0f,
                                           1.0f,
                                           spec.rgb.x,
                                           spec.rgb.y,
                                           spec.rgb.z,
                                           spec.alpha,
                                           spec.kind,
                                           spec.emissive};
}

struct EmitMotion {
    f32 vx = 0.0f;
    f32 vy = 0.0f;
    f32 sx = 1.0f;
    f32 sy = 1.0f;
};

[[nodiscard]] EmitMotion ResolveEmitMotion(const ParticleEmitParams& params, f32 angle, f32 speed, f32 size_scale,
                                           f32 sand_vy) noexcept {
    const f32 base_size = kEmitDefaultSize * size_scale;
    EmitMotion motion{std::cos(angle) * speed, std::sin(angle) * speed, base_size, base_size};
    if (params.velocity_aligned) {
        motion.sx = base_size * kVelocityStretchX;
        motion.sy = base_size * kVelocityStretchY;
    }
    switch (params.kind) {
    case ParticleKind::Rain:
        return {kEmitRainVx, std::max(kEmitRainMinSpeed, params.speed), kEmitRainWidth * size_scale,
                kEmitRainHeight * size_scale};
    case ParticleKind::DesertSand:
        return {std::max(kEmitSandMinSpeed, params.speed), sand_vy, kEmitSandWidth * size_scale,
                kEmitSandHeight * size_scale};
    case ParticleKind::RainSplash:
        return {0.0f, 0.0f, kEmitSplashWidth * size_scale, kEmitSplashHeight * size_scale};
    case ParticleKind::LightBeam:
        if (!params.velocity_aligned) {
            motion.sx = kEmitBeamWidth * size_scale;
            motion.sy = kEmitBeamHeight * size_scale;
        }
        return motion;
    case ParticleKind::StarGlimmer:
        if (!params.velocity_aligned) {
            motion.sx = base_size * kEmitStarScale;
            motion.sy = motion.sx;
        }
        return motion;
    case ParticleKind::ImpactRing:
    case ParticleKind::SacredSigil:
    case ParticleKind::SoundWave:
    case ParticleKind::ShieldHex:
        motion.sx = base_size * kEmitRingScale;
        motion.sy = motion.sx;
        return motion;
    case ParticleKind::SlashArc:
    case ParticleKind::ClawRend:
    case ParticleKind::LightningBolt:
        if (params.velocity_aligned) {
            motion.sx = std::max(base_size * kVelocityStretchX, kEmitSlashMinW);
            motion.sy = std::max(base_size * kEmitSlashAlignedY, kEmitSlashMinH);
        } else {
            motion.sx = base_size * kEmitSlashStretchX;
            motion.sy = std::max(base_size * kEmitSlashHeightY, kEmitSlashMinH);
        }
        return motion;
    default:
        return motion;
    }
}

[[nodiscard]] u8 ResolveEmitFlags(const ParticleEmitParams& params) noexcept {
    u8 flags = 0u;
    if (params.velocity_aligned) flags |= kParticleFlagVelocityAligned;
    if (params.world_anchored) flags |= kParticleFlagWorldAnchored;
    if (params.animated_lifetime) flags |= kParticleFlagAnimatedLifetime;
    return flags;
}

[[nodiscard]] bool HasColorShift(Vec3 start_rgb, Vec3 end_rgb, bool has_end_rgb) noexcept {
    return has_end_rgb &&
           (std::abs(end_rgb.x - start_rgb.x) > kColorEps || std::abs(end_rgb.y - start_rgb.y) > kColorEps ||
            std::abs(end_rgb.z - start_rgb.z) > kColorEps);
}

[[nodiscard]] bool IsTwinklingKind(ParticleKind kind) noexcept {
    return kind == ParticleKind::Firefly || kind == ParticleKind::CrystalSparkle || kind == ParticleKind::ArcaneSpark ||
           kind == ParticleKind::HolyMote || kind == ParticleKind::AuraMote || kind == ParticleKind::ShimmerGlint ||
           kind == ParticleKind::StarGlimmer;
}

struct PresetAlias {
    StrView name;
    WeatherPreset preset;
};

struct KindAlias {
    StrView name;
    ParticleKind kind;
};

constexpr auto kPresetAliases = std::to_array<PresetAlias>({
    {"clear", WeatherPreset::Clear},         {"none", WeatherPreset::Clear},
    {"off", WeatherPreset::Clear},           {"rain", WeatherPreset::Rain},
    {"storm", WeatherPreset::Storm},         {"snow", WeatherPreset::Snow},
    {"blizzard", WeatherPreset::Blizzard},   {"dust", WeatherPreset::Dust},
    {"fireflies", WeatherPreset::Fireflies}, {"firefly", WeatherPreset::Fireflies},
    {"embers", WeatherPreset::Embers},       {"ember", WeatherPreset::Embers},
    {"ash", WeatherPreset::Embers},          {"sandstorm", WeatherPreset::Sandstorm},
    {"sand", WeatherPreset::Sandstorm},      {"crystal", WeatherPreset::Crystal},
    {"sparkles", WeatherPreset::Crystal},    {"leaves", WeatherPreset::Leaves},
    {"petals", WeatherPreset::Leaves},
});

constexpr auto kKindAliases = std::to_array<KindAlias>({
    {"rain", ParticleKind::Rain},
    {"splash", ParticleKind::RainSplash},
    {"rain_splash", ParticleKind::RainSplash},
    {"snow", ParticleKind::Snow},
    {"firefly", ParticleKind::Firefly},
    {"fireflies", ParticleKind::Firefly},
    {"ember", ParticleKind::Ember},
    {"embers", ParticleKind::Ember},
    {"sand", ParticleKind::DesertSand},
    {"desert_sand", ParticleKind::DesertSand},
    {"crystal", ParticleKind::CrystalSparkle},
    {"crystal_sparkle", ParticleKind::CrystalSparkle},
    {"sparkle", ParticleKind::CrystalSparkle},
    {"leaf", ParticleKind::LeafPetal},
    {"petal", ParticleKind::LeafPetal},
    {"leaf_petal", ParticleKind::LeafPetal},
    {"flame_cinder", ParticleKind::FlameCinder},
    {"ice_shard", ParticleKind::IceShard},
    {"arcane_spark", ParticleKind::ArcaneSpark},
    {"holy_mote", ParticleKind::HolyMote},
    {"aura_mote", ParticleKind::AuraMote},
    {"shimmer_glint", ParticleKind::ShimmerGlint},
    {"light_beam", ParticleKind::LightBeam},
    {"beam", ParticleKind::LightBeam},
    {"ray", ParticleKind::LightBeam},
    {"star_glimmer", ParticleKind::StarGlimmer},
    {"glimmer", ParticleKind::StarGlimmer},
    {"twinkle", ParticleKind::StarGlimmer},
    {"slash_arc", ParticleKind::SlashArc},
    {"impact_ring", ParticleKind::ImpactRing},
    {"claw_rend", ParticleKind::ClawRend},
    {"lightning_bolt", ParticleKind::LightningBolt},
    {"venom_bubble", ParticleKind::VenomBubble},
    {"void_wisp", ParticleKind::VoidWisp},
    {"rock_debris", ParticleKind::RockDebris},
    {"water_droplet", ParticleKind::WaterDroplet},
    {"sacred_sigil", ParticleKind::SacredSigil},
    {"status_spiral", ParticleKind::StatusSpiral},
    {"sound_wave", ParticleKind::SoundWave},
    {"shield_hex", ParticleKind::ShieldHex},
});

constexpr std::array<StrView, kWeatherPresetCount> kPresetNames = {
    "clear", "rain", "storm", "snow", "blizzard", "dust", "fireflies", "embers", "sandstorm", "crystal", "leaves",
};

constexpr std::array<StrView, kParticleKindCount> kKindNames = {
    "rain",       "rain_splash",  "snow",          "firefly",      "ember",         "desert_sand",    "crystal_sparkle",
    "leaf_petal", "flame_cinder", "ice_shard",     "arcane_spark", "holy_mote",     "aura_mote",      "shimmer_glint",
    "light_beam", "star_glimmer", "slash_arc",     "impact_ring",  "claw_rend",     "lightning_bolt", "venom_bubble",
    "void_wisp",  "rock_debris",  "water_droplet", "sacred_sigil", "status_spiral", "sound_wave",     "shield_hex",
};

void ParseConfigSection(const core::toml::Table& tbl, WeatherConfig& out) noexcept {
    if (const Opt<StrView> preset_str = tbl.GetString("preset"); preset_str.has_value()) {
        if (const Opt<WeatherPreset> parsed = FindWeatherPreset(*preset_str); parsed.has_value()) {
            out = MakeDefaultWeatherConfig(*parsed, out.intensity > 0.0f ? out.intensity : 1.0f);
        }
    }
    if (const Opt<f64> intensity = tbl.GetF64("intensity"); intensity.has_value()) {
        out.intensity = static_cast<f32>(std::clamp(*intensity, 0.0, static_cast<f64>(kMaxIntensity)));
    }
    if (const Opt<f64> wx = tbl.GetF64("wind_x"); wx.has_value()) {
        out.wind_x = static_cast<f32>(*wx);
    }
    if (const Opt<f64> wy = tbl.GetF64("wind_y"); wy.has_value()) {
        out.wind_y = static_cast<f32>(*wy);
    }
    if (const Opt<core::i64> tint = tbl.GetI64("tint"); tint.has_value()) {
        out.tint_rgb = static_cast<u32>(*tint) & kRgbMask;
    } else if (const Opt<core::i64> tint_rgb = tbl.GetI64("tint_rgb"); tint_rgb.has_value()) {
        out.tint_rgb = static_cast<u32>(*tint_rgb) & kRgbMask;
    }
    if (const Opt<f64> lg = tbl.GetF64("light_gain"); lg.has_value()) {
        out.light_gain = static_cast<f32>(std::clamp(*lg, 0.0, kMaxLightGain));
    }
    const bool default_enabled = out.preset != WeatherPreset::Clear && out.intensity > 0.0f;
    out.enabled = tbl.GetBool("enabled").value_or(default_enabled);
}

[[nodiscard]] bool ParseAreaId(StrView sv, u32& out_id) noexcept {
    if (sv.empty()) return false;
    u32 area_id = 0u;
    for (const core::c8 ch : sv) {
        if (ch < '0' || ch > '9') return false;
        const u32 digit = static_cast<u32>(ch - '0');
        if (area_id > (std::numeric_limits<u32>::max() - digit) / kDecimalBase) return false;
        area_id = (area_id * kDecimalBase) + digit;
    }
    out_id = area_id;
    return true;
}

} // namespace

Vec3 LinearRgbToLms(Vec3 linear_rgb) noexcept {
    return Vec3{
        DotRow(kLinearToLms.row0, linear_rgb),
        DotRow(kLinearToLms.row1, linear_rgb),
        DotRow(kLinearToLms.row2, linear_rgb),
    };
}

Vec3 LmsToLinearRgb(Vec3 lms) noexcept {
    return Vec3{
        DotRow(kLmsToLinear.row0, lms),
        DotRow(kLmsToLinear.row1, lms),
        DotRow(kLmsToLinear.row2, lms),
    };
}

OklabTriplet LinearRgbToOklab(Vec3 linear_rgb) noexcept {
    const Vec3 lms = LinearRgbToLms(linear_rgb);
    // std::cbrt preserves the sign of negative LMS coordinates cleanly without NaN.
    const Vec3 lms_root{std::cbrt(lms.x), std::cbrt(lms.y), std::cbrt(lms.z)};
    return OklabTriplet{
        DotRow(kLmsCbrtToOklab.row0, lms_root),
        DotRow(kLmsCbrtToOklab.row1, lms_root),
        DotRow(kLmsCbrtToOklab.row2, lms_root),
    };
}

Vec3 OklabToLinearRgb(OklabTriplet lab) noexcept {
    const Vec3 lab_vec{lab.l, lab.a, lab.b};
    const f32 l_root = DotRow(kOklabToLmsCbrt.row0, lab_vec);
    const f32 m_root = DotRow(kOklabToLmsCbrt.row1, lab_vec);
    const f32 s_root = DotRow(kOklabToLmsCbrt.row2, lab_vec);
    const Vec3 lms{
        l_root * l_root * l_root,
        m_root * m_root * m_root,
        s_root * s_root * s_root,
    };
    return LmsToLinearRgb(lms);
}

OklabTriplet SrgbToOklab(Vec3 srgb) noexcept {
    return LinearRgbToOklab(Vec3{
        SrgbChannelToLinear(srgb.x),
        SrgbChannelToLinear(srgb.y),
        SrgbChannelToLinear(srgb.z),
    });
}

Vec3 OklabToSrgb(OklabTriplet lab) noexcept {
    const Vec3 linear_rgb = OklabToLinearRgb(lab);
    return Vec3{
        LinearChannelToSrgb(linear_rgb.x),
        LinearChannelToSrgb(linear_rgb.y),
        LinearChannelToSrgb(linear_rgb.z),
    };
}

Vec3 LerpOklabSrgb(Vec3 start_srgb, Vec3 end_srgb, f32 t) noexcept {
    const f32 u = std::clamp(t, 0.0f, 1.0f);
    const OklabTriplet a = SrgbToOklab(start_srgb);
    const OklabTriplet b = SrgbToOklab(end_srgb);
    return OklabToSrgb(OklabTriplet{
        a.l + ((b.l - a.l) * u),
        a.a + ((b.a - a.a) * u),
        a.b + ((b.b - a.b) * u),
    });
}

Vec3 UnpackRgb24(u32 rgb) noexcept {
    return Vec3{
        static_cast<f32>((rgb >> kRedShift) & kChannelMask) * kInv255,
        static_cast<f32>((rgb >> kGreenShift) & kChannelMask) * kInv255,
        static_cast<f32>(rgb & kChannelMask) * kInv255,
    };
}

u32 PackRgb24(Vec3 srgb) noexcept {
    const auto cr = static_cast<u32>(std::lround(std::clamp(srgb.x, 0.0f, 1.0f) * kByteMax));
    const auto cg = static_cast<u32>(std::lround(std::clamp(srgb.y, 0.0f, 1.0f) * kByteMax));
    const auto cb = static_cast<u32>(std::lround(std::clamp(srgb.z, 0.0f, 1.0f) * kByteMax));
    return (cr << kRedShift) | (cg << kGreenShift) | cb;
}

u32 LerpOklabRgb24(u32 start_rgb, u32 end_rgb, f32 t) noexcept {
    return PackRgb24(LerpOklabSrgb(UnpackRgb24(start_rgb), UnpackRgb24(end_rgb), t));
}

Opt<WeatherPreset> FindWeatherPreset(StrView name) noexcept {
    for (const PresetAlias& entry : kPresetAliases) {
        if (EqualsAsciiIgnoreCase(name, entry.name)) {
            return entry.preset;
        }
    }
    return std::nullopt;
}

StrView WeatherPresetName(WeatherPreset preset) noexcept {
    const usize idx = core::ToIndex(preset);
    return idx < kPresetNames.size() ? kPresetNames[idx] : StrView{"clear"};
}

Opt<ParticleKind> FindParticleKind(StrView name) noexcept {
    for (const KindAlias& entry : kKindAliases) {
        if (EqualsAsciiIgnoreCase(name, entry.name)) {
            return entry.kind;
        }
    }
    return std::nullopt;
}

StrView ParticleKindName(ParticleKind kind) noexcept {
    const usize idx = core::ToIndex(kind);
    return idx < kKindNames.size() ? kKindNames[idx] : StrView{"ember"};
}

WeatherConfig MakeDefaultWeatherConfig(WeatherPreset preset, f32 intensity) noexcept {
    WeatherConfig cfg{};
    cfg.preset = preset;
    cfg.intensity = std::clamp(intensity, 0.0f, kMaxIntensity);
    cfg.enabled = preset != WeatherPreset::Clear && cfg.intensity > 0.0f;
    return cfg;
}

bool ParseWeatherPresetsToml(StrView text, WeatherPresetTable& out) {
    const auto parsed = core::toml::ParseText(text);
    if (!parsed.has_value()) {
        return false;
    }
    const core::toml::Table& root = *parsed;
    if (const Opt<core::i64> schema = root.GetI64("schema"); schema.has_value()) {
        if (*schema != 1) {
            return false;
        }
        out.schema = 1u;
    }
    if (const core::toml::Table* weather_tbl = root.GetTable("weather"); weather_tbl != nullptr) {
        ParseConfigSection(*weather_tbl, out.global);
    }
    if (const core::toml::Table* area_tbl = root.GetTable("area"); area_tbl != nullptr) {
        for (const auto& [key, val] : area_tbl->entries) {
            const core::toml::Table* entry_tbl = val.AsTable();
            u32 area_id = 0u;
            if (entry_tbl == nullptr || !ParseAreaId(key, area_id) || area_id >= out.area_overrides.size()) {
                continue;
            }
            WeatherConfig cfg{};
            ParseConfigSection(*entry_tbl, cfg);
            out.area_overrides[area_id] = cfg;
        }
    }
    return true;
}

void WeatherParticlePool::Seed(u32 seed) noexcept {
    m_rng = seed != 0u ? seed : kDefaultWeatherSeed;
}

void WeatherParticlePool::Clear() noexcept {
    m_count = 0u;
    m_spawn_accum = 0.0f;
}

void WeatherParticlePool::SetVanillaDisabled(bool disabled) noexcept {
    m_vanilla_disabled = disabled;
    if (disabled) {
        Clear();
    }
}

void WeatherParticlePool::SetLogicalViewWidth(f32 width) noexcept {
    m_logical_view_w = std::max(kDefaultWeatherViewW, width);
}

bool WeatherParticlePool::HasActiveLights() const noexcept {
    if (m_vanilla_disabled) return false;
    for (usize i = 0u; i < m_count; ++i) {
        if (m_emissive[i] >= kMinEmissiveForLight) {
            return true;
        }
    }
    return false;
}

f32 WeatherParticlePool::NextFloat01() noexcept {
    u32 x = m_rng;
    x ^= x << kRngShiftA;
    x ^= x >> kRngShiftB;
    x ^= x << kRngShiftC;
    m_rng = x != 0u ? x : kDefaultWeatherSeed;
    return static_cast<f32>(m_rng & kRgbMask) * kInv24BitRange;
}

f32 WeatherParticlePool::NextRange(f32 lo, f32 hi) noexcept {
    return lo + ((hi - lo) * NextFloat01());
}

void WeatherParticlePool::PushParticle(const ParticleInit& init) noexcept {
    if (m_count >= kMaxWeatherParticles) return;
    const usize i = m_count++;
    m_pos_x[i] = init.px;
    m_pos_y[i] = init.py;
    m_vel_x[i] = init.vx;
    m_vel_y[i] = init.vy;
    m_size_x[i] = init.sx;
    m_size_y[i] = init.sy;
    m_life[i] = 0.0f;
    m_max_life[i] = std::max(kMinLifeSec, init.life_sec);
    m_phase[i] = NextRange(0.0f, kPi2);

    const bool has_shift = init.end_rgb.x >= 0.0f && init.end_rgb.y >= 0.0f && init.end_rgb.z >= 0.0f;
    if (has_shift) {
        const OklabTriplet start_lab = SrgbToOklab(init.start_rgb);
        const OklabTriplet end_lab = SrgbToOklab(init.end_rgb);
        m_r[i] = start_lab.l;
        m_g[i] = start_lab.a;
        m_b[i] = start_lab.b;
        m_end_r[i] = end_lab.l;
        m_end_g[i] = end_lab.a;
        m_end_b[i] = end_lab.b;
    } else {
        m_r[i] = init.start_rgb.x;
        m_g[i] = init.start_rgb.y;
        m_b[i] = init.start_rgb.z;
        m_end_r[i] = init.start_rgb.x;
        m_end_g[i] = init.start_rgb.y;
        m_end_b[i] = init.start_rgb.z;
    }
    m_a[i] = init.alpha;
    m_emissive[i] = init.emissive;
    m_gravity[i] = init.gravity;
    m_drag[i] = init.drag;
    m_kind[i] = static_cast<u8>(init.kind);
    m_layer[i] = static_cast<u8>(init.layer);
    m_flags[i] = has_shift ? static_cast<u8>(init.flags | kParticleFlagOklabShift) : init.flags;
}

void WeatherParticlePool::RemoveAt(usize idx) noexcept {
    if (idx >= m_count) return;
    const usize last = m_count - 1u;
    if (idx != last) {
        m_pos_x[idx] = m_pos_x[last];
        m_pos_y[idx] = m_pos_y[last];
        m_vel_x[idx] = m_vel_x[last];
        m_vel_y[idx] = m_vel_y[last];
        m_size_x[idx] = m_size_x[last];
        m_size_y[idx] = m_size_y[last];
        m_life[idx] = m_life[last];
        m_max_life[idx] = m_max_life[last];
        m_phase[idx] = m_phase[last];
        m_r[idx] = m_r[last];
        m_g[idx] = m_g[last];
        m_b[idx] = m_b[last];
        m_end_r[idx] = m_end_r[last];
        m_end_g[idx] = m_end_g[last];
        m_end_b[idx] = m_end_b[last];
        m_a[idx] = m_a[last];
        m_emissive[idx] = m_emissive[last];
        m_gravity[idx] = m_gravity[last];
        m_drag[idx] = m_drag[last];
        m_kind[idx] = m_kind[last];
        m_layer[idx] = m_layer[last];
        m_flags[idx] = m_flags[last];
    }
    --m_count;
}

void WeatherParticlePool::SpawnRain(const WeatherConfig& cfg, ParticleLayer layer, Vec3 tint) noexcept {
    const RainSpec& spec = cfg.preset == WeatherPreset::Storm ? kRainStorm : kRainNormal;
    PushParticle(ParticleInit{
        .kind = ParticleKind::Rain,
        .layer = layer,
        .px = NextRange(kRainXRange.lo, kRainXRange.hi),
        .py = kRainStartY,
        .vx = cfg.wind_x + spec.wind_bias,
        .vy = NextRange(spec.vy.lo, spec.vy.hi),
        .sx = spec.sx,
        .sy = spec.sy,
        .life_sec = NextRange(kRainLifeRange.lo, kRainLifeRange.hi),
        .start_rgb = Vec3{kRainBaseR * tint.x, kRainBaseG * tint.y, tint.z},
        .alpha = spec.alpha,
    });
}

void WeatherParticlePool::SpawnSnow(const WeatherConfig& cfg, ParticleLayer layer, Vec3 tint) noexcept {
    const SnowSpec& spec = cfg.preset == WeatherPreset::Blizzard ? kSnowBlizzard : kSnowNormal;
    const f32 sz = NextRange(spec.size.lo, spec.size.hi);
    PushParticle(ParticleInit{
        .kind = ParticleKind::Snow,
        .layer = layer,
        .px = NextRange(kSnowXRange.lo, kSnowXRange.hi),
        .py = kSnowStartY,
        .vx = cfg.wind_x + spec.wind_bias,
        .vy = NextRange(spec.vy.lo, spec.vy.hi),
        .sx = sz,
        .sy = sz,
        .life_sec = NextRange(kSnowLifeRange.lo, kSnowLifeRange.hi),
        .start_rgb = Vec3{kSnowBaseR * tint.x, kSnowBaseG * tint.y, tint.z},
        .alpha = spec.alpha,
    });
}

void WeatherParticlePool::SpawnSand(const WeatherConfig& cfg, ParticleLayer layer, Vec3 tint) noexcept {
    const bool sandstorm = cfg.preset == WeatherPreset::Sandstorm;
    const SandSpec& spec = sandstorm ? kSandstormSpec : kDustSpec;
    const f32 px = sandstorm ? kSandstormStartX : NextFloat01();
    const f32 vx = NextRange(spec.vx.lo, spec.vx.hi) + (sandstorm ? cfg.wind_x : 0.0f);
    PushParticle(ParticleInit{
        .kind = ParticleKind::DesertSand,
        .layer = layer,
        .px = px,
        .py = NextRange(kSandYRange.lo, kSandYRange.hi),
        .vx = vx,
        .vy = NextRange(spec.vy.lo, spec.vy.hi),
        .sx = spec.sx,
        .sy = spec.sy,
        .life_sec = NextRange(spec.life.lo, spec.life.hi),
        .start_rgb = Vec3{spec.r * tint.x, spec.g * tint.y, spec.b * tint.z},
        .alpha = spec.alpha,
    });
}

void WeatherParticlePool::SpawnGlow(const WeatherConfig& cfg, ParticleLayer layer, Vec3 tint) noexcept {
    if (cfg.preset == WeatherPreset::Fireflies) {
        const f32 sz = NextRange(kFireflySize.lo, kFireflySize.hi);
        PushParticle(ParticleInit{
            .kind = ParticleKind::Firefly,
            .layer = layer,
            .px = NextRange(kFireflyX.lo, kFireflyX.hi),
            .py = NextRange(kFireflyY.lo, kFireflyY.hi),
            .vx = NextRange(kFireflyVx.lo, kFireflyVx.hi),
            .vy = NextRange(kFireflyVy.lo, kFireflyVy.hi),
            .sx = sz,
            .sy = sz,
            .life_sec = NextRange(kFireflyLife.lo, kFireflyLife.hi),
            .start_rgb = Vec3{tint.x, kFireflyG * tint.y, kFireflyB * tint.z},
            .alpha = kFireflyAlpha,
            .emissive = kFireflyEmissive * cfg.light_gain,
        });
        return;
    }
    if (cfg.preset == WeatherPreset::Embers) {
        const f32 sz = NextRange(kEmberSize.lo, kEmberSize.hi);
        PushParticle(ParticleInit{
            .kind = ParticleKind::Ember,
            .layer = layer,
            .px = NextRange(kEmberX.lo, kEmberX.hi),
            .py = NextRange(kEmberY.lo, kEmberY.hi),
            .vx = cfg.wind_x + NextRange(kEmberVxBias.lo, kEmberVxBias.hi),
            .vy = NextRange(kEmberVy.lo, kEmberVy.hi),
            .sx = sz,
            .sy = sz,
            .life_sec = NextRange(kEmberLife.lo, kEmberLife.hi),
            .start_rgb = Vec3{tint.x, kEmberG * tint.y, kEmberB * tint.z},
            .alpha = kEmberAlpha,
            .emissive = cfg.light_gain,
        });
        return;
    }
    const f32 sz = NextRange(kCrystalSize.lo, kCrystalSize.hi);
    const bool cyan = NextFloat01() < kCrystalCyanChance;
    PushParticle(ParticleInit{
        .kind = ParticleKind::CrystalSparkle,
        .layer = layer,
        .px = NextRange(kCrystalX.lo, kCrystalX.hi),
        .py = NextRange(kCrystalY.lo, kCrystalY.hi),
        .vx = NextRange(kCrystalVx.lo, kCrystalVx.hi),
        .vy = NextRange(kCrystalVy.lo, kCrystalVy.hi),
        .sx = sz,
        .sy = sz,
        .life_sec = NextRange(kCrystalLife.lo, kCrystalLife.hi),
        .start_rgb = Vec3{(cyan ? kCrystalCyanR : 1.0f) * tint.x, (cyan ? kCrystalCyanG : kCrystalGoldG) * tint.y,
                          (cyan ? 1.0f : kCrystalGoldB) * tint.z},
        .alpha = kCrystalAlpha,
        .emissive = kCrystalEmissive * cfg.light_gain,
    });
}

void WeatherParticlePool::SpawnLeaf(const WeatherConfig& cfg, ParticleLayer layer, Vec3 tint) noexcept {
    const f32 sz = NextRange(kLeafSize.lo, kLeafSize.hi);
    const bool petal = NextFloat01() < kLeafPetalChance;
    PushParticle(ParticleInit{
        .kind = ParticleKind::LeafPetal,
        .layer = layer,
        .px = NextRange(kLeafX.lo, kLeafX.hi),
        .py = kLeafStartY,
        .vx = cfg.wind_x + NextRange(kLeafVxBias.lo, kLeafVxBias.hi),
        .vy = NextRange(kLeafVy.lo, kLeafVy.hi),
        .sx = sz * kLeafAspect,
        .sy = sz,
        .life_sec = NextRange(kLeafLife.lo, kLeafLife.hi),
        .start_rgb = Vec3{(petal ? kPetalR : kLeafR) * tint.x, (petal ? kPetalG : kLeafG) * tint.y,
                          (petal ? kPetalB : kLeafB) * tint.z},
        .alpha = kLeafAlpha,
    });
}

void WeatherParticlePool::SpawnAmbient(const WeatherConfig& cfg) noexcept {
    const Vec3 tint = UnpackRgb24(cfg.tint_rgb);
    const ParticleLayer layer = NextFloat01() < kFrontLayerChance ? ParticleLayer::EffectFront : ParticleLayer::Effect;
    switch (cfg.preset) {
    case WeatherPreset::Rain:
    case WeatherPreset::Storm:
        SpawnRain(cfg, layer, tint);
        break;
    case WeatherPreset::Snow:
    case WeatherPreset::Blizzard:
        SpawnSnow(cfg, layer, tint);
        break;
    case WeatherPreset::Sandstorm:
    case WeatherPreset::Dust:
        SpawnSand(cfg, layer, tint);
        break;
    case WeatherPreset::Fireflies:
    case WeatherPreset::Embers:
    case WeatherPreset::Crystal:
        SpawnGlow(cfg, layer, tint);
        break;
    case WeatherPreset::Leaves:
        SpawnLeaf(cfg, layer, tint);
        break;
    case WeatherPreset::Clear:
        break;
    }
}

void WeatherParticlePool::StepSpawner(const WeatherConfig& cfg, f32 dt) noexcept {
    const f32 rate = SpawnRateFor(cfg);
    if (rate <= 0.0f) return;
    m_spawn_accum += rate * dt;
    while (m_spawn_accum >= 1.0f && m_count < kMaxWeatherParticles) {
        m_spawn_accum -= 1.0f;
        SpawnAmbient(cfg);
    }
    if (m_count >= kMaxWeatherParticles) {
        m_spawn_accum = 0.0f;
    }
}

bool WeatherParticlePool::StepOne(usize idx, f32 dt, f32 cam_dx_norm, f32 cam_dy_norm) noexcept {
    m_life[idx] += dt;
    if (m_life[idx] >= m_max_life[idx]) return false;

    const auto kind = static_cast<ParticleKind>(m_kind[idx]);
    if ((m_flags[idx] & kParticleFlagWorldAnchored) != 0u) {
        m_pos_x[idx] -= cam_dx_norm;
        m_pos_y[idx] -= cam_dy_norm;
    }
    f32 vx = m_vel_x[idx];
    f32 vy = m_vel_y[idx] + (m_gravity[idx] * dt);
    if (m_drag[idx] > 0.0f) {
        const f32 damp = std::exp(-m_drag[idx] * dt);
        vx *= damp;
        vy *= damp;
    }
    if (kind == ParticleKind::Snow || kind == ParticleKind::LeafPetal) {
        vx += std::sin((m_life[idx] * kSnowSwayFreq) + m_phase[idx]) * kSnowSwayAmp * dt;
    } else if (kind == ParticleKind::Firefly) {
        vx += std::cos((m_life[idx] * kFireflySwayFreqX) + m_phase[idx]) * kFireflySwayAmp * dt;
        vy += std::sin((m_life[idx] * kFireflySwayFreqY) + m_phase[idx]) * kFireflySwayAmp * dt;
    }
    m_pos_x[idx] += vx * dt;
    m_pos_y[idx] += vy * dt;
    m_vel_x[idx] = vx;
    m_vel_y[idx] = vy;

    if (kind == ParticleKind::Rain && m_pos_y[idx] >= kSplashGroundMinY && m_pos_y[idx] <= kSplashGroundMaxY &&
        NextFloat01() < (dt * kRainSplashChanceRate)) {
        PushParticle(ParticleInit{
            .kind = ParticleKind::RainSplash,
            .layer = ParticleLayer::Effect,
            .px = m_pos_x[idx],
            .py = m_pos_y[idx],
            .sx = kRainSplashInitW,
            .sy = kRainSplashInitH,
            .life_sec = kRainSplashLife,
            .start_rgb = Vec3{kRainSplashR, kRainSplashG, kRainSplashB},
            .alpha = kRainSplashA,
        });
    }
    if (kind == ParticleKind::RainSplash) {
        m_size_x[idx] += kRainSplashGrowX * dt;
        m_size_y[idx] += kRainSplashGrowY * dt;
    }
    return m_pos_y[idx] <= kBoundsMaxY && m_pos_y[idx] >= kBoundsMin && m_pos_x[idx] <= kBoundsMaxX &&
           m_pos_x[idx] >= kBoundsMin;
}

usize WeatherParticlePool::Emit(const ParticleEmitParams& params) noexcept {
    if (m_vanilla_disabled || params.count == 0u || m_count >= kMaxWeatherParticles) {
        return 0u;
    }
    const Vec3 color = UnpackRgb24(params.color_rgb);
    const bool has_end_rgb = (params.end_color_rgb & kRgbMask) != 0u;
    const Vec3 end_color = has_end_rgb ? UnpackRgb24(params.end_color_rgb) : color;
    const bool shift_color = HasColorShift(color, end_color, has_end_rgb);
    const Vec3 shift_end = shift_color ? end_color : Vec3{-1.0f, -1.0f, -1.0f};
    const f32 alpha_val = kEmitDefaultAlpha * std::clamp(params.alpha_scale, kMinAlphaScale, kMaxAlphaScale);
    const usize to_emit = std::min(params.count, kMaxWeatherParticles - m_count);
    const f32 size_scale = std::max(kEmitMinSizeScale, params.size);
    const bool use_cone = params.cone_half_angle_rad < kFullConeThreshold;
    const u8 flags = ResolveEmitFlags(params);
    const f32 damping = std::max(0.0f, params.drag);

    for (usize n = 0u; n < to_emit; ++n) {
        const f32 px = params.origin_x + NextRange(-params.spread_x, params.spread_x);
        const f32 py = params.origin_y + NextRange(-params.spread_y, params.spread_y);
        const f32 ang =
            use_cone ? (params.dir_angle_rad + NextRange(-params.cone_half_angle_rad, params.cone_half_angle_rad))
                     : NextRange(0.0f, kPi2);
        const f32 spd = params.speed * NextRange(kEmitSpeedMinMul, kEmitSpeedMaxMul);
        const f32 sand_vy = params.kind == ParticleKind::DesertSand ? NextRange(kEmitSandVyMin, kEmitSandVyMax) : 0.0f;
        const EmitMotion motion = ResolveEmitMotion(params, ang, spd, size_scale, sand_vy);
        PushParticle(ParticleInit{
            .kind = params.kind,
            .layer = params.layer,
            .px = px,
            .py = py,
            .vx = motion.vx,
            .vy = motion.vy,
            .sx = motion.sx,
            .sy = motion.sy,
            .life_sec = params.life_sec,
            .start_rgb = color,
            .end_rgb = shift_end,
            .alpha = alpha_val,
            .emissive = params.emissive,
            .gravity = params.gravity,
            .drag = damping,
            .flags = flags,
        });
    }
    return to_emit;
}

void WeatherParticlePool::Step(f32 dt_sec, WeatherPreset preset, f32 intensity, f32 cam_dx_norm,
                               f32 cam_dy_norm) noexcept {
    Step(dt_sec, MakeDefaultWeatherConfig(preset, intensity), cam_dx_norm, cam_dy_norm);
}

void WeatherParticlePool::Step(f32 dt_sec, const WeatherConfig& config, f32 cam_dx_norm, f32 cam_dy_norm) noexcept {
    if (m_vanilla_disabled || dt_sec <= 0.0f) return;
    const f32 dt = std::min(dt_sec, kMaxDtSec);
    StepSpawner(config, dt);
    usize i = 0u;
    while (i < m_count) {
        if (!StepOne(i, dt, cam_dx_norm, cam_dy_norm)) {
            RemoveAt(i);
            continue;
        }
        ++i;
    }
}

f32 WeatherParticlePool::EffectiveAlpha(usize idx) const noexcept {
    const f32 t = std::clamp(m_life[idx] / m_max_life[idx], 0.0f, 1.0f);
    const auto kind = static_cast<ParticleKind>(m_kind[idx]);
    if (IsTwinklingKind(kind)) {
        const f32 env = std::sin(t * kPi);
        const f32 twinkle = kTwinkleBase + (kTwinkleAmp * std::sin((m_life[idx] * kTwinkleFreq) + m_phase[idx]));
        return m_a[idx] * env * twinkle;
    }
    if (kind == ParticleKind::LightBeam) {
        return m_a[idx] * std::sin(t * kPi);
    }
    if (kind == ParticleKind::RainSplash) {
        return m_a[idx] * (1.0f - t);
    }
    const f32 raw_in = std::clamp(t / kFadeInEnd, 0.0f, 1.0f);
    const f32 ease_in = raw_in * raw_in * (kSmoothstepThree - (2.0f * raw_in));
    const f32 rem = 1.0f - t;
    const f32 ease_out = rem * rem * rem;
    const f32 fade_out = t > kFadeInEnd ? std::min(1.0f, ease_out / kFadeOutDenom) : 1.0f;
    return m_a[idx] * std::min(ease_in, 1.0f) * fade_out;
}

Vec3 WeatherParticlePool::SampleColor(usize idx) const noexcept {
    const Vec3 start{m_r[idx], m_g[idx], m_b[idx]};
    if ((m_flags[idx] & kParticleFlagOklabShift) == 0u) {
        return start;
    }
    const f32 t = std::clamp(m_life[idx] / std::max(kMinLifeSec, m_max_life[idx]), 0.0f, 1.0f);
    return OklabToSrgb(OklabTriplet{
        start.x + ((m_end_r[idx] - start.x) * t),
        start.y + ((m_end_g[idx] - start.y) * t),
        start.z + ((m_end_b[idx] - start.z) * t),
    });
}

void WeatherParticlePool::EmitLayer(u8 layer, MutSpan<WeatherParticleVertex> out, usize& written, f32 view_w,
                                    f32 view_h) const noexcept {
    for (usize i = 0u; i < m_count; ++i) {
        if (m_layer[i] != layer) continue;
        if (written + kVerticesPerWeatherParticle > out.size()) return;
        const f32 alpha = EffectiveAlpha(i);
        if (alpha <= kMinVisibleAlpha) continue;

        const Vec2 center{m_pos_x[i] * view_w, m_pos_y[i] * view_h};
        const bool animated = (m_flags[i] & kParticleFlagAnimatedLifetime) != 0u;
        const f32 size_scale = animated ? std::max(1.0f, view_h / kDefaultWeatherViewH) : 1.0f;
        const Vec2 half_size{m_size_x[i] * 0.5f * size_scale, m_size_y[i] * 0.5f * size_scale};
        const Vec3 rgb = SampleColor(i);

        f32 encoded_kind = static_cast<f32>(m_kind[i]);
        if (animated) {
            const f32 age = m_max_life[i] > 0.0f ? std::clamp(m_life[i] / m_max_life[i], 0.0f, 1.0f) : 0.0f;
            encoded_kind += kAnimatedKindFracBase + (kAnimatedKindFracSpan * age);
        }
        QuadEmitSpec quad_spec{
            .center = center,
            .half_size = half_size,
            .rgb = rgb,
            .alpha = alpha,
            .kind = encoded_kind,
            .emissive = m_emissive[i],
        };
        if ((m_flags[i] & kParticleFlagVelocityAligned) != 0u) {
            const f32 svx = m_vel_x[i] * view_w;
            const f32 svy = m_vel_y[i] * view_h;
            const f32 len_sq = (svx * svx) + (svy * svy);
            if (len_sq > kMinVelAlignLenSq) {
                const f32 inv_len = 1.0f / std::sqrt(len_sq);
                quad_spec.dir = Vec2{svx * inv_len, svy * inv_len};
                EmitRotatedQuad(out, written, quad_spec);
                continue;
            }
        }
        EmitQuad(out, written, quad_spec);
    }
}

usize WeatherParticlePool::FillParticleVertices(MutSpan<WeatherParticleVertex> out, f32 view_w,
                                                f32 view_h) const noexcept {
    if (m_vanilla_disabled || m_count == 0u || out.size() < kVerticesPerWeatherParticle || view_w <= 0.0f ||
        view_h <= 0.0f) {
        return 0u;
    }
    usize written = 0u;
    // Depth-ordered two-pass emission: Effect first, then EffectFront.
    EmitLayer(static_cast<u8>(ParticleLayer::Effect), out, written, view_w, view_h);
    EmitLayer(static_cast<u8>(ParticleLayer::EffectFront), out, written, view_w, view_h);
    return written;
}

usize WeatherParticlePool::CollectLightCandidates() noexcept {
    usize cand_count = 0u;
    for (usize i = 0u; i < m_count; ++i) {
        if (m_emissive[i] < kMinEmissiveForLight) continue;
        const f32 alpha = EffectiveAlpha(i);
        const f32 intensity = std::clamp(alpha * m_emissive[i] * kLightIntensityScale, 0.0f, kLightIntensityMax);
        if (intensity <= kLightIntensityMin) continue;
        m_light_candidates[cand_count++] = i;
        m_light_intensities[i] = intensity;
    }
    return cand_count;
}

usize WeatherParticlePool::FillParticleLights(MutSpan<ParticleLight> out, f32 logical_view_w) noexcept {
    if (m_vanilla_disabled || m_count == 0u || out.empty()) {
        return 0u;
    }
    const usize cand_count = CollectLightCandidates();
    if (cand_count == 0u) return 0u;

    const usize limit = std::min({cand_count, out.size(), kMaxWeatherParticleLights});
    if (cand_count > limit) {
        std::partial_sort(m_light_candidates.begin(), m_light_candidates.begin() + static_cast<isize>(limit),
                          m_light_candidates.begin() + static_cast<isize>(cand_count),
                          [this](usize a, usize b) { return m_light_intensities[a] > m_light_intensities[b]; });
    }
    const f32 logical_w = logical_view_w >= kDefaultWeatherViewW ? logical_view_w : m_logical_view_w;
    const f32 margin = 0.5f * (logical_w - kDefaultWeatherViewW);
    for (usize c = 0u; c < limit; ++c) {
        const usize idx = m_light_candidates[c];
        const Vec3 rgb = SampleColor(idx);
        out[c] = ParticleLight{
            .id = m_next_light_id + static_cast<u32>(c + 1u),
            .space = LightSpace::Screen,
            .x = (m_pos_x[idx] * logical_w) - margin,
            .y = m_pos_y[idx] * kDefaultWeatherViewH,
            .radius = kLightRadiusBase + (m_size_x[idx] * kLightRadiusSizeScale),
            .intensity = m_light_intensities[idx],
            .color_rgb = PackRgb24(rgb),
            .flicker_amp = 0.0f,
            .flicker_hz = 0.0f,
            .enabled = true,
        };
    }
    return limit;
}

WeatherConfig WeatherParticlePool::ResolveAreaConfig(const WeatherPresetTable& table, u16 area_id) const noexcept {
    if (m_vanilla_disabled) return {};
    if (area_id < table.area_overrides.size() && table.area_overrides[area_id].has_value()) {
        return *table.area_overrides[area_id];
    }
    return table.global;
}

} // namespace client
