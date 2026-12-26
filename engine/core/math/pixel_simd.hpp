#pragma once

// Runtime-dispatched SIMD pixel conversion micro-kernels (Scalar/SSSE3/AVX2/NEON/WasmSimd128).

#include <engine/core/scalars.hpp>

namespace core {

// Unpacks tightly packed 24-bit RGB pixels (3 bytes/pixel) into 32-bit RGBA8 pixels
// (4 bytes/pixel, opaque alpha = 0xFF). Safe for arbitrary pixel counts and unaligned pointers.
void UnpackRgb24ToRgba8(const u8* src_rgb24, u8* dst_rgba8, usize pixel_count) noexcept;

// Name of the active runtime-selected SIMD implementation (for diagnostics and tests).
[[nodiscard]] cstr PixelSimdTargetName() noexcept;

} // namespace core
