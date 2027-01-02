#include "renderer_types.hpp"
#include "weather_internal.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace client {

namespace {

constexpr f32 kSplashGroundMinY = 0.62f;
constexpr f32 kSplashGroundMaxY = 0.96f;
constexpr f32 kMinEmissiveForLight = 0.35f;

constexpr u32 kRngShiftA = 13u;
constexpr u32 kRngShiftB = 17u;
constexpr u32 kRngShiftC = 5u;
constexpr f32 kInv24BitRange = 1.0f / 16777216.0f;

constexpr f32 kAnimatedKindFracBase = 0.125f;
constexpr f32 kAnimatedKindFracSpan = 0.25f;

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
constexpr f32 kEmitBeamWidth = 4.2f;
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
constexpr f32 kFullConeThreshold = weather::kPi - 1.0e-4f;
constexpr f32 kMinVelAlignLenSq = 1.0e-4f;
constexpr f32 kMinAlphaScale = 0.1f;
constexpr f32 kMaxAlphaScale = 1.5f;
constexpr f32 kColorEps = 1.0e-4f;

constexpr f32 kSnowSwayFreq = 2.4f;
constexpr f32 kSnowSwayAmp = 0.08f;
constexpr f32 kRainSplashChanceRate = 4.5f;
constexpr f32 kRainSplashInitW = 10.0f;
constexpr f32 kRainSplashInitH = 5.0f;
constexpr f32 kRainSplashLife = 0.24f;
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

constexpr f32 kLightIntensityScale = 0.20f;
constexpr f32 kLightIntensityMax = 0.42f;
constexpr f32 kLightIntensityMin = 0.02f;
constexpr f32 kLightRadiusBase = 28.0f;
constexpr f32 kLightRadiusSizeScale = 2.5f;
constexpr f32 kBeamLightIntensityScale = 0.82f;
constexpr f32 kBeamLightRadiusScale = 0.74f;
constexpr f32 kParallaxFrontLayerScale = 1.15f;
constexpr f32 kParallaxMidLayerScale = 0.72f;
constexpr f32 kParallaxMaxStepNorm = 0.25f;
constexpr f32 kParallaxWrapMinX = -0.12f;
constexpr f32 kParallaxWrapMaxX = 1.12f;
constexpr f32 kParallaxWrapSpanX = kParallaxWrapMaxX - kParallaxWrapMinX;
constexpr f32 kParallaxWrapMinY = -0.08f;
constexpr f32 kParallaxWrapMaxY = 1.08f;
constexpr f32 kParallaxWrapSpanY = kParallaxWrapMaxY - kParallaxWrapMinY;

[[nodiscard]] bool IsFocusedBeamKind(ParticleKind kind) noexcept {
    return kind == ParticleKind::LightBeam || kind == ParticleKind::LightningBolt;
}

[[nodiscard]] bool IsAmbientParallaxKind(ParticleKind kind) noexcept {
    switch (kind) {
    case ParticleKind::Rain:
    case ParticleKind::RainSplash:
    case ParticleKind::Snow:
    case ParticleKind::Firefly:
    case ParticleKind::Ember:
    case ParticleKind::DesertSand:
    case ParticleKind::CrystalSparkle:
    case ParticleKind::LeafPetal:
    case ParticleKind::HolyMote:
    case ParticleKind::AuraMote:
    case ParticleKind::WaterDroplet:
    case ParticleKind::WindWisp:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] bool ShouldWrapParallaxKind(ParticleKind kind) noexcept {
    switch (kind) {
    case ParticleKind::Rain:
    case ParticleKind::Snow:
    case ParticleKind::Firefly:
    case ParticleKind::Ember:
    case ParticleKind::DesertSand:
    case ParticleKind::CrystalSparkle:
    case ParticleKind::LeafPetal:
    case ParticleKind::WindWisp:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] f32 WrapRange(f32 value, f32 lo, f32 hi, f32 span) noexcept {
    if (value < lo) value += span;
    if (value > hi) value -= span;
    return value;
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
        if (!params.velocity_aligned) motion.sx = motion.sy = base_size * kEmitStarScale;
        return motion;
    case ParticleKind::ImpactRing:
    case ParticleKind::SacredSigil:
    case ParticleKind::SoundWave:
    case ParticleKind::ShieldHex:
        motion.sx = motion.sy = base_size * kEmitRingScale;
        return motion;
    case ParticleKind::SlashArc:
    case ParticleKind::ClawRend:
    case ParticleKind::LightningBolt:
        motion.sx = params.velocity_aligned ? std::max(base_size * kVelocityStretchX, kEmitSlashMinW)
                                            : (base_size * kEmitSlashStretchX);
        motion.sy =
            std::max(base_size * (params.velocity_aligned ? kEmitSlashAlignedY : kEmitSlashHeightY), kEmitSlashMinH);
        return motion;
    case ParticleKind::WindWisp: {
        constexpr f32 kEmitWindWispWidth = 24.0f;
        constexpr f32 kEmitWindWispHeight = 2.0f;
        motion.sx = kEmitWindWispWidth * size_scale;
        motion.sy = kEmitWindWispHeight * size_scale;
        return motion;
    }
    default:
        return motion;
    }
}

[[nodiscard]] u8 ResolveEmitFlags(const ParticleEmitParams& params) noexcept {
    u8 flags = 0u;
    if (params.velocity_aligned) flags |= weather::kParticleFlagVelocityAligned;
    if (params.world_anchored) flags |= weather::kParticleFlagWorldAnchored;
    if (params.animated_lifetime) flags |= weather::kParticleFlagAnimatedLifetime;
    if (params.sampled_cue) flags |= weather::kParticleFlagSampledCue;
    return flags;
}

[[nodiscard]] bool HasColorShift(Vec3 a, Vec3 b, bool has_end_rgb) noexcept {
    return has_end_rgb &&
           (std::abs(b.x - a.x) > kColorEps || std::abs(b.y - a.y) > kColorEps || std::abs(b.z - a.z) > kColorEps);
}

[[nodiscard]] bool IsTwinklingKind(ParticleKind kind) noexcept {
    return kind == ParticleKind::Firefly || kind == ParticleKind::CrystalSparkle || kind == ParticleKind::ArcaneSpark ||
           kind == ParticleKind::HolyMote || kind == ParticleKind::AuraMote || kind == ParticleKind::ShimmerGlint ||
           kind == ParticleKind::StarGlimmer;
}

void EmitParticleQuad(MutSpan<WeatherParticleVertex> out, usize& written, const QuadEmitSpec& spec) noexcept {
    const f32 ax = spec.dir.x * spec.half_size.x;
    const f32 ay = spec.dir.y * spec.half_size.x;
    const f32 bx = -spec.dir.y * spec.half_size.y;
    const f32 by = spec.dir.x * spec.half_size.y;
    const auto v = [&](f32 sx, f32 sy, f32 u, f32 vv) noexcept {
        return WeatherParticleVertex{spec.center.x + sx * ax + sy * bx,
                                     spec.center.y + sx * ay + sy * by,
                                     u,
                                     vv,
                                     spec.rgb.x,
                                     spec.rgb.y,
                                     spec.rgb.z,
                                     spec.alpha,
                                     spec.kind,
                                     spec.emissive};
    };
    out[written++] = v(-1.0f, -1.0f, 0.0f, 0.0f);
    out[written++] = v(1.0f, -1.0f, 1.0f, 0.0f);
    out[written++] = v(1.0f, 1.0f, 1.0f, 1.0f);
    out[written++] = v(-1.0f, 1.0f, 0.0f, 1.0f);
}

template <typename Fn, typename... Arrays> void ForEachParticleField(Fn&& fn, Arrays&... arrays) noexcept {
    (fn(arrays), ...);
}

} // namespace

void WeatherParticlePool::Seed(u32 seed) noexcept {
    m_rng = seed != 0u ? seed : kDefaultWeatherSeed;
}

void WeatherParticlePool::Clear() noexcept {
    m_count = 0u;
    m_spawn_accum = 0.0f;
    m_wind_spawn_accum = 0.0f;
    m_gust_clock = 0.0f;
}

bool WeatherParticlePool::EnsureCapacity(usize needed) noexcept {
    if (needed <= m_pos_x.size()) return true;
    try {
        usize next_cap = m_pos_x.empty() ? kInitialWeatherParticleCapacity : m_pos_x.size();
        while (next_cap < needed) next_cap *= 2u;
        ForEachParticleField([next_cap](auto& vec) { vec.resize(next_cap); }, m_projection, m_pos_x, m_pos_y, m_vel_x,
                             m_vel_y, m_size_x, m_size_y, m_life, m_max_life, m_phase, m_r, m_g, m_b, m_end_r, m_end_g,
                             m_end_b, m_a, m_emissive, m_gravity, m_drag, m_kind, m_layer, m_flags, m_light_candidates,
                             m_light_intensities);
        return true;
    } catch (...) {
        return false;
    }
}

void WeatherParticlePool::SetVanillaDisabled(bool disabled) noexcept {
    m_vanilla_disabled = disabled;
    if (disabled) Clear();
}

bool WeatherParticlePool::HasActiveLights() const noexcept {
    if (m_vanilla_disabled) return false;
    for (usize i = 0u; i < m_count; ++i) {
        if (m_emissive[i] >= kMinEmissiveForLight) return true;
    }
    return false;
}

f32 WeatherParticlePool::NextFloat01() noexcept {
    u32 x = m_rng;
    x ^= x << kRngShiftA;
    x ^= x >> kRngShiftB;
    x ^= x << kRngShiftC;
    m_rng = x != 0u ? x : kDefaultWeatherSeed;
    return static_cast<f32>(m_rng & weather::kRgbMask) * kInv24BitRange;
}

f32 WeatherParticlePool::NextRange(f32 lo, f32 hi) noexcept {
    return lo + ((hi - lo) * NextFloat01());
}

void WeatherParticlePool::PushParticle(const ParticleInit& init) noexcept {
    if (!EnsureCapacity(m_count + 1u)) return;
    const usize i = m_count++;
    m_pos_x[i] = init.px;
    m_pos_y[i] = init.py;
    m_vel_x[i] = init.vx;
    m_vel_y[i] = init.vy;
    m_size_x[i] = init.sx;
    m_size_y[i] = init.sy;
    m_life[i] = 0.0f;
    m_max_life[i] = std::max(weather::kMinLifeSec, init.life_sec);
    m_phase[i] = NextRange(0.0f, weather::kPi2);

    const bool has_shift = init.HasColorShift();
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
        m_r[i] = m_end_r[i] = init.start_rgb.x;
        m_g[i] = m_end_g[i] = init.start_rgb.y;
        m_b[i] = m_end_b[i] = init.start_rgb.z;
    }
    m_a[i] = init.alpha;
    m_emissive[i] = init.emissive;
    m_gravity[i] = init.gravity;
    m_drag[i] = init.drag;
    m_kind[i] = static_cast<u8>(init.kind);
    m_layer[i] = static_cast<u8>(init.layer);
    m_flags[i] = has_shift ? static_cast<u8>(init.flags | weather::kParticleFlagOklabShift) : init.flags;
    ResetProjection(i, init.view_z);
}

void WeatherParticlePool::RemoveAt(usize idx) noexcept {
    if (idx >= m_count) return;
    const usize last = m_count - 1u;
    if (idx != last) {
        ForEachParticleField([idx, last](auto& arr) noexcept { arr[idx] = arr[last]; }, m_projection, m_pos_x, m_pos_y,
                             m_vel_x, m_vel_y, m_size_x, m_size_y, m_life, m_max_life, m_phase, m_r, m_g, m_b, m_end_r,
                             m_end_g, m_end_b, m_a, m_emissive, m_gravity, m_drag, m_kind, m_layer, m_flags);
    }
    --m_count;
}

void WeatherParticlePool::AdvanceMotion(usize idx, ParticleKind kind, f32 dt) noexcept {
    f32 vx = m_vel_x[idx];
    f32 vy = m_vel_y[idx] + (m_gravity[idx] * dt);
    if (m_drag[idx] > 0.0f) {
        const f32 damp = std::exp(-m_drag[idx] * dt);
        vx *= damp;
        vy *= damp;
    }
    if (kind == ParticleKind::Snow || kind == ParticleKind::LeafPetal) {
        vx += std::sin((m_life[idx] * kSnowSwayFreq) + m_phase[idx]) * kSnowSwayAmp * dt;
    } else if (kind == ParticleKind::WindWisp) {
        // Divergence-free 2D curl-flow advection for whisper-thin air wisps (stilled in Reduced Motion).
        constexpr f32 kMinWispSpeed = 1e-4f;
        constexpr f32 kHorizontalCurlScale = 0.45f;
        if (std::abs(vx) > kMinWispSpeed || std::abs(vy) > kMinWispSpeed) {
            constexpr f32 kWispCurlFreqX = 4.2f;
            constexpr f32 kWispCurlFreqY = 3.8f;
            constexpr f32 kWispCurlTimeFreq = 1.85f;
            constexpr f32 kWispCurlStrength = 0.048f;
            const f32 px = m_pos_x[idx] * kWispCurlFreqX + m_phase[idx];
            const f32 py = m_pos_y[idx] * kWispCurlFreqY + m_life[idx] * kWispCurlTimeFreq;
            const f32 curl_x = std::cos(py) * std::sin(px);
            const f32 curl_y = -std::sin(py) * std::cos(px);
            vx += curl_x * (kWispCurlStrength * kHorizontalCurlScale) * dt;
            vy += curl_y * kWispCurlStrength * dt;
        }
    } else if (kind == ParticleKind::Firefly || kind == ParticleKind::Ember || kind == ParticleKind::DesertSand ||
               kind == ParticleKind::FlameCinder || kind == ParticleKind::HolyMote || kind == ParticleKind::AuraMote ||
               kind == ParticleKind::CrystalSparkle) {
        // Divergence-free 2D curl turbulence for organic drifting currents.
        constexpr f32 kCurlFreqX = 5.4f;
        constexpr f32 kCurlFreqY = 4.7f;
        constexpr f32 kCurlTimeFreq = 1.6f;
        constexpr f32 kCurlStrength = 0.065f;
        const f32 px = m_pos_x[idx] * kCurlFreqX + m_phase[idx];
        const f32 py = m_pos_y[idx] * kCurlFreqY + m_life[idx] * kCurlTimeFreq;
        const f32 curl_x = std::cos(py) * std::sin(px);
        const f32 curl_y = -std::sin(py) * std::cos(px);
        vx += curl_x * kCurlStrength * dt;
        vy += curl_y * kCurlStrength * dt;
    }
    if (Vec2{vx, vy} != Vec2{0.0f}) m_projection[idx].valid = false;
    m_pos_x[idx] += vx * dt;
    m_pos_y[idx] += vy * dt;
    m_vel_x[idx] = vx;
    m_vel_y[idx] = vy;
}

bool WeatherParticlePool::StepOne(usize idx, f32 dt) noexcept {
    m_life[idx] += dt;
    if (m_life[idx] >= m_max_life[idx]) return false;

    if (m_projection[idx].clipped) return true;
    const auto kind = static_cast<ParticleKind>(m_kind[idx]);
    AdvanceMotion(idx, kind, dt);
    if (kind == ParticleKind::Rain && m_pos_y[idx] >= kSplashGroundMinY && m_pos_y[idx] <= kSplashGroundMaxY &&
        NextFloat01() < (dt * kRainSplashChanceRate)) {
        constexpr Vec3 kRainSplashRgb{0.82f, 0.91f, 1.0f};
        constexpr f32 kRainSplashAlpha = 0.55f;
        PushParticle(ParticleInit{
            .kind = ParticleKind::RainSplash,
            .layer = ParticleLayer::Effect,
            .px = m_pos_x[idx],
            .py = m_pos_y[idx],
            .sx = kRainSplashInitW,
            .sy = kRainSplashInitH,
            .life_sec = kRainSplashLife,
            .start_rgb = kRainSplashRgb,
            .alpha = kRainSplashAlpha,
        });
    }
    if (kind == ParticleKind::RainSplash) {
        m_size_x[idx] += kRainSplashGrowX * dt;
        m_size_y[idx] += kRainSplashGrowY * dt;
    }
    if ((m_flags[idx] & weather::kParticleFlagWorldAnchored) != 0u) return true;
    return m_pos_y[idx] <= kBoundsMaxY && m_pos_y[idx] >= kBoundsMin && m_pos_x[idx] <= kBoundsMaxX &&
           m_pos_x[idx] >= kBoundsMin;
}

usize WeatherParticlePool::Emit(const ParticleEmitParams& params) noexcept {
    return EmitParticles(params, ResolveEmitFlags(params), 0.0f);
}

usize WeatherParticlePool::EmitCue(const ParticleEmitParams& params, f32 view_z) noexcept {
    u8 flags = ResolveEmitFlags(params);
    if (!params.world_anchored) flags |= weather::kParticleFlagScreenCue;
    return EmitParticles(params, flags, view_z);
}

usize WeatherParticlePool::EmitParticles(const ParticleEmitParams& params, u8 flags, f32 view_z) noexcept {
    if (m_vanilla_disabled || params.count == 0u) return 0u;
    if (!EnsureCapacity(m_count + params.count)) return 0u;
    const Vec3 color = UnpackRgb24(params.color_rgb);
    const bool has_end_rgb = (params.end_color_rgb & weather::kRgbMask) != 0u;
    const Vec3 end_color = has_end_rgb ? UnpackRgb24(params.end_color_rgb) : color;
    const Vec3 shift_end = HasColorShift(color, end_color, has_end_rgb) ? end_color : Vec3{-1.0f, -1.0f, -1.0f};
    const f32 alpha_val = kEmitDefaultAlpha * std::clamp(params.alpha_scale, kMinAlphaScale, kMaxAlphaScale);
    const usize to_emit = params.count;
    const f32 size_scale = std::max(kEmitMinSizeScale, params.size);
    const bool use_cone = params.cone_half_angle_rad < kFullConeThreshold;
    const f32 damping = std::max(0.0f, params.drag);

    for (usize n = 0u; n < to_emit; ++n) {
        const f32 px = params.origin_x + NextRange(-params.spread_x, params.spread_x);
        const f32 py = params.origin_y + NextRange(-params.spread_y, params.spread_y);
        const f32 ang =
            use_cone ? (params.dir_angle_rad + NextRange(-params.cone_half_angle_rad, params.cone_half_angle_rad))
                     : NextRange(0.0f, weather::kPi2);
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
            .view_z = view_z,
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
    ApplyCameraParallax(cam_dx_norm, cam_dy_norm);
    f32 remaining = dt_sec;
    for (u32 step = 0u; step < kMaxFxCatchUpSteps && remaining > 0.0f; ++step) {
        const f32 dt = std::min(remaining, weather::kMaxDtSec);
        remaining -= dt;
        StepSpawner(config, dt);
        usize i = 0u;
        while (i < m_count) {
            if (!StepOne(i, dt)) {
                RemoveAt(i);
                continue;
            }
            ++i;
        }
    }
}

void WeatherParticlePool::ApplyCameraDelta(f32 dx_logical_px, f32 dy_logical_px, f32 view_w, f32 view_h) noexcept {
    if (m_vanilla_disabled || m_count == 0u || view_w <= 0.0f || view_h <= 0.0f) return;
    if (std::abs(dx_logical_px) >= kMaxCameraScrollStepLogicalPx ||
        std::abs(dy_logical_px) >= kMaxCameraScrollStepLogicalPx) {
        return;
    }
    const f32 dx_norm = dx_logical_px / view_w;
    const f32 dy_norm = dy_logical_px / view_h;
    for (usize i = 0u; i < m_count; ++i) {
        if ((m_flags[i] & weather::kParticleFlagWorldAnchored) != 0u) {
            m_projection[i].valid = false;
            m_pos_x[i] -= dx_norm;
            m_pos_y[i] -= dy_norm;
        }
    }
}

void WeatherParticlePool::ApplyCameraParallax(f32 cam_dx_norm, f32 cam_dy_norm) noexcept {
    if (m_vanilla_disabled || m_count == 0u) return;
    if (!std::isfinite(cam_dx_norm) || !std::isfinite(cam_dy_norm)) return;
    if (std::abs(cam_dx_norm) >= kParallaxMaxStepNorm || std::abs(cam_dy_norm) >= kParallaxMaxStepNorm) return;
    if (cam_dx_norm == 0.0f && cam_dy_norm == 0.0f) return;

    for (usize i = 0u; i < m_count; ++i) {
        const f32 scale = ParallaxScale(i);
        if (scale <= 0.0f || m_projection[i].clipped) continue;
        m_projection[i].valid = false;
        m_pos_x[i] -= cam_dx_norm * scale;
        m_pos_y[i] -= cam_dy_norm * scale;
        WrapAmbient(i);
    }
}

f32 WeatherParticlePool::ParallaxScale(usize i) const noexcept {
    if ((m_flags[i] & weather::kParticleFlagWorldAnchored) != 0u) return 1.0f;
    if ((m_flags[i] & weather::kParticleFlagScreenCue) != 0u ||
        !IsAmbientParallaxKind(static_cast<ParticleKind>(m_kind[i])))
        return 0.0f;
    return m_layer[i] == static_cast<u8>(ParticleLayer::EffectFront) ? kParallaxFrontLayerScale
                                                                     : kParallaxMidLayerScale;
}

void WeatherParticlePool::WrapAmbient(usize i) noexcept {
    if ((m_flags[i] & weather::kParticleFlagWorldAnchored) != 0u ||
        !ShouldWrapParallaxKind(static_cast<ParticleKind>(m_kind[i])))
        return;
    const f32 x = WrapRange(m_pos_x[i], kParallaxWrapMinX, kParallaxWrapMaxX, kParallaxWrapSpanX);
    const f32 y = WrapRange(m_pos_y[i], kParallaxWrapMinY, kParallaxWrapMaxY, kParallaxWrapSpanY);
    if (x != m_pos_x[i] || y != m_pos_y[i]) m_projection[i].valid = false;
    m_pos_x[i] = x;
    m_pos_y[i] = y;
}

void WeatherParticlePool::ResetProjection(usize i, f32 view_z) noexcept {
    // Layer parallax is inversely proportional to depth. Explicit cue depths are linear camera distances.
    const f32 scale = ParallaxScale(i);
    const f32 depth = scale > 0.0f ? m_camera_distance / scale : 0.0f;
    m_projection[i] = {.view_z = view_z > 0.0f && std::isfinite(view_z) ? view_z : depth};
}

void WeatherParticlePool::Projection::Anchor(const internal::WorldCameraBasis& camera, Vec2 position) noexcept {
    if (initial_span == 0.0f) initial_span = view_z / camera.half_focal_y;
    if (valid) return;
    const f32 x = (position.x - 0.5f) * view_z / camera.half_focal_x;
    const f32 y = (0.5f - position.y) * view_z / camera.half_focal_y;
    offset = camera.right * x + camera.up * y + camera.forward * (view_z - camera.distance);
    valid = true;
}

void WeatherParticlePool::Reproject(usize i, const internal::WorldCameraBasis& previous,
                                    const internal::WorldCameraBasis& current, Vec3 target_delta, Vec2 yaw) noexcept {
    auto& p = m_projection[i];
    p.Anchor(previous, {m_pos_x[i], m_pos_y[i]});
    // A positive orbit rotates the stored point in the opposite direction around world up.
    p.offset = {yaw.x * p.offset.x - yaw.y * p.offset.z, p.offset.y, yaw.y * p.offset.x + yaw.x * p.offset.z};
    p.offset -= target_delta;
    p.view_z = current.distance + core::math::Dot(p.offset, current.forward);
    const bool in_depth_range = p.view_z >= current.near_plane && p.view_z <= current.far_plane;
    p.clipped = !in_depth_range;
    if (p.clipped) return;
    // Ambient flakes keep their authored pixel sizes. World bursts and their light footprints zoom together.
    if ((m_flags[i] & weather::kParticleFlagWorldAnchored) != 0u) {
        p.magnification = p.initial_span * current.half_focal_y / p.view_z;
    }
    m_pos_x[i] = 0.5f + core::math::Dot(p.offset, current.right) * current.half_focal_x / p.view_z;
    m_pos_y[i] = 0.5f - core::math::Dot(p.offset, current.up) * current.half_focal_y / p.view_z;
    WrapAmbient(i);
}

namespace {

[[nodiscard]] auto ProjectionKey(const internal::WorldCameraBasis& camera) noexcept {
    const Vec2 focal{camera.half_focal_x, camera.half_focal_y};
    const Vec2 clip{camera.near_plane, camera.far_plane};
    return std::tuple{std::tie(camera.right, camera.up, camera.forward), camera.distance, focal, clip};
}

} // namespace

void WeatherParticlePool::ResetCameraProjections(bool first_view) noexcept {
    for (usize i = 0u; i < m_count; ++i) {
        if (ParallaxScale(i) > 0.0f) ResetProjection(i, first_view ? m_projection[i].view_z : 0.0f);
    }
}

void WeatherParticlePool::UpdateCamera(const internal::WorldCameraBasis* previous,
                                       const internal::WorldCameraBasis* current, bool pan_applied) noexcept {
    const bool first_view = m_camera_distance == 0.0f;
    if (!current && first_view) return;
    m_camera_distance = current ? current->distance : 0.0f;
    if (m_count == 0u) return;
    if (!previous || !current) {
        ResetCameraProjections(first_view);
        return;
    }
    const Vec3 delta = pan_applied ? Vec3{0.0f} : current->target - previous->target;
    if (delta == Vec3{0.0f} && ProjectionKey(*previous) == ProjectionKey(*current)) return;
    for (usize i = 0u; i < m_count; ++i) {
        if (ParallaxScale(i) > 0.0f) Reproject(i, *previous, *current, delta);
    }
}

void WeatherParticlePool::ApplyWeatherMotion(const internal::WorldCameraBasis& camera, Vec3 motion) noexcept {
    if (m_count == 0u || std::abs(motion.x) >= kParallaxMaxStepNorm || std::abs(motion.y) >= kParallaxMaxStepNorm)
        return;
    const Vec3 scroll =
        (camera.right * (motion.x / camera.half_focal_x) - camera.up * (motion.y / camera.half_focal_y)) *
        camera.distance;
    const Vec2 yaw{std::cos(motion.z), std::sin(motion.z)};
    for (usize i = 0u; i < m_count; ++i) {
        if ((m_flags[i] & weather::kParticleFlagWorldAnchored) != 0u || ParallaxScale(i) == 0.0f) continue;
        Reproject(i, camera, camera, scroll, yaw);
    }
}

void WeatherParticlePool::EvictWorldAnchored() noexcept {
    EvictFlagged(weather::kParticleFlagWorldAnchored);
}

void WeatherParticlePool::EvictSampledCues() noexcept {
    EvictFlagged(weather::kParticleFlagSampledCue);
}

void WeatherParticlePool::EvictFlagged(u8 mask) noexcept {
    usize i = 0u;
    while (i < m_count) {
        if ((m_flags[i] & mask) != 0u) {
            RemoveAt(i);
            continue;
        }
        ++i;
    }
}

f32 WeatherParticlePool::EffectiveAlpha(usize idx) const noexcept {
    if (m_projection[idx].clipped) return 0.0f;
    const f32 t = std::clamp(m_life[idx] / m_max_life[idx], 0.0f, 1.0f);
    const auto kind = static_cast<ParticleKind>(m_kind[idx]);
    if (IsTwinklingKind(kind)) {
        const f32 twinkle = kTwinkleBase + (kTwinkleAmp * std::sin((m_life[idx] * kTwinkleFreq) + m_phase[idx]));
        return m_a[idx] * std::sin(t * weather::kPi) * twinkle;
    }
    if (kind == ParticleKind::LightBeam) return m_a[idx] * std::sin(t * weather::kPi);
    if (kind == ParticleKind::RainSplash) return m_a[idx] * (1.0f - t);
    const f32 raw_in = std::clamp(t / kFadeInEnd, 0.0f, 1.0f);
    const f32 ease_in = raw_in * raw_in * (3.0f - (2.0f * raw_in));
    const f32 rem = 1.0f - t;
    const f32 fade_out = t > kFadeInEnd ? std::min(1.0f, (rem * rem * rem) / kFadeOutDenom) : 1.0f;
    return m_a[idx] * std::min(ease_in, 1.0f) * fade_out;
}

Vec3 WeatherParticlePool::SampleColor(usize idx) const noexcept {
    const Vec3 start{m_r[idx], m_g[idx], m_b[idx]};
    if ((m_flags[idx] & weather::kParticleFlagOklabShift) == 0u) return start;
    const f32 t = std::clamp(m_life[idx] / std::max(weather::kMinLifeSec, m_max_life[idx]), 0.0f, 1.0f);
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

        const bool animated = (m_flags[i] & weather::kParticleFlagAnimatedLifetime) != 0u;
        const f32 size_scale =
            m_projection[i].magnification * (animated ? std::max(1.0f, view_h / kDefaultWeatherViewH) : 1.0f);
        f32 encoded_kind = static_cast<f32>(m_kind[i]);
        if (animated) {
            const f32 age = m_max_life[i] > 0.0f ? std::clamp(m_life[i] / m_max_life[i], 0.0f, 1.0f) : 0.0f;
            encoded_kind += kAnimatedKindFracBase + (kAnimatedKindFracSpan * age);
        }
        QuadEmitSpec quad_spec{
            .center = Vec2{m_pos_x[i] * view_w, m_pos_y[i] * view_h},
            .half_size = Vec2{m_size_x[i] * 0.5f * size_scale, m_size_y[i] * 0.5f * size_scale},
            .dir = Vec2{1.0f, 0.0f},
            .rgb = SampleColor(i),
            .alpha = alpha,
            .kind = encoded_kind,
            .emissive = m_emissive[i],
        };
        if ((m_flags[i] & weather::kParticleFlagVelocityAligned) != 0u) {
            const f32 svx = m_vel_x[i] * view_w;
            const f32 svy = m_vel_y[i] * view_h;
            const f32 len_sq = (svx * svx) + (svy * svy);
            if (len_sq > kMinVelAlignLenSq) {
                const f32 inv_len = 1.0f / std::sqrt(len_sq);
                quad_spec.dir = Vec2{svx * inv_len, svy * inv_len};
            }
        }
        EmitParticleQuad(out, written, quad_spec);
    }
}

usize WeatherParticlePool::FillParticleVertices(MutSpan<WeatherParticleVertex> out, f32 view_w,
                                                f32 view_h) const noexcept {
    if (m_vanilla_disabled || m_count == 0u || out.size() < kVerticesPerWeatherParticle || view_w <= 0.0f ||
        view_h <= 0.0f) {
        return 0u;
    }
    usize written = 0u;
    EmitLayer(static_cast<u8>(ParticleLayer::Effect), out, written, view_w, view_h);
    EmitLayer(static_cast<u8>(ParticleLayer::EffectFront), out, written, view_w, view_h);
    return written;
}

usize WeatherParticlePool::CollectLightCandidates() noexcept {
    usize cand_count = 0u;
    for (usize i = 0u; i < m_count; ++i) {
        if (m_emissive[i] < kMinEmissiveForLight) continue;
        const f32 kind_gain = IsFocusedBeamKind(static_cast<ParticleKind>(m_kind[i])) ? kBeamLightIntensityScale : 1.0f;
        const f32 intensity =
            std::clamp(EffectiveAlpha(i) * m_emissive[i] * kLightIntensityScale * kind_gain, 0.0f, kLightIntensityMax);
        if (intensity <= kLightIntensityMin) continue;
        m_light_candidates[cand_count++] = i;
        m_light_intensities[i] = intensity;
    }
    return cand_count;
}

usize WeatherParticlePool::FillParticleLights(MutSpan<ParticleLight> out, f32 logical_view_w) noexcept {
    // Logical coordinates keep the reference frame centered between the widescreen margins.
    const f32 width = std::max(kDefaultWeatherViewW, logical_view_w);
    const usize count = FillParticleLights(out, Vec2{width, kDefaultWeatherViewH});
    const f32 margin = 0.5f * (width - kDefaultWeatherViewW);
    for (usize i = 0u; i < count; ++i) out[i].x -= margin;
    return count;
}

usize WeatherParticlePool::FillParticleLights(MutSpan<ParticleLight> out, Vec2 viewport_px) noexcept {
    if (m_vanilla_disabled || m_count == 0u || out.empty()) return 0u;
    const usize cand_count = CollectLightCandidates();
    if (cand_count == 0u) return 0u;

    const usize limit = std::min({cand_count, out.size(), kMaxWeatherParticleLights});
    if (cand_count > limit) {
        std::partial_sort(m_light_candidates.begin(), m_light_candidates.begin() + static_cast<isize>(limit),
                          m_light_candidates.begin() + static_cast<isize>(cand_count),
                          [this](usize a, usize b) { return m_light_intensities[a] > m_light_intensities[b]; });
    }
    for (usize c = 0u; c < limit; ++c) {
        const usize idx = m_light_candidates[c];
        const f32 radius_scale =
            IsFocusedBeamKind(static_cast<ParticleKind>(m_kind[idx])) ? kBeamLightRadiusScale : 1.0f;
        out[c] = ParticleLight{
            .id = m_next_light_id + static_cast<u32>(c + 1u),
            .space = LightSpace::Screen,
            .x = m_pos_x[idx] * viewport_px.x,
            .y = m_pos_y[idx] * viewport_px.y,
            .view_z = m_projection[idx].view_z,
            .radius = (kLightRadiusBase + (m_size_x[idx] * kLightRadiusSizeScale)) * radius_scale *
                      m_projection[idx].magnification,
            .intensity = m_light_intensities[idx],
            .color_rgb = PackRgb24(SampleColor(idx)),
            .flicker_amp = 0.0f,
            .flicker_hz = 0.0f,
            .enabled = true,
        };
    }
    return limit;
}

} // namespace client
