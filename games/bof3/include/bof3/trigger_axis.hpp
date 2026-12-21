#pragma once

#include <bof3/types.hpp>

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

    [[nodiscard]] static constexpr AxisRange any() noexcept { return {}; }
    [[nodiscard]] static constexpr AxisRange exact(f32 v) noexcept { return {AxisTest::Exact, v, v, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange exact_or(f32 a, f32 b) noexcept {
        return {AxisTest::Exact, a, a, true, b};
    }
    [[nodiscard]] static constexpr AxisRange closed(f32 a, f32 b) noexcept {
        return {AxisTest::Closed, a, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange half_open(f32 a, f32 b) noexcept {
        return {AxisTest::HalfOpen, a, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange at_least(f32 a) noexcept { return {AxisTest::AtLeast, a, a, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange greater_than(f32 a) noexcept {
        return {AxisTest::GreaterThan, a, a, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange at_most(f32 b) noexcept { return {AxisTest::AtMost, b, b, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange less_than(f32 b) noexcept {
        return {AxisTest::LessThan, b, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange cell(u32 c) noexcept {
        return {AxisTest::CellRange, static_cast<f32>(c), static_cast<f32>(c), false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange cell_range(u32 a, u32 b) noexcept {
        return {AxisTest::CellRange, static_cast<f32>(a), static_cast<f32>(b), false, 0.0f};
    }

    [[nodiscard]] constexpr bool matches(f64 value) const noexcept {
        if (!std::isfinite(value) || value < 0.0f || value >= kFieldCoordinateLimit) return false;
        const f64 v = value;
        switch (kind) {
        case AxisTest::Any:
            return true;
        case AxisTest::Exact: {
            const auto eq = [v](f32 target) noexcept {
                const auto t = static_cast<f64>(target);
                return v >= t && v < t + kSubTileQuantum;
            };
            return eq(lo) || (has_alt && eq(alt));
        }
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
        case AxisTest::CellRange: {
            const f64 c = std::floor(v);
            return c >= static_cast<f64>(lo) && c <= static_cast<f64>(hi);
        }
        }
        return false;
    }
};

} // namespace bof3
