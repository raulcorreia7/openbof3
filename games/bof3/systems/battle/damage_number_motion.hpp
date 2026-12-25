#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3::damage_numbers {

inline constexpr i32 kFixedOne = 0x10000;
inline constexpr i32 kRiseStep = 4 * kFixedOne;
inline constexpr i32 kBounceVelocityX = 0x8000;
inline constexpr i32 kBounceVelocityY = static_cast<i32>(0xFFFA0000u);
inline constexpr i32 kBounceGravity = 0x14000;
inline constexpr u8 kStartCount = 8;
inline constexpr u8 kHoldCount = 4;
inline constexpr u8 kBounceHoldCount = 10;
inline constexpr u8 kMaxRiseDigits = 2;
inline constexpr i32 kDigitDivisor = 0x64;
inline constexpr i16 kStartOffsetY = 9;
inline constexpr i16 kNumberXShift = 12;
inline constexpr u32 kCoordIntShift = 16u;
inline constexpr i32 kByteMask = 0xFF;
inline constexpr i32 kDecimalRadix = 10;

[[nodiscard]] constexpr i16 Wrap16(i32 value) noexcept {
    return static_cast<i16>(static_cast<u16>(static_cast<u32>(value)));
}

[[nodiscard]] constexpr i32 Add32(i32 left, i32 right) noexcept {
    return static_cast<i32>(static_cast<u32>(left) + static_cast<u32>(right));
}

// COORD_INT reads the signed high half of a 16.16 fixed coordinate.
[[nodiscard]] constexpr i16 CoordInt(i32 fixed) noexcept {
    return static_cast<i16>(static_cast<u16>(static_cast<u32>(fixed) >> kCoordIntShift));
}

struct StartInput {
    u16 screen_x{};
    u16 screen_y{};
    i8 panel_offset_x{};
    i8 panel_offset_y{};
    bool lower_by_nine{};
    i32 target_index{};
    u8 mode{};
};

struct StartResult {
    i16 x{};
    i16 y{};
    u8 timer{};
    u8 count{};
    u8 depth{};
    u8 mode{};
};

struct HoldInput {
    u8 count{};
    u8 mode{};
};

struct HoldResult {
    u8 count{};
    u8 mode{};
    bool advance{};
};

struct RiseInput {
    i32 pos_y{};
    i16 pos_x_int{};
    u8 count{};
    u8 mode{};
};

struct RiseResult {
    i32 pos_y{};
    i32 vars0{};
    i32 vars1{};
    i32 anchor_y{};
    i32 anchor_x{};
    u8 count{};
    u8 mode{};
    bool advance{};
};

struct BounceInput {
    i32 pos_x{};
    i32 pos_y{};
    i32 anchor_x{};
    i32 anchor_y{};
    i32 vx{};
    i32 vy{};
    u8 mode{};
};

struct BounceResult {
    i32 pos_x{};
    i32 pos_y{};
    i32 vy{};
    u8 count{};
    u8 mode{};
    bool advance{};
};

struct EndInput {
    u8 count{};
};

struct EndResult {
    u8 count{};
    bool finish{};
};

[[nodiscard]] constexpr StartResult StartDefault(const StartInput& in) noexcept {
    const i16 x = Wrap16(static_cast<i32>(in.screen_x) + in.panel_offset_x);
    i16 y = Wrap16(static_cast<i16>(in.screen_y) + in.panel_offset_y);
    if (in.lower_by_nine) y = Wrap16(static_cast<i32>(y) - kStartOffsetY);

    // Drop a decimal place per pass until the value still fits the divisor.
    u8 digits = kMaxRiseDigits;
    i32 divisor = kDigitDivisor;
    while (digits != 0u) {
        if ((in.target_index / (divisor & kByteMask)) > 0) break;
        divisor = (divisor & kByteMask) / kDecimalRadix;
        --digits;
    }

    return {.x = x, .y = y, .timer = digits, .count = kStartCount, .depth = 0, .mode = static_cast<u8>(in.mode + 1u)};
}

[[nodiscard]] constexpr HoldResult HoldDefault(const HoldInput& in) noexcept {
    const bool advance = in.count == 0u;
    return {
        .count = advance ? kHoldCount : static_cast<u8>(in.count - 1u),
        .mode = advance ? static_cast<u8>(in.mode + 1u) : in.mode,
        .advance = advance,
    };
}

[[nodiscard]] constexpr RiseResult RiseDefault(const RiseInput& in) noexcept {
    RiseResult result{};
    result.pos_y = Add32(in.pos_y, kRiseStep);
    result.count = static_cast<u8>(in.count - 1u);
    result.advance = in.count == 0u;
    result.mode = result.advance ? static_cast<u8>(in.mode + 1u) : in.mode;
    if (result.advance) {
        result.vars0 = kBounceVelocityX;
        result.vars1 = kBounceVelocityY;
        result.anchor_y = CoordInt(result.pos_y);
        result.anchor_x = in.pos_x_int;
    }
    return result;
}

[[nodiscard]] constexpr BounceResult BounceDefault(const BounceInput& in) noexcept {
    BounceResult result{.pos_x = in.pos_x, .pos_y = in.pos_y, .vy = in.vy, .mode = in.mode};
    if ((CoordInt(in.pos_y) >= in.anchor_y) && (in.anchor_x != CoordInt(in.pos_x))) {
        result.count = kBounceHoldCount;
        result.mode = static_cast<u8>(in.mode + 1u);
        result.advance = true;
    } else {
        result.pos_x = Add32(in.pos_x, in.vx);
        result.pos_y = Add32(in.pos_y, in.vy);
        result.vy = Add32(in.vy, kBounceGravity);
    }
    return result;
}

[[nodiscard]] constexpr EndResult EndDefault(const EndInput& in) noexcept {
    return {static_cast<u8>(in.count - 1u), in.count == 0u};
}

} // namespace bof3::damage_numbers
