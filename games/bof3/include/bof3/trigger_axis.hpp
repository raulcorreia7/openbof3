#pragma once

#include <cmath>
#include <cstdint>

namespace bof3 {

inline constexpr float kFieldCoordinateLimit = 32768.0f;
inline constexpr double kSubTileQuantum = 1.0 / 65536.0;

enum class AxisTest : std::uint8_t {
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
    float lo = 0.0f;
    float hi = 0.0f;
    bool has_alt = false;
    float alt = 0.0f;

    [[nodiscard]] static constexpr AxisRange any() noexcept { return {}; }
    [[nodiscard]] static constexpr AxisRange exact(float v) noexcept { return {AxisTest::Exact, v, v, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange exact_or(float a, float b) noexcept {
        return {AxisTest::Exact, a, a, true, b};
    }
    [[nodiscard]] static constexpr AxisRange closed(float a, float b) noexcept {
        return {AxisTest::Closed, a, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange half_open(float a, float b) noexcept {
        return {AxisTest::HalfOpen, a, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange at_least(float a) noexcept {
        return {AxisTest::AtLeast, a, a, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange greater_than(float a) noexcept {
        return {AxisTest::GreaterThan, a, a, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange at_most(float b) noexcept { return {AxisTest::AtMost, b, b, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange less_than(float b) noexcept {
        return {AxisTest::LessThan, b, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange cell(std::uint32_t c) noexcept {
        return {AxisTest::CellRange, static_cast<float>(c), static_cast<float>(c), false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange cell_range(std::uint32_t a, std::uint32_t b) noexcept {
        return {AxisTest::CellRange, static_cast<float>(a), static_cast<float>(b), false, 0.0f};
    }

    [[nodiscard]] constexpr bool matches(double value) const noexcept {
        if (!std::isfinite(value) || value < 0.0f || value >= kFieldCoordinateLimit) return false;
        const double v = value;
        switch (kind) {
        case AxisTest::Any:
            return true;
        case AxisTest::Exact: {
            const auto eq = [v](float target) noexcept {
                const auto t = static_cast<double>(target);
                return v >= t && v < t + kSubTileQuantum;
            };
            return eq(lo) || (has_alt && eq(alt));
        }
        case AxisTest::Closed:
            return v >= static_cast<double>(lo) && v < static_cast<double>(hi) + kSubTileQuantum;
        case AxisTest::HalfOpen:
            return v >= static_cast<double>(lo) && v < static_cast<double>(hi);
        case AxisTest::AtLeast:
            return v >= static_cast<double>(lo);
        case AxisTest::GreaterThan:
            return v >= static_cast<double>(lo) + kSubTileQuantum;
        case AxisTest::AtMost:
            return v < static_cast<double>(hi) + kSubTileQuantum;
        case AxisTest::LessThan:
            return v < static_cast<double>(hi);
        case AxisTest::CellRange: {
            const double c = std::floor(v);
            return c >= static_cast<double>(lo) && c <= static_cast<double>(hi);
        }
        }
        return false;
    }
};

} // namespace bof3
