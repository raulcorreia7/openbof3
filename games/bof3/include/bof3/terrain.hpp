#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace bof3 {

inline constexpr float kMaxStepRiseTiles = 0.125f;

struct TerrainStepSample {
    float rise_tiles = 0.0f;
    bool is_step = false;

    [[nodiscard]] constexpr bool too_high() const noexcept { return is_step && rise_tiles > kMaxStepRiseTiles; }

    constexpr bool operator==(const TerrainStepSample&) const noexcept = default;
};

// A continuous surface returns floor elevation even for a step query. At a seam,
// standing uses the higher floor while crossing uses the facing-dependent rise.
struct TerrainContact {
    enum class Shape : std::uint8_t { Floor, Edge, Junction };
    Shape shape{};
    std::array<float, 4> corners{};

    [[nodiscard]] constexpr float height() const noexcept {
        const auto& c = corners;
        if (shape == Shape::Junction) return std::max({c[0], c[1], c[2], c[3]});
        const float sum = c[0] + c[1];
        return (shape == Shape::Floor ? sum : std::max(sum, c[2] + c[3])) * 0.5f;
    }

    [[nodiscard]] constexpr TerrainStepSample step(unsigned facing) const noexcept {
        const auto& c = corners;
        if (shape == Shape::Floor) return {height(), false};
        if (shape == Shape::Edge) {
            if (c[0] == c[2] && c[1] == c[3]) return {height(), false};
            return {distance(c[0] + c[1], c[2] + c[3]) * 0.5f, true};
        }
        if (c[0] == c[1] && c[0] == c[2] && c[0] == c[3]) return {c[0], false};
        const unsigned side = (facing >> 1u) & 3u;
        const float top = (facing & 1u) ? std::max(c[side], c[(side + 1u) & 3u]) : c[side];
        return {distance(top, c[(side + 2u) & 3u]), true};
    }

private:
    static constexpr float distance(float a, float b) noexcept { return a < b ? b - a : a - b; }
};

// Corner indices run TL, TR, BL, BR. At a junction the four touching
// corners are ordered clockwise starting in the north-west cell.
template <typename Corner>
[[nodiscard]] constexpr TerrainContact terrain_contact(std::size_t index, std::size_t stride, bool half_x, bool half_y,
                                                       Corner corner) noexcept {
    using Shape = TerrainContact::Shape;
    if (!half_x && !half_y) return {Shape::Floor, {corner(index, 1), corner(index, 2)}};
    if (half_x && half_y) {
        return {Shape::Junction,
                {corner(index, 3), corner(index + 1, 2), corner(index + stride + 1, 0), corner(index + stride, 1)}};
    }
    const auto next = index + (half_x ? 1 : stride);
    return {Shape::Edge,
            {corner(index, half_x ? 1 : 2), corner(index, 3), corner(next, 0), corner(next, half_x ? 2 : 1)}};
}

} // namespace bof3
