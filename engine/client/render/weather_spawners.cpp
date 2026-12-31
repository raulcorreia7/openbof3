#include "weather_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace client {

namespace {

constexpr f32 kFrontLayerChance = 0.35f;

struct Range {
    f32 lo = 0.0f;
    f32 hi = 0.0f;
};

struct AmbientSpawnRule {
    ParticleKind kind = ParticleKind::Ember;
    Range px{};
    Range py{};
    Range vx{};
    Range vy{};
    f32 wind_x_scale = 0.0f;
    Range size_x{};
    f32 fixed_sy = 0.0f; // >0: use fixed (size_x.lo, fixed_sy); <=0: square/aspect from NextRange(size_x)
    f32 aspect_x = 1.0f; // when fixed_sy <= 0, sx = sz * aspect_x, sy = sz
    Range life{};
    Vec3 rgb_primary{1.0f, 1.0f, 1.0f};
    Vec3 rgb_alt{1.0f, 1.0f, 1.0f};
    f32 alt_chance = 0.0f;
    f32 alpha = 0.5f;
    f32 emissive_scale = 0.0f;
};

constexpr std::array<f32, kWeatherPresetCount> kSpawnRates = {
    0.0f,   // Clear
    140.0f, // Rain
    260.0f, // Storm
    42.0f,  // Snow
    125.0f, // Blizzard
    16.0f,  // Dust
    10.0f,  // Fireflies
    36.0f,  // Embers
    165.0f, // Sandstorm
    24.0f,  // Crystal
    14.0f,  // Leaves
};

// clang-format off
constexpr std::array<AmbientSpawnRule, kWeatherPresetCount> kAmbientSpawnRules = {{
    // Clear (unused)
    {},
    // Rain
    {.kind = ParticleKind::Rain, .px = {-0.08f, 1.18f}, .py = {-0.06f, -0.06f},
     .vx = {-0.10f, -0.10f}, .vy = {1.05f, 1.40f}, .wind_x_scale = 1.0f,
     .size_x = {2.0f, 2.0f}, .fixed_sy = 18.0f, .life = {0.65f, 0.95f},
     .rgb_primary = {0.72f, 0.84f, 1.0f}, .alpha = 0.34f},
    // Storm
    {.kind = ParticleKind::Rain, .px = {-0.08f, 1.18f}, .py = {-0.06f, -0.06f},
     .vx = {-0.32f, -0.32f}, .vy = {1.45f, 1.85f}, .wind_x_scale = 1.0f,
     .size_x = {2.6f, 2.6f}, .fixed_sy = 24.0f, .life = {0.65f, 0.95f},
     .rgb_primary = {0.72f, 0.84f, 1.0f}, .alpha = 0.44f},
    // Snow
    {.kind = ParticleKind::Snow, .px = {-0.10f, 1.15f}, .py = {-0.04f, -0.04f},
     .vx = {-0.04f, -0.04f}, .vy = {0.11f, 0.22f}, .wind_x_scale = 1.0f,
     .size_x = {2.4f, 5.2f}, .life = {3.2f, 5.8f},
     .rgb_primary = {0.96f, 0.98f, 1.0f}, .alpha = 0.46f},
    // Blizzard
    {.kind = ParticleKind::Snow, .px = {-0.10f, 1.15f}, .py = {-0.04f, -0.04f},
     .vx = {-0.45f, -0.45f}, .vy = {0.32f, 0.52f}, .wind_x_scale = 1.0f,
     .size_x = {3.0f, 6.2f}, .life = {3.2f, 5.8f},
     .rgb_primary = {0.96f, 0.98f, 1.0f}, .alpha = 0.54f},
    // Dust (sparse sunlit depth-layered micro-motes: 0.8-2.2px, alpha 0.06-0.14)
    {.kind = ParticleKind::DesertSand, .px = {0.0f, 1.0f}, .py = {0.05f, 0.95f},
     .vx = {0.04f, 0.11f}, .vy = {-0.02f, 0.02f}, .wind_x_scale = 0.0f,
     .size_x = {0.8f, 2.2f}, .life = {3.2f, 5.8f},
     .rgb_primary = {0.92f, 0.86f, 0.72f}, .alpha = 0.11f},
    // Fireflies
    {.kind = ParticleKind::Firefly, .px = {0.05f, 0.95f}, .py = {0.15f, 0.88f},
     .vx = {-0.03f, 0.03f}, .vy = {-0.03f, 0.02f}, .wind_x_scale = 0.0f,
     .size_x = {6.0f, 10.5f}, .life = {3.5f, 6.5f},
     .rgb_primary = {1.0f, 0.92f, 0.42f}, .alpha = 0.64f, .emissive_scale = 0.68f},
    // Embers
    {.kind = ParticleKind::Ember, .px = {0.02f, 0.98f}, .py = {0.75f, 1.05f},
     .vx = {-0.08f, 0.10f}, .vy = {-0.34f, -0.14f}, .wind_x_scale = 1.0f,
     .size_x = {3.5f, 7.2f}, .life = {1.8f, 3.6f},
     .rgb_primary = {1.0f, 0.48f, 0.16f}, .alpha = 0.68f, .emissive_scale = 1.0f},
    // Sandstorm (whisper-thin tapered air wisps, alpha 0.14-0.24)
    {.kind = ParticleKind::DesertSand, .px = {-0.06f, -0.06f}, .py = {0.05f, 0.95f},
     .vx = {0.85f, 1.45f}, .vy = {-0.04f, 0.09f}, .wind_x_scale = 1.0f,
     .size_x = {18.0f, 24.0f}, .fixed_sy = 1.4f, .life = {0.85f, 1.35f},
     .rgb_primary = {0.86f, 0.69f, 0.42f}, .alpha = 0.22f},
    // Crystal
    {.kind = ParticleKind::CrystalSparkle, .px = {0.06f, 0.94f}, .py = {0.10f, 0.90f},
     .vx = {-0.02f, 0.02f}, .vy = {-0.07f, -0.02f}, .wind_x_scale = 0.0f,
     .size_x = {5.5f, 10.0f}, .life = {1.8f, 3.8f},
     .rgb_primary = {1.0f, 0.86f, 0.48f}, .rgb_alt = {0.45f, 0.95f, 1.0f},
     .alt_chance = 0.65f, .alpha = 0.68f, .emissive_scale = 0.65f},
    // Leaves
    {.kind = ParticleKind::LeafPetal, .px = {-0.05f, 1.05f}, .py = {-0.04f, -0.04f},
     .vx = {-0.06f, 0.08f}, .vy = {0.11f, 0.20f}, .wind_x_scale = 1.0f,
     .size_x = {5.5f, 9.0f}, .aspect_x = 0.75f, .life = {3.5f, 6.2f},
     .rgb_primary = {0.62f, 0.80f, 0.36f}, .rgb_alt = {0.96f, 0.68f, 0.74f},
     .alt_chance = 0.45f, .alpha = 0.58f},
}};
// clang-format on

[[nodiscard]] f32 SpawnRateFor(const WeatherConfig& cfg) noexcept {
    if (!cfg.enabled || cfg.intensity <= 0.0f) return 0.0f;
    const usize idx = core::ToIndex(cfg.preset);
    if (idx >= kSpawnRates.size()) return 0.0f;
    return kSpawnRates[idx] * std::clamp(cfg.intensity, 0.0f, weather::kMaxIntensity);
}

} // namespace

void WeatherParticlePool::SpawnAmbient(const WeatherConfig& cfg) noexcept {
    const usize idx = core::ToIndex(cfg.preset);
    if (idx == 0u || idx >= kAmbientSpawnRules.size()) return;
    const AmbientSpawnRule& r = kAmbientSpawnRules[idx];
    const Vec3 tint = UnpackRgb24(cfg.tint_rgb);
    const ParticleLayer layer = NextFloat01() < kFrontLayerChance ? ParticleLayer::EffectFront : ParticleLayer::Effect;

    const f32 px = (r.px.lo == r.px.hi) ? r.px.lo : NextRange(r.px.lo, r.px.hi);
    const f32 py = (r.py.lo == r.py.hi) ? r.py.lo : NextRange(r.py.lo, r.py.hi);
    const f32 vx = ((r.vx.lo == r.vx.hi) ? r.vx.lo : NextRange(r.vx.lo, r.vx.hi)) + (cfg.wind_x * r.wind_x_scale);
    const f32 vy = (r.vy.lo == r.vy.hi) ? r.vy.lo : NextRange(r.vy.lo, r.vy.hi);

    f32 sx = r.size_x.lo;
    f32 sy = r.fixed_sy;
    if (r.fixed_sy <= 0.0f) {
        const f32 sz = NextRange(r.size_x.lo, r.size_x.hi);
        sx = sz * r.aspect_x;
        sy = sz;
    }

    const Vec3 base_rgb = (r.alt_chance > 0.0f && NextFloat01() < r.alt_chance) ? r.rgb_alt : r.rgb_primary;
    PushParticle(ParticleInit{
        .kind = r.kind,
        .layer = layer,
        .px = px,
        .py = py,
        .vx = vx,
        .vy = vy,
        .sx = sx,
        .sy = sy,
        .life_sec = NextRange(r.life.lo, r.life.hi),
        .start_rgb = Vec3{base_rgb.x * tint.x, base_rgb.y * tint.y, base_rgb.z * tint.z},
        .alpha = r.alpha,
        .emissive = r.emissive_scale * cfg.light_gain,
    });
}

void WeatherParticlePool::StepSpawner(const WeatherConfig& cfg, f32 dt) noexcept {
    if (m_vanilla_disabled || dt <= 0.0f) return;
    const f32 rate = SpawnRateFor(cfg);
    if (rate > 0.0f) {
        m_spawn_accum += rate * dt;
        while (m_spawn_accum >= 1.0f) {
            m_spawn_accum -= 1.0f;
            SpawnAmbient(cfg);
        }
    }

    const f32 derived_gust = cfg.gust_strength > 0.0f
                                 ? cfg.gust_strength
                                 : ((cfg.enabled && cfg.intensity > 0.0f)
                                        ? std::clamp(std::abs(cfg.wind_x) + cfg.intensity * 0.35f, 0.0f, 1.0f)
                                        : 0.0f);
    if (derived_gust <= 0.0f) return;
    const WindWispParams wisp =
        ResolveWindWispParams(derived_gust, cfg.indoor_or_menu, m_vanilla_disabled, cfg.reduced_motion);
    if (!wisp.active || wisp.wisp_alpha <= 0.0f) return;

    constexpr f32 kBaseWindWispRate = 4.0f;
    constexpr f32 kGustWindWispRate = 8.0f;
    constexpr f32 kMoteSpawnChance = 0.32f;
    constexpr f32 kGustEnvFreqA = 0.42f;
    constexpr f32 kGustEnvFreqB = 0.19f;
    constexpr f32 kGustEnvPhaseA = 1.10f;
    constexpr Vec3 kWispTint{0.93f, 0.96f, 1.0f};
    constexpr Vec3 kMoteTint{0.98f, 0.94f, 0.84f};
    m_gust_clock += dt;
    const f32 gust_wave = cfg.reduced_motion
                              ? 1.0f
                              : (0.88f + 0.18f * std::sin(m_gust_clock * kGustEnvFreqA + kGustEnvPhaseA) *
                                             std::cos(m_gust_clock * kGustEnvFreqB));
    const f32 wisp_rate = (kBaseWindWispRate + kGustWindWispRate * std::clamp(derived_gust, 0.0f, 1.0f)) * gust_wave;
    m_wind_spawn_accum += wisp_rate * dt;
    while (m_wind_spawn_accum >= 1.0f) {
        m_wind_spawn_accum -= 1.0f;
        const bool spawn_mote = NextFloat01() < kMoteSpawnChance;
        const ParticleLayer layer =
            NextFloat01() < kFrontLayerChance ? ParticleLayer::EffectFront : ParticleLayer::Effect;
        const f32 vx =
            wisp.flow_speed > 0.0f ? (wisp.flow_speed * gust_wave * NextRange(0.75f, 1.25f) + cfg.wind_x * 0.5f) : 0.0f;
        const f32 vy = wisp.flow_speed > 0.0f ? NextRange(-0.022f, 0.022f) : 0.0f;
        if (spawn_mote) {
            const f32 sz = NextRange(wisp.mote_min_px, wisp.mote_max_px);
            PushParticle(ParticleInit{
                .kind = ParticleKind::DesertSand,
                .layer = layer,
                .px = NextRange(0.02f, 0.98f),
                .py = NextRange(0.06f, 0.92f),
                .vx = vx * 0.24f,
                .vy = vy * 0.5f,
                .sx = sz,
                .sy = sz,
                .life_sec = NextRange(2.4f, 4.4f),
                .start_rgb = kMoteTint,
                .alpha = wisp.mote_alpha,
            });
        } else {
            PushParticle(ParticleInit{
                .kind = ParticleKind::WindWisp,
                .layer = layer,
                .px = wisp.flow_speed > 0.0f ? NextRange(-0.08f, 0.35f) : NextRange(0.05f, 0.95f),
                .py = NextRange(0.08f, 0.90f),
                .vx = vx,
                .vy = vy,
                .sx = NextRange(18.0f, 30.0f),
                .sy = NextRange(1.4f, 2.3f),
                .life_sec = NextRange(1.2f, 2.2f),
                .start_rgb = kWispTint,
                .alpha = wisp.wisp_alpha,
                .flags = wisp.flow_speed > 0.0f ? weather::kParticleFlagVelocityAligned : u8{0u},
            });
        }
    }
}

WindWispParams ResolveWindWispParams(f32 gust_strength, bool indoor_or_menu, bool vanilla,
                                     bool reduced_motion) noexcept {
    constexpr f32 kBreezeAlphaMin = 0.07f;
    constexpr f32 kBreezeAlphaMax = 0.15f;
    constexpr f32 kGustAlphaMax = 0.24f;
    constexpr f32 kMoteAlphaMin = 0.06f;
    constexpr f32 kMoteAlphaMax = 0.14f;
    constexpr f32 kIndoorAtten = 0.35f;
    constexpr f32 kBreezeSpeed = 0.35f;
    constexpr f32 kGustSpeedGain = 0.85f;
    constexpr f32 kHalfGust = 0.5f;
    constexpr f32 kHalfSpanScale = 2.0f;
    if (vanilla) return WindWispParams{};
    const f32 g = std::clamp(gust_strength, 0.0f, 1.0f);
    const f32 atten = indoor_or_menu ? kIndoorAtten : 1.0f;
    const f32 wisp_a =
        (g <= kHalfGust ? (kBreezeAlphaMin + (kBreezeAlphaMax - kBreezeAlphaMin) * (g * kHalfSpanScale))
                        : (kBreezeAlphaMax + (kGustAlphaMax - kBreezeAlphaMax) * ((g - kHalfGust) * kHalfSpanScale))) *
        atten;
    const f32 mote_a = (kMoteAlphaMin + (kMoteAlphaMax - kMoteAlphaMin) * g) * atten;
    return WindWispParams{
        .wisp_alpha = wisp_a,
        .mote_alpha = mote_a,
        .flow_speed = reduced_motion ? 0.0f : (kBreezeSpeed + g * kGustSpeedGain),
        .active = true,
    };
}

} // namespace client
