#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cmath>

namespace bof3 {

inline constexpr f32 kFieldCoordinateLimit = 32768.0f;
inline constexpr f64 kSubTileQuantum = 1.0 / 65536.0;

enum class AxisTest : u8 {
    Any = 0,
    Exact,
    Closed,
    HalfOpen,
    AtLeast,
    GreaterThan,
    AtMost,
    LessThan,
    CellRange,
};

struct AxisRange {
    AxisTest kind = AxisTest::Any;
    f32 lo = 0.0f;
    f32 hi = 0.0f;
    bool has_alt = false;
    f32 alt = 0.0f;

    [[nodiscard]] static constexpr AxisRange Any() noexcept { return {}; }
    [[nodiscard]] static constexpr AxisRange Exact(f32 v) noexcept { return {AxisTest::Exact, v, v, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange ExactOr(f32 a, f32 b) noexcept { return {AxisTest::Exact, a, a, true, b}; }
    [[nodiscard]] static constexpr AxisRange Closed(f32 a, f32 b) noexcept {
        return {AxisTest::Closed, a, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange HalfOpen(f32 a, f32 b) noexcept {
        return {AxisTest::HalfOpen, a, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange AtLeast(f32 a) noexcept { return {AxisTest::AtLeast, a, a, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange GreaterThan(f32 a) noexcept {
        return {AxisTest::GreaterThan, a, a, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange AtMost(f32 b) noexcept { return {AxisTest::AtMost, b, b, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange LessThan(f32 b) noexcept {
        return {AxisTest::LessThan, b, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange Cell(u32 c) noexcept {
        return {AxisTest::CellRange, static_cast<f32>(c), static_cast<f32>(c), false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange CellRange(u32 a, u32 b) noexcept {
        return {AxisTest::CellRange, static_cast<f32>(a), static_cast<f32>(b), false, 0.0f};
    }

    [[nodiscard]] constexpr bool MatchesExact(f64 v) const noexcept {
        const auto eq = [v](f32 target) noexcept {
            const auto t = static_cast<f64>(target);
            return v >= t && v < t + kSubTileQuantum;
        };
        return eq(lo) || (has_alt && eq(alt));
    }

    [[nodiscard]] constexpr bool MatchesBound(f64 v) const noexcept {
        switch (kind) {
        case AxisTest::Closed:
            return v >= static_cast<f64>(lo) && v < static_cast<f64>(hi) + kSubTileQuantum;
        case AxisTest::HalfOpen:
            return v >= static_cast<f64>(lo) && v < static_cast<f64>(hi);
        case AxisTest::AtLeast:
            return v >= static_cast<f64>(lo);
        case AxisTest::GreaterThan:
            return v >= static_cast<f64>(lo) + kSubTileQuantum;
        case AxisTest::AtMost:
            return v < static_cast<f64>(hi) + kSubTileQuantum;
        case AxisTest::LessThan:
            return v < static_cast<f64>(hi);
        default:
            return false;
        }
    }

    [[nodiscard]] constexpr bool Matches(f64 value) const noexcept {
        if (!std::isfinite(value) || value < 0.0f || value >= kFieldCoordinateLimit) return false;
        const f64 v = value;
        switch (kind) {
        case AxisTest::Any:
            return true;
        case AxisTest::Exact:
            return MatchesExact(v);
        case AxisTest::CellRange: {
            const f64 c = std::floor(v);
            return c >= static_cast<f64>(lo) && c <= static_cast<f64>(hi);
        }
        default:
            return MatchesBound(v);
        }
    }
};

} // namespace bof3
