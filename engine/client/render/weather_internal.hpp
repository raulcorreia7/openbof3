#pragma once

#include <engine/client/render/weather_particles.hpp>

#include <numbers>

namespace client::weather {

inline constexpr f32 kPi = std::numbers::pi_v<f32>;
inline constexpr f32 kPi2 = 2.0f * kPi;
inline constexpr f32 kMaxDtSec = 0.1f;
inline constexpr f32 kMinLifeSec = 0.05f;
inline constexpr f32 kMaxIntensity = 2.0f;
inline constexpr u32 kRgbMask = 0xFFFFFFu;

inline constexpr u8 kParticleFlagVelocityAligned = 1u << 0u;
inline constexpr u8 kParticleFlagWorldAnchored = 1u << 1u;
inline constexpr u8 kParticleFlagOklabShift = 1u << 2u;
inline constexpr u8 kParticleFlagAnimatedLifetime = 1u << 3u;
inline constexpr u8 kParticleFlagScreenCue = 1u << 4u;
inline constexpr u8 kParticleFlagSampledCue = 1u << 5u;

} // namespace client::weather
