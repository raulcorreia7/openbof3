#pragma once

// Retail PS1 16.16 fixed-point coordinate and 12-bit 4096-turn angle quantization policy.
// Defaults to QuantizationMode::RetailParity for 1:1 retail fidelity; ModernContinuous
// preserves unquantized floating-point values for future opt-in modes.

#include <engine/core/math.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <cmath>
#include <numbers>

namespace bof3::core {

using namespace ::core;

enum class QuantizationMode : u8 {
    RetailParity = 0,
    ModernContinuous = 1,
};

inline constexpr u32 kCoordFracBits = 16u;
inline constexpr i32 kCoordOne = 1 << kCoordFracBits;
inline constexpr f64 kCoordScale = static_cast<f64>(kCoordOne);

inline constexpr u32 kAngleTurns = 4096u;
inline constexpr u16 kAngleMask = 0x0FFFu;
inline constexpr f64 kTwoPi = 2.0 * std::numbers::pi_v<f64>;
inline constexpr f64 kFullCircleDegrees = 360.0;

// Signed 16.16 fixed-point coordinate matching PS1 BOF3 actor/camera fixed-point units.
struct Coord {
    i32 raw = 0;

    [[nodiscard]] static constexpr Coord FromRaw(i32 raw_value) noexcept { return Coord{raw_value}; }

    [[nodiscard]] static constexpr Coord FromInt(i32 whole) noexcept {
        return Coord{static_cast<i32>(static_cast<i64>(whole) << kCoordFracBits)};
    }

    [[nodiscard]] static Coord FromFloat(f32 value) noexcept {
        return Coord{static_cast<i32>(std::llround(static_cast<f64>(value) * kCoordScale))};
    }

    [[nodiscard]] constexpr f32 ToFloat() const noexcept {
        return static_cast<f32>(static_cast<f64>(raw) / kCoordScale);
    }

    [[nodiscard]] constexpr i32 FloorInt() const noexcept { return raw >> kCoordFracBits; }

    [[nodiscard]] constexpr bool operator==(const Coord&) const noexcept = default;
    [[nodiscard]] constexpr auto operator<=>(const Coord&) const noexcept = default;
};

// 12-bit [0, 4095] PS1 GTE turn angle (4096 turns = 2*pi radians = 360 degrees).
struct Angle12 {
    u16 raw = 0u;

    [[nodiscard]] static constexpr Angle12 FromRaw(i32 raw_turns) noexcept {
        return Angle12{static_cast<u16>(static_cast<u32>(raw_turns) & kAngleMask)};
    }

    [[nodiscard]] static Angle12 FromRadians(f32 radians) noexcept {
        const f64 turns = (static_cast<f64>(radians) / kTwoPi) * static_cast<f64>(kAngleTurns);
        return FromRaw(static_cast<i32>(std::llround(turns)));
    }

    [[nodiscard]] static Angle12 FromDegrees(f32 degrees) noexcept {
        const f64 turns = (static_cast<f64>(degrees) / kFullCircleDegrees) * static_cast<f64>(kAngleTurns);
        return FromRaw(static_cast<i32>(std::llround(turns)));
    }

    [[nodiscard]] constexpr f32 ToRadians() const noexcept {
        return static_cast<f32>((static_cast<f64>(raw & kAngleMask) / static_cast<f64>(kAngleTurns)) * kTwoPi);
    }

    [[nodiscard]] constexpr f32 ToDegrees() const noexcept {
        return static_cast<f32>((static_cast<f64>(raw & kAngleMask) / static_cast<f64>(kAngleTurns)) *
                                kFullCircleDegrees);
    }

    [[nodiscard]] constexpr bool operator==(const Angle12&) const noexcept = default;
};

struct PrecisionPolicy {
    QuantizationMode mode = QuantizationMode::RetailParity;

    [[nodiscard]] constexpr bool IsRetailParity() const noexcept { return mode == QuantizationMode::RetailParity; }

    [[nodiscard]] f32 QuantizeCoord(f32 value) const noexcept {
        if (!IsRetailParity()) return value;
        return Coord::FromFloat(value).ToFloat();
    }

    [[nodiscard]] Vec2 QuantizeVec2(Vec2 v) const noexcept {
        if (!IsRetailParity()) return v;
        return Vec2{QuantizeCoord(v.x), QuantizeCoord(v.y)};
    }

    [[nodiscard]] Vec3 QuantizeVec3(Vec3 v) const noexcept {
        if (!IsRetailParity()) return v;
        return Vec3{QuantizeCoord(v.x), QuantizeCoord(v.y), QuantizeCoord(v.z)};
    }

    [[nodiscard]] f32 QuantizeAngleRad(f32 radians) const noexcept {
        if (!IsRetailParity()) return radians;
        return Angle12::FromRadians(radians).ToRadians();
    }

    [[nodiscard]] f32 QuantizeAngleDeg(f32 degrees) const noexcept {
        if (!IsRetailParity()) return degrees;
        return Angle12::FromDegrees(degrees).ToDegrees();
    }
};

} // namespace bof3::core
