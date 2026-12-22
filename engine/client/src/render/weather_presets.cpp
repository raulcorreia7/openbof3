#include <engine/client/weather_presets.hpp>

#include <algorithm>
#include <cmath>

namespace client {
namespace {

inline constexpr f32 kMaxWeatherIntensity = 4.0f;

struct WeatherPresetTableEntry {
    f32 spawn_rate;
    f32 life_min;
    f32 life_max;
    f32 speed_min;
    f32 speed_max;
    f32 size_start;
    f32 size_end;
    Vec3 gravity;
    f32 drag;
    LinearColor start_color;
    LinearColor end_color;
    f32 emissive_start;
    f32 emissive_end;
    Vec3 shape_extents;
    f32 fog_density;
    LinearColor fog_tint;
    f32 wind_x;
    f32 wind_z;
};

constexpr WeatherPresetTableEntry kRainSpec{
    180.0f,
    0.6f,
    1.1f,
    8.0f,
    12.0f,
    0.06f,
    0.04f,
    Vec3{0.0f, -18.0f, 0.0f},
    0.05f,
    LinearColor{0.62f, 0.74f, 0.90f, 0.55f},
    LinearColor{0.62f, 0.74f, 0.90f, 0.10f},
    0.0f,
    0.0f,
    Vec3{18.0f, 1.5f, 18.0f},
    0.015f,
    LinearColor{0.42f, 0.50f, 0.62f, 0.35f},
    1.8f,
    0.4f,
};

constexpr WeatherPresetTableEntry kSnowSpec{
    90.0f,
    3.0f,
    5.5f,
    0.4f,
    1.1f,
    0.12f,
    0.08f,
    Vec3{0.0f, -1.2f, 0.0f},
    0.9f,
    LinearColor{0.92f, 0.95f, 1.0f, 0.85f},
    LinearColor{0.92f, 0.95f, 1.0f, 0.0f},
    0.0f,
    0.0f,
    Vec3{16.0f, 2.0f, 16.0f},
    0.020f,
    LinearColor{0.78f, 0.84f, 0.94f, 0.40f},
    0.9f,
    -0.3f,
};

constexpr WeatherPresetTableEntry kEmbersSpec{
    45.0f,
    1.8f,
    3.6f,
    0.6f,
    1.8f,
    0.09f,
    0.02f,
    Vec3{0.0f, 0.85f, 0.0f},
    0.4f,
    LinearColor{1.0f, 0.56f, 0.18f, 0.95f},
    LinearColor{0.85f, 0.18f, 0.05f, 0.0f},
    2.4f,
    0.4f,
    Vec3{12.0f, 1.0f, 12.0f},
    0.010f,
    LinearColor{0.35f, 0.14f, 0.08f, 0.25f},
    0.7f,
    0.5f,
};

constexpr WeatherPresetTableEntry kDustSpec{
    55.0f,
    2.2f,
    4.4f,
    0.5f,
    1.6f,
    0.18f,
    0.34f,
    Vec3{0.0f, -0.25f, 0.0f},
    0.6f,
    LinearColor{0.78f, 0.68f, 0.50f, 0.40f},
    LinearColor{0.78f, 0.68f, 0.50f, 0.0f},
    0.0f,
    0.0f,
    Vec3{16.0f, 2.5f, 16.0f},
    0.028f,
    LinearColor{0.72f, 0.62f, 0.44f, 0.45f},
    2.4f,
    0.2f,
};

constexpr WeatherPresetTableEntry kFogSpec{
    18.0f,
    4.0f,
    7.5f,
    0.15f,
    0.45f,
    1.6f,
    2.8f,
    Vec3{0.0f, 0.0f, 0.0f},
    0.5f,
    LinearColor{0.76f, 0.80f, 0.84f, 0.18f},
    LinearColor{0.76f, 0.80f, 0.84f, 0.0f},
    0.0f,
    0.0f,
    Vec3{20.0f, 2.0f, 20.0f},
    0.055f,
    LinearColor{0.72f, 0.76f, 0.80f, 0.65f},
    0.35f,
    0.15f,
};

[[nodiscard]] f32 SanitizeIntensity(f32 value) noexcept {
    return std::isfinite(value) ? std::clamp(value, 0.0f, kMaxWeatherIntensity) : 0.0f;
}

void ApplyWeatherSpec(WeatherPreset& preset, const WeatherPresetTableEntry& spec, f32 scale) noexcept {
    preset.emitter.spawn_rate = spec.spawn_rate * scale;
    preset.emitter.life_min = spec.life_min;
    preset.emitter.life_max = spec.life_max;
    preset.emitter.speed_min = spec.speed_min;
    preset.emitter.speed_max = spec.speed_max;
    preset.emitter.size_start = spec.size_start;
    preset.emitter.size_end = spec.size_end;
    preset.emitter.gravity = spec.gravity;
    preset.emitter.drag = spec.drag;
    preset.emitter.start_color = spec.start_color;
    preset.emitter.end_color = spec.end_color;
    preset.emitter.emissive_start = spec.emissive_start;
    preset.emitter.emissive_end = spec.emissive_end;
    preset.emitter.shape_extents = spec.shape_extents;
    preset.fog_density = spec.fog_density * scale;
    preset.fog_tint = spec.fog_tint;
    preset.wind_x = spec.wind_x * scale;
    preset.wind_z = spec.wind_z * scale;
}

} // namespace

StrView WeatherKindName(WeatherKind kind) noexcept {
    switch (kind) {
    case WeatherKind::Clear:
        return "clear";
    case WeatherKind::Rain:
        return "rain";
    case WeatherKind::Snow:
        return "snow";
    case WeatherKind::Embers:
        return "embers";
    case WeatherKind::Dust:
        return "dust";
    case WeatherKind::Fog:
        return "fog";
    }
    return "clear";
}

WeatherPreset MakeWeatherPreset(WeatherKind kind, f32 intensity) noexcept {
    const f32 scale = SanitizeIntensity(intensity);
    WeatherPreset preset{};
    preset.kind = kind;
    preset.emitter.shape = EmitterShape::Box;
    preset.emitter.gradient_space = GradientSpace::Oklab;

    switch (kind) {
    case WeatherKind::Clear:
        break;
    case WeatherKind::Rain:
        ApplyWeatherSpec(preset, kRainSpec, scale);
        break;
    case WeatherKind::Snow:
        ApplyWeatherSpec(preset, kSnowSpec, scale);
        break;
    case WeatherKind::Embers:
        ApplyWeatherSpec(preset, kEmbersSpec, scale);
        break;
    case WeatherKind::Dust:
        ApplyWeatherSpec(preset, kDustSpec, scale);
        break;
    case WeatherKind::Fog:
        ApplyWeatherSpec(preset, kFogSpec, scale);
        break;
    }
    return preset;
}

void StepWeatherParticles(ParticlePool& pool, f32 dt, Vec3 origin, const WeatherPreset& preset,
                          core::Xoshiro256PlusPlus& rng) noexcept {
    if (!std::isfinite(dt) || dt <= 0.0f) return;
    EmitterConfig effective = preset.emitter;
    effective.gravity.x += preset.wind_x;
    effective.gravity.z += preset.wind_z;
    pool.Simulate(dt, origin, effective, rng);
}

} // namespace client
