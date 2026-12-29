#pragma once

#include <engine/client/render/visual_fx.hpp>

#include <numbers>

namespace client::vfx {

inline constexpr f32 kUpAngle = -std::numbers::pi_v<f32> * 0.5f;
inline constexpr u32 kRgbMask = 0xFFFFFFu;
inline constexpr f32 kMaxCustomImpulsePeak = 0.24f;
inline constexpr f32 kMaxPresetImpulseScale = 1.35f;
inline constexpr f32 kMinPulseIntensity = 0.001f;
inline constexpr f32 kPulseDurationMinSec = 0.05f;
inline constexpr f32 kPulseDurationMaxSec = 2.0f;
inline constexpr f32 kPulseDecayPowerMin = 0.5f;
inline constexpr f32 kPulseDecayPowerMax = 6.0f;

[[nodiscard]] u32 ImpulsePresetRgb(LightImpulsePreset preset, u32 custom_rgb) noexcept;
[[nodiscard]] Vec3 Rgb24ToLinearVec3(u32 rgb) noexcept;

} // namespace client::vfx
