#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <array>

namespace bof3 {

inline constexpr f32 kMaxStepRiseTiles = 0.125f;

struct TerrainStepSample {
    f32 rise_tiles = 0.0f;
    bool is_step = false;

    [[nodiscard]] constexpr bool TooHigh() const noexcept { return is_step && rise_tiles > kMaxStepRiseTiles; }

    constexpr bool operator==(const TerrainStepSample&) const noexcept = default;
};

// A continuous surface returns floor elevation even for a step query. At a seam,
// standing uses the higher floor while crossing uses the facing-dependent rise.
struct TerrainContact {
    static constexpr usize kCornerCount = 4u;
    static constexpr u32 kCornerIndexMask = 3u;
    static constexpr usize kCornerBr = 3u;

    enum class Shape : u8 { Floor, Edge, Junction };
    Shape shape{};
    std::array<f32, kCornerCount> corners{};

    [[nodiscard]] constexpr f32 Height() const noexcept {
        const auto& c = corners;
        if (shape == Shape::Junction) return std::max({c[0], c[1], c[2], c[kCornerBr]});
        const f32 sum = c[0] + c[1];
        return (shape == Shape::Floor ? sum : std::max(sum, c[2] + c[kCornerBr])) * 0.5f;
    }

    [[nodiscard]] constexpr TerrainStepSample Step(u32 facing) const noexcept {
        const auto& c = corners;
        if (shape == Shape::Floor) return {Height(), false};
        if (shape == Shape::Edge) {
            if (c[0] == c[2] && c[1] == c[kCornerBr]) return {Height(), false};
            return {Distance(c[0] + c[1], c[2] + c[kCornerBr]) * 0.5f, true};
        }
        if (c[0] == c[1] && c[0] == c[2] && c[0] == c[kCornerBr]) return {c[0], false};
        const u32 side = (facing >> 1u) & kCornerIndexMask;
        const f32 top = (facing & 1u) ? std::max(c[side], c[(side + 1u) & kCornerIndexMask]) : c[side];
        return {Distance(top, c[(side + 2u) & kCornerIndexMask]), true};
    }

private:
    static constexpr f32 Distance(f32 a, f32 b) noexcept { return a < b ? b - a : a - b; }
};

// Corner indices run TL, TR, BL, BR. At a junction the four touching
// corners are ordered clockwise starting in the north-west cell.
template <typename Corner>
[[nodiscard]] constexpr TerrainContact SampleTerrainContact(usize index, usize stride, bool half_x, bool half_y,
                                                            Corner corner) noexcept {
    using Shape = TerrainContact::Shape;
    constexpr usize kCornerBr = TerrainContact::kCornerBr;
    if (!half_x && !half_y) return {Shape::Floor, {corner(index, 1), corner(index, 2)}};
    if (half_x && half_y) {
        return {
            Shape::Junction,
            {corner(index, kCornerBr), corner(index + 1, 2), corner(index + stride + 1, 0), corner(index + stride, 1)}};
    }
    const auto next = index + (half_x ? 1 : stride);
    return {Shape::Edge,
            {corner(index, half_x ? 1 : 2), corner(index, kCornerBr), corner(next, 0), corner(next, half_x ? 2 : 1)}};
}

} // namespace bof3
