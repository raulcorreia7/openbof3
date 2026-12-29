#pragma once

#include <engine/core/scalars.hpp>

namespace client {

using core::f32;
using core::u32;
using core::u8;

// Final screen presentation filter; sprite and UI batches keep their own sampling.
enum class PresentationFilter : u8 {
    Nearest,
    Linear,
    Sharp,
    Cubic,
    Crt,
    Scale2x,
};

// How much of the game world to frame horizontally and vertically.
enum class DisplayAspectMode : u8 {
    Auto = 0,      // Hor+ above 4:3 (up to max_auto_aspect), Vert+ below 4:3
    Classic4x3,    // Authentic 4:3 framing (pillarboxed/letterboxed, never stretched)
    Wide16x10,     // Explicit 16:10 Hor+ framing
    Wide16x9,      // Explicit 16:9 Hor+ framing
    Ultrawide21x9, // Explicit 21:9 Hor+ framing
    SuperWide32x9, // Explicit 32:9 Hor+ framing
};

// How the rendered game viewport maps onto the physical window/display.
enum class DisplayScaleMode : u8 {
    Fit = 0, // Aspect-preserving maximum fit inside the usable safe area
    Integer, // Whole-number pixel multiple centered in safe area
    Fill,    // Edge-to-edge fill across the usable safe area
    FitCrt,  // Aspect-preserving fit with console NTSC CRT pixel aspect ratio (128:105)
    Stretch, // Direct stretch across the usable safe area
};

// Internal game rasterization density independent of window size.
struct InternalResolution {
    u32 scale_factor = 0u;  // 0 = Native (match present rect); 1..8 = N * base_logical_height
    u32 custom_width = 0u;  // Optional explicit width when both custom_width and custom_height > 0
    u32 custom_height = 0u; // Optional explicit height

    [[nodiscard]] constexpr bool IsNative() const noexcept {
        return scale_factor == 0u && (custom_width == 0u || custom_height == 0u);
    }
    [[nodiscard]] constexpr bool IsCustom() const noexcept { return custom_width > 0u && custom_height > 0u; }
    [[nodiscard]] constexpr bool operator==(const InternalResolution&) const noexcept = default;
};

struct DisplayConfig {
    DisplayAspectMode aspect_mode = DisplayAspectMode::Auto;
    DisplayScaleMode scale_mode = DisplayScaleMode::Fit;
    InternalResolution internal_res{};
    f32 reference_aspect = 4.0f / 3.0f;
    f32 max_auto_aspect = 4.0f; // Covers up to 4:1 super-ultrawide displays (368 extra cols/side)
    u32 base_logical_height = 240u;

    [[nodiscard]] constexpr bool operator==(const DisplayConfig&) const noexcept = default;
};

} // namespace client
