#pragma once

// Shared engine-wide numeric defaults with zero external dependencies.
// Byte and bit unit constants (kBitsPerByte, kBytesPerKiB, kBytesPerMiB, kBytesPerGiB)
// live in engine/base/scalars.hpp; kRgbaChannels lives in engine/base/format_adapters.hpp.

#include <engine/base/scalars.hpp>

namespace core {

inline constexpr f32 kFixedSimHz = 60.0f;
inline constexpr f32 kFixedSimDt = 1.0f / kFixedSimHz;
inline constexpr u32 kDefaultViewportWidth = 1280u;
inline constexpr u32 kDefaultViewportHeight = 720u;

} // namespace core
