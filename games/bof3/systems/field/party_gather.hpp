#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/encounter_layout.hpp>

namespace bof3 {

// The origin and cursor survive a tick. Landing, facing and availability come
// from live actors, sampled again after each script or area change.
struct PartyGather {
    using Point = EncounterLayout::Point;
    enum class Mode : u8 { Follow, Ladder, Walk, Drop };
    enum class Action : u8 { Wait, Leader, Followers, LadderForward, LadderBack, Walk, Skip, Drop, Land };
    struct State {
        u32 count{};
        Point leader{};
        bool forward{}, skipped{}, previous_skipped{}, previous_ready{}, leader_ready{};
    };
    struct Plan {
        Action action{};
        u32 next{};
        bool complete{};
    };

    f64 follow_distance{1};
    bool active{};
    Mode mode{};
    u32 slot{};
    Point origin{};

    void begin(Mode entry, Point at) noexcept {
        active = true;
        mode = entry;
        slot = 0;
        origin = at;
    }

    void Stop() noexcept { active = false; }

    [[nodiscard]] Plan AdvanceDrop(const State& s) const noexcept;
    [[nodiscard]] Plan AdvanceFollow(const State& s) const noexcept;
    [[nodiscard]] Plan AdvanceStep(const State& s) const noexcept;
    [[nodiscard]] Plan Advance(const State& s) const noexcept;
};

} // namespace bof3
