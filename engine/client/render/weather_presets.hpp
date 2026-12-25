#pragma once

// Weather emitter presets (rain, snow, embers, dust, fog) targeting client::ParticlePool.

#include <engine/client/particles.hpp>
#include <engine/core/color.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

namespace client {

using core::f32;
using core::StrView;
using core::u8;
using core::Vec3;
using core::Xoshiro256PlusPlus;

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

[[nodiscard]] StrView WeatherKindName(WeatherKind kind) noexcept;
[[nodiscard]] WeatherPreset MakeWeatherPreset(WeatherKind kind, f32 intensity = 1.0f) noexcept;

// Steps `pool` with the preset's emitter config and wind applied as lateral acceleration.
void StepWeatherParticles(ParticlePool& pool, f32 dt, Vec3 origin, const WeatherPreset& preset,
                          core::Xoshiro256PlusPlus& rng) noexcept;

} // namespace client
