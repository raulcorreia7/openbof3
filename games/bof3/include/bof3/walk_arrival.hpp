#pragma once

#include <bof3/walk_step.hpp>

#include <cstdint>

namespace bof3 {

// Arrival is a separate dispatch after the final movement tick. An exit can
// change the active actor, so probes must observe the cell at the time of use.
struct WalkArrival {
    enum class Member : std::uint8_t { Leader, Follower };
    enum class Route : std::uint8_t { Stay, Gate, Script, Border, Link, Return, Forced };
    struct Approach {
        Member member;
        bool on_map, running;
        unsigned streak;
    };
    struct Landing {
        unsigned streak;
        bool regenerate, poison;
    };
    struct Probes {
        int (*gate)();
        int (*scripted)();
        void (*stage_link)();
        int (*border)();
        int (*linked)();
        int (*inside)();
        int (*forced)();
    };
    struct Travel {
        bool on_map, forced, pending;
    };

    struct Boundary {
        unsigned counter;
        bool change, arrived;
    };

    // Request the next area before its last outgoing stride. On arrival the
    // extra count returns control to the player without moving another cell.
    unsigned entry{4}, large_entry{6}, exit{3};
    Boundary (*boundary)(bool, unsigned, unsigned) noexcept = [](bool leaving, unsigned counter,
                                                                 unsigned last) noexcept {
        if (leaving) return Boundary{counter + 1, counter + 1 == last, false};
        return Boundary{counter - 1, false, counter == 1};
    };

    unsigned run_threshold{17};
    Landing (*land)(Approach, unsigned) noexcept = [](Approach step, unsigned threshold) noexcept {
        const bool follower = step.member == Member::Follower;
        if (!follower) step.streak = step.running ? step.streak + (step.streak < threshold) : 0;
        return Landing{step.streak, follower || !step.on_map, follower};
    };

    Route (*route)(bool, Probes) = [](bool on_map, Probes probe) {
        if (on_map) {
            if (probe.gate()) return Route::Gate;
            if (probe.scripted()) return Route::Script;
            // A map link can change the cell used by the regular exit checks.
            probe.stage_link();
        } else if (probe.border()) {
            return Route::Border;
        }
        if (probe.linked()) return Route::Link;
        if (!probe.inside()) return Route::Return;
        return probe.forced() ? Route::Forced : Route::Stay;
    };

    unsigned (*distance)(WalkStep::Facing) noexcept = [](WalkStep::Facing facing) noexcept {
        using enum WalkStep::Facing;
        return facing == NorthEast || facing == SouthWest ? 2u : 1u;
    };
    bool (*encounter)(Travel) noexcept = [](Travel state) noexcept {
        return !state.on_map && !state.forced && !state.pending;
    };
    bool (*continue_walk)(bool, bool, bool) noexcept = [](bool scripted, bool pending, bool held) noexcept {
        return !scripted && !pending && held;
    };
    bool (*rest)(bool, bool) noexcept = [](bool moving, bool walking) noexcept { return !moving && walking; };

    [[nodiscard]] bool valid() const noexcept {
        return boundary && land && route && distance && encounter && continue_walk && rest;
    }
};

} // namespace bof3
