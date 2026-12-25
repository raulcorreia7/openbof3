#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>

namespace bof3::assets::import {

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
