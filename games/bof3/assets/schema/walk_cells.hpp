#pragma once

#include <bof3/assets/schema/types.hpp>

#include <span>

namespace bof3 {

enum class WalkFacing : u8 { NorthWest, North, NorthEast, East, SouthEast, South, SouthWest, West, None };
enum class WalkTerrain : u8 { Wall, Open, Exit, Step, Ladder, Passage, Jump, Climb };

// Samples have already passed the individual height and facing tests.
// A footprint combines the results without probing the terrain again.
struct WalkCells {
    enum class Kind : u8 { Floor, Blocked, Layer, Ledge, Ladder, Exit, Threshold };
    enum class Width : u8 { Single, Wide };
    enum class Turn : u8 { Keep, Stop, SnapHorizontal, SnapVertical, Clockwise };
    enum Exit : u8 { Edge = 0, Door = 1, Passage = 2, LadderEntry = 3, Warp = 14, Return = 15 };

    struct Cell {
        Kind kind{};
        u32 variant{};
        constexpr bool operator==(const Cell&) const noexcept = default;
    };
    using Footprint = std::span<const Cell>;

    enum class Surface : u8 { Floor, Hazard, Obstacle, Gate, Examine, Layer, Ledge, Exit };
    enum class Check : u8 { None, Step, Drop };
    enum class Result : u8 { Reject, Open, Keep, Layer, Ladder, Door };
    struct Sample {
        Surface surface{};
        u32 variant{};
        Cell approach{};
        WalkFacing facing{};
        bool follower{}, world_map{}, gate_open{};
    };
    struct Plan {
        Result result{};
        Check check{};
    };

    static constexpr u32 kSharedLadderSelector = 8u;
    static constexpr usize kWideExitMaxCells = 3u;

    // Six ladder selectors specify an exact heading. The shared approach
    // accepts both positive axes.
    [[nodiscard]] static constexpr bool AcceptsLadder(u32 selector, WalkFacing facing) noexcept {
        using Facing = WalkFacing;
        if (selector <= static_cast<u32>(Facing::South)) return selector == static_cast<u32>(facing);
        return selector == kSharedLadderSelector && (facing == Facing::East || facing == Facing::South);
    }

    [[nodiscard]] static constexpr bool DifferentLayers(Cell a, Cell b) noexcept {
        return a.kind == Kind::Layer && b.kind == Kind::Layer && a.variant != b.variant;
    }

    [[nodiscard]] static constexpr Plan SampleExit(const Sample& input) noexcept {
        if (input.approach.kind == Kind::Threshold) {
            if (input.world_map && (input.variant == Edge || input.variant == Warp)) return {Result::Open};
            if (input.variant == Return) return {Result::Door};
            return {input.follower ? Result::Reject : Result::Keep};
        }
        if (input.variant == Passage || input.variant == LadderEntry) return {Result::Reject};
        return {Result::Open, Check::Step};
    }

    // Decide which height reads are required before sampling. The provider
    // updates the current step flag even when the path is already blocked.
    [[nodiscard]] static constexpr Plan ComputePlan(const Sample& input) noexcept {
        const auto from = input.approach;
        switch (input.surface) {
        case Surface::Hazard:
            if (input.follower) return {Result::Reject};
            [[fallthrough]];
        case Surface::Floor:
            if (from.kind == Kind::Ladder && AcceptsLadder(from.variant, input.facing)) return {Result::Ladder};
            return {Result::Keep, Check::Step};
        case Surface::Gate:
            return {input.gate_open ? Result::Open : Result::Reject};
        case Surface::Examine:
            return {Result::Open, Check::Step};
        case Surface::Ledge:
            return {Result::Open, from.kind == Kind::Ledge ? Check::Drop : Check::Step};
        case Surface::Layer:
            if (from.kind == Kind::Layer && (input.variant & 1u) != (from.variant & 1u))
                return {Result::Reject, Check::Step};
            return {Result::Layer, Check::Step};
        case Surface::Exit:
            return SampleExit(input);
        default:
            return {Result::Reject};
        }
    }

    decltype(&ComputePlan) sample{ComputePlan};

    [[nodiscard]] static constexpr Cell SingleExit(Footprint row, bool straight) noexcept {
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

    [[nodiscard]] static constexpr Cell WideExit(Footprint row, bool straight) noexcept {
        if (row.size() != 2 && row.size() != kWideExitMaxCells) return {Kind::Blocked};
        const auto center = row[1];
        if (center.kind != Kind::Exit || center.variant == Edge || (center.variant == Passage && !straight) ||
            (center.variant == LadderEntry && row.size() != 2))
            return {Kind::Blocked};
        for (auto cell : row) {
            // Doorway edges can complete the outer samples of a three-cell entrance.
            if (row.size() == kWideExitMaxCells && center.variant == Door && cell == Cell{Kind::Exit, Edge}) continue;
            if (cell != center) return {Kind::Blocked};
        }
        return center;
    }

    [[nodiscard]] static constexpr Cell Classify(Footprint row, Width width, bool straight) noexcept {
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
                split |= DifferentLayers(layer, cell);
                layer = cell;
            }
        }
        if (ladder) return {Kind::Ladder};
        if (exit) {
            const auto result = width == Width::Wide ? WideExit(row, straight) : SingleExit(row, straight);
            if (result.kind != Kind::Floor) return result;
        }
        return {split ? Kind::Layer : Kind::Floor};
    }

    decltype(&Classify) evaluate{Classify};
    WalkTerrain (*action)(u32) noexcept = [](u32 variant) noexcept {
        using Terrain = WalkTerrain;
        if (variant == Door || variant == Return) return Terrain::Exit;
        return variant == Passage ? Terrain::Passage : Terrain::Ladder;
    };
    Turn (*resolve)(bool, bool, bool) noexcept = [](bool blocked, bool horizontal, bool vertical) noexcept {
        if (!blocked) return Turn::Keep;
        if (horizontal && vertical) return Turn::Stop;
        if (horizontal) return Turn::SnapHorizontal;
        return vertical ? Turn::SnapVertical : Turn::Clockwise;
    };
    bool (*blocked)(Kind) noexcept = [](Kind kind) noexcept {
        return kind == Kind::Blocked || kind == Kind::Layer || kind == Kind::Ladder || kind == Kind::Exit;
    };
    [[nodiscard]] bool Valid() const noexcept { return sample && evaluate && action && resolve && blocked; }
};

} // namespace bof3
