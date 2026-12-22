#include <engine/client/weather_presets.hpp>

#include <algorithm>
#include <cmath>

namespace client {
namespace {

inline constexpr f32 kMaxWeatherIntensity = 4.0f;

[[nodiscard]] f32 sanitize_intensity(f32 value) noexcept {
    return std::isfinite(value) ? std::clamp(value, 0.0f, kMaxWeatherIntensity) : 0.0f;
}

} // namespace

StrView weather_kind_name(WeatherKind kind) noexcept {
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

WeatherPreset make_weather_preset(WeatherKind kind, f32 intensity) noexcept {
    const f32 scale = sanitize_intensity(intensity);
    WeatherPreset preset{};
    preset.kind = kind;
    preset.emitter.shape = EmitterShape::Box;
    preset.emitter.gradient_space = GradientSpace::Oklab;

    switch (kind) {
    case WeatherKind::Clear:
        break;
    case WeatherKind::Rain:
        preset.emitter.spawn_rate = 180.0f * scale;
        preset.emitter.life_min = 0.6f;
        preset.emitter.life_max = 1.1f;
        preset.emitter.speed_min = 8.0f;
        preset.emitter.speed_max = 12.0f;
        preset.emitter.size_start = 0.06f;
        preset.emitter.size_end = 0.04f;
        preset.emitter.gravity = Vec3{0.0f, -18.0f, 0.0f};
        preset.emitter.drag = 0.05f;
        preset.emitter.start_color = LinearColor{0.62f, 0.74f, 0.90f, 0.55f};
        preset.emitter.end_color = LinearColor{0.62f, 0.74f, 0.90f, 0.10f};
        preset.emitter.shape_extents = Vec3{18.0f, 1.5f, 18.0f};
        preset.fog_density = 0.015f * scale;
        preset.fog_tint = LinearColor{0.42f, 0.50f, 0.62f, 0.35f};
        preset.wind_x = 1.8f * scale;
        preset.wind_z = 0.4f * scale;
        break;
    case WeatherKind::Snow:
        preset.emitter.spawn_rate = 90.0f * scale;
        preset.emitter.life_min = 3.0f;
        preset.emitter.life_max = 5.5f;
        preset.emitter.speed_min = 0.4f;
        preset.emitter.speed_max = 1.1f;
        preset.emitter.size_start = 0.12f;
        preset.emitter.size_end = 0.08f;
        preset.emitter.gravity = Vec3{0.0f, -1.2f, 0.0f};
        preset.emitter.drag = 0.9f;
        preset.emitter.start_color = LinearColor{0.92f, 0.95f, 1.0f, 0.85f};
        preset.emitter.end_color = LinearColor{0.92f, 0.95f, 1.0f, 0.0f};
        preset.emitter.shape_extents = Vec3{16.0f, 2.0f, 16.0f};
        preset.fog_density = 0.020f * scale;
        preset.fog_tint = LinearColor{0.78f, 0.84f, 0.94f, 0.40f};
        preset.wind_x = 0.9f * scale;
        preset.wind_z = -0.3f * scale;
        break;
    case WeatherKind::Embers:
        preset.emitter.spawn_rate = 45.0f * scale;
        preset.emitter.life_min = 1.8f;
        preset.emitter.life_max = 3.6f;
        preset.emitter.speed_min = 0.6f;
        preset.emitter.speed_max = 1.8f;
        preset.emitter.size_start = 0.09f;
        preset.emitter.size_end = 0.02f;
        preset.emitter.gravity = Vec3{0.0f, 0.85f, 0.0f};
        preset.emitter.drag = 0.4f;
        preset.emitter.start_color = LinearColor{1.0f, 0.56f, 0.18f, 0.95f};
        preset.emitter.end_color = LinearColor{0.85f, 0.18f, 0.05f, 0.0f};
        preset.emitter.emissive_start = 2.4f;
        preset.emitter.emissive_end = 0.4f;
        preset.emitter.shape_extents = Vec3{12.0f, 1.0f, 12.0f};
        preset.fog_density = 0.010f * scale;
        preset.fog_tint = LinearColor{0.35f, 0.14f, 0.08f, 0.25f};
        preset.wind_x = 0.7f * scale;
        preset.wind_z = 0.5f * scale;
        break;
    case WeatherKind::Dust:
        preset.emitter.spawn_rate = 55.0f * scale;
        preset.emitter.life_min = 2.2f;
        preset.emitter.life_max = 4.4f;
        preset.emitter.speed_min = 0.5f;
        preset.emitter.speed_max = 1.6f;
        preset.emitter.size_start = 0.18f;
        preset.emitter.size_end = 0.34f;
        preset.emitter.gravity = Vec3{0.0f, -0.25f, 0.0f};
        preset.emitter.drag = 0.6f;
        preset.emitter.start_color = LinearColor{0.78f, 0.68f, 0.50f, 0.40f};
        preset.emitter.end_color = LinearColor{0.78f, 0.68f, 0.50f, 0.0f};
        preset.emitter.shape_extents = Vec3{16.0f, 2.5f, 16.0f};
        preset.fog_density = 0.028f * scale;
        preset.fog_tint = LinearColor{0.72f, 0.62f, 0.44f, 0.45f};
        preset.wind_x = 2.4f * scale;
        preset.wind_z = 0.2f * scale;
        break;
    case WeatherKind::Fog:
        preset.emitter.spawn_rate = 18.0f * scale;
        preset.emitter.life_min = 4.0f;
        preset.emitter.life_max = 7.5f;
        preset.emitter.speed_min = 0.15f;
        preset.emitter.speed_max = 0.45f;
        preset.emitter.size_start = 1.6f;
        preset.emitter.size_end = 2.8f;
        preset.emitter.gravity = Vec3{0.0f, 0.0f, 0.0f};
        preset.emitter.drag = 0.5f;
        preset.emitter.start_color = LinearColor{0.76f, 0.80f, 0.84f, 0.18f};
        preset.emitter.end_color = LinearColor{0.76f, 0.80f, 0.84f, 0.0f};
        preset.emitter.shape_extents = Vec3{20.0f, 2.0f, 20.0f};
        preset.fog_density = 0.055f * scale;
        preset.fog_tint = LinearColor{0.72f, 0.76f, 0.80f, 0.65f};
        preset.wind_x = 0.35f * scale;
        preset.wind_z = 0.15f * scale;
        break;
    }
    return preset;
}

void step_weather_particles(ParticlePool& pool, f32 dt, Vec3 origin, const WeatherPreset& preset,
                            core::Xoshiro256PlusPlus& rng) noexcept {
    if (!std::isfinite(dt) || dt <= 0.0f) return;
    EmitterConfig effective = preset.emitter;
    effective.gravity.x += preset.wind_x;
    effective.gravity.z += preset.wind_z;
    pool.simulate(dt, origin, effective, rng);
}

} // namespace client
