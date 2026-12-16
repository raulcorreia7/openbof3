#pragma once

#include <bof3/walk_step.hpp>

#include <cstdint>
#include <span>

namespace bof3 {

// Samples have already passed the individual height and facing tests.
// A footprint combines the results without probing the terrain again.
struct WalkCells {
    enum class Kind : std::uint8_t { Floor, Blocked, Layer, Ledge, Ladder, Exit };
    enum class Width : std::uint8_t { Single, Wide };
    enum class Turn : std::uint8_t { Keep, Stop, SnapHorizontal, SnapVertical, Clockwise };
    enum Exit : std::uint8_t { Edge = 0, Door = 1, Passage = 2, LadderEntry = 3, Return = 15 };

    struct Cell {
        Kind kind;
        unsigned variant{};
        constexpr bool operator==(const Cell&) const noexcept = default;
    };
    using Footprint = std::span<const Cell>;

    [[nodiscard]] static constexpr Cell single_exit(Footprint row, bool straight) noexcept {
        if (row.size() == 2) {
            if (row[0].kind != Kind::Exit || row[1].kind != Kind::Exit) return {Kind::Blocked};
            if (row[0] == row[1]) {
                if (row[0].variant == LadderEntry) return row[0];
                if (row[0].variant == Passage) return straight ? row[0] : Cell{Kind::Blocked};
            }
            return {Kind::Exit, Door};
        }
        for (auto cell : row) {
            if (cell.kind != Kind::Exit) continue;
            if (cell.variant == Edge || cell.variant == LadderEntry || (cell.variant == Passage && !straight))
                return {Kind::Blocked};
        }
        return row.size() == 1 ? row.front() : Cell{Kind::Floor};
    }

    [[nodiscard]] static constexpr Cell wide_exit(Footprint row, bool straight) noexcept {
        if (row.size() != 2 && row.size() != 3) return {Kind::Blocked};
        const auto center = row[1];
        if (center.kind != Kind::Exit || center.variant == Edge || (center.variant == Passage && !straight) ||
            (center.variant == LadderEntry && row.size() != 2))
            return {Kind::Blocked};
        for (auto cell : row) {
            // Doorway edges can complete the outer samples of a three-cell entrance.
            if (row.size() == 3 && center.variant == Door && cell == Cell{Kind::Exit, Edge}) continue;
            if (cell != center) return {Kind::Blocked};
        }
        return center;
    }

    [[nodiscard]] static constexpr Cell classify(Footprint row, Width width, bool straight) noexcept {
        if (row.size() == 2 && row[0].kind == Kind::Ledge && row[1].kind == Kind::Ledge) return {Kind::Ledge};
        bool ladder = true;
        bool exit = false;
        bool split = false;
        Cell layer{Kind::Floor};
        for (auto cell : row) {
            if (cell.kind == Kind::Blocked || cell.kind == Kind::Ledge) return {Kind::Blocked};
            ladder &= cell.kind == Kind::Ladder;
            exit |= cell.kind == Kind::Exit;
            if (cell.kind == Kind::Layer) {
                // Preserve distinct sublayers here, even when both share the same odd/even layer flag.
                split |= layer.kind == Kind::Layer && layer != cell;
                layer = cell;
            }
        }
        if (ladder) return {Kind::Ladder};
        if (exit) {
            const auto result = width == Width::Wide ? wide_exit(row, straight) : single_exit(row, straight);
            if (result.kind != Kind::Floor) return result;
        }
        return {split ? Kind::Layer : Kind::Floor};
    }

    decltype(&classify) evaluate{classify};
    WalkStep::Terrain (*action)(unsigned) noexcept = [](unsigned variant) noexcept {
        using Terrain = WalkStep::Terrain;
        if (variant == Door || variant == Return) return Terrain::Exit;
        return variant == Passage ? Terrain::Passage : Terrain::Ladder;
    };
    Turn (*resolve)(bool, bool, bool) noexcept = [](bool blocked, bool horizontal, bool vertical) noexcept {
        if (!blocked) return Turn::Keep;
        if (horizontal && vertical) return Turn::Stop;
        if (horizontal) return Turn::SnapHorizontal;
        return vertical ? Turn::SnapVertical : Turn::Clockwise;
    };
    [[nodiscard]] bool valid() const noexcept { return evaluate && action && resolve; }
};

} // namespace bof3
