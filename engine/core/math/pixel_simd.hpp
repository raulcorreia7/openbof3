#pragma once

// Runtime-dispatched SIMD pixel conversion micro-kernels (Scalar/SSSE3/AVX2/NEON/WasmSimd128).

#include <engine/core/scalars.hpp>

namespace core {

// Unpacks tightly packed 24-bit RGB pixels (3 bytes/pixel) into 32-bit RGBA8 pixels
// (4 bytes/pixel, opaque alpha = 0xFF). Safe for arbitrary pixel counts and unaligned pointers.
void UnpackRgb24ToRgba8(const u8* src_rgb24, u8* dst_rgba8, usize pixel_count) noexcept;

// Unpacks 15-bit BGR/RGB555 words (R in bits 0..4, G in 5..9, B in 10..14) to RGBA8 using
// exact truncating (v * 255) / 31 scaling. When zero_transparent is true, word == 0 writes RGBA(0,0,0,0).
void UnpackRgb555ToRgba8(const u16* src_rgb555, u8* dst_rgba8, usize pixel_count,
                         bool zero_transparent = false) noexcept;

// Expands 8-bit palette indices through a 256-entry packed RGBA8 u32 palette into dst_rgba8.
void ExpandClut8ToRgba8(const u8* indices, const u32* palette_rgba, u8* dst_rgba8, usize pixel_count) noexcept;

// Name of the active runtime-selected SIMD implementation (for diagnostics and tests).
[[nodiscard]] cstr PixelSimdTargetName() noexcept;

} // namespace core
