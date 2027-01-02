#pragma once

#include <bof3/assets/schema/types.hpp>
#include <engine/core/types.hpp>

#include <algorithm>

namespace bof3::assets::import {

inline constexpr std::array<u8, 32u> kRgb5To8Exact = {
    0u,   8u,   16u,  24u,  32u,  41u,  49u,  57u,  65u,  74u,  82u,  90u,  98u,  106u, 115u, 123u,
    131u, 139u, 148u, 156u, 164u, 172u, 180u, 189u, 197u, 205u, 213u, 222u, 230u, 238u, 246u, 255u,
};

template <const auto& Channels = kRgb5To8Exact>
inline void WriteRgb555Rgba(MutByteSpan rgba, usize pixel_offset, u32 color) noexcept {
    constexpr u32 kChannelMask = 31u;
    constexpr u8 kOpaqueAlpha = 255u;
    rgba[pixel_offset + 0u] = static_cast<byte>(Channels[color & kChannelMask]);
    rgba[pixel_offset + 1u] = static_cast<byte>(Channels[(color >> 5u) & kChannelMask]);
    rgba[pixel_offset + 2u] = static_cast<byte>(Channels[(color >> 10u) & kChannelMask]);
    rgba[pixel_offset + 3u] = byte{kOpaqueAlpha};
}

// Decoded RGBA8 pixel from a 15-bit BGR555+STP palette color under tile lighting
// and semi-transparency mode (ABR: 0 half-blend, 1 additive, 2 subtractive, 3 quarter-additive).
struct DecodedPixel {
    u8 r = 0u;
    u8 g = 0u;
    u8 b = 0u;
    u8 a = 0u;
};

[[nodiscard]] constexpr DecodedPixel DecodeTilePixel(u16 color, u32 light, bool semi, u32 abr) noexcept {
    constexpr u16 kStpBit = 0x8000u;
    constexpr u32 kChannelMask = 31u;
    constexpr u32 kRedShift = 0u;
    constexpr u32 kGreenShift = 5u;
    constexpr u32 kBlueShift = 10u;
    constexpr u32 kMaxByte = 255u;
    constexpr u32 kNeutralLight = 128u;
    constexpr u32 kHalfAlpha = 128u;
    constexpr u32 kAbrMask = 3u;
    constexpr u32 kAbrHalfBlend = 0u;

    if (color == 0u) return {};
    const auto channel = [&](u32 shift) -> u8 {
        const u32 raw = (u32{color} >> shift) & kChannelMask;
        return static_cast<u8>(std::min(kMaxByte, (raw * kMaxByte * light) / (kChannelMask * kNeutralLight)));
    };
    const u8 r = channel(kRedShift);
    const u8 g = channel(kGreenShift);
    const u8 b = channel(kBlueShift);
    const bool stp = (color & kStpBit) != 0u;
    if (!semi || !stp) return {r, g, b, static_cast<u8>(kMaxByte)};

    const u8 peak = std::max({r, g, b});
    if ((abr & kAbrMask) == kAbrHalfBlend) return {r, g, b, static_cast<u8>(kHalfAlpha)};
    // Additive, subtractive, and quarter-additive modes treat STP+black as transparent.
    if (peak == 0u) return {};
    return {r, g, b, static_cast<u8>(kMaxByte)};
}

} // namespace bof3::assets::import
