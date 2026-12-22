#pragma once

// Weather emitter presets (rain, snow, embers, dust, fog) targeting client::ParticlePool.

#include <engine/base/color.hpp>
#include <engine/base/rng.hpp>
#include <engine/base/scalars.hpp>
#include <engine/base/strings.hpp>
#include <engine/client/particles.hpp>

namespace client {

using namespace core;

enum class WeatherKind : u8 {
    Clear = 0,
    Rain,
    Snow,
    Embers,
    Dust,
    Fog,
};

struct WeatherPreset {
    WeatherKind kind = WeatherKind::Clear;
    EmitterConfig emitter{};
    f32 fog_density = 0.0f;
    LinearColor fog_tint = kTransparent;
    f32 wind_x = 0.0f;
    f32 wind_z = 0.0f;
};

[[nodiscard]] StrView weather_kind_name(WeatherKind kind) noexcept;
[[nodiscard]] WeatherPreset make_weather_preset(WeatherKind kind, f32 intensity = 1.0f) noexcept;

// Steps `pool` with the preset's emitter config and wind applied as lateral acceleration.
void step_weather_particles(ParticlePool& pool, f32 dt, Vec3 origin, const WeatherPreset& preset,
                            core::Xoshiro256PlusPlus& rng) noexcept;

} // namespace client
