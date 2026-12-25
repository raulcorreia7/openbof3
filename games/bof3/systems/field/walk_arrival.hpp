#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/walk_step.hpp>

namespace bof3 {

// Arrival is a separate dispatch after the final movement tick. An exit can
// change the active actor, so probes must observe the cell at the time of use.
struct WalkArrival {
    enum class Member : u8 { Leader, Follower };
    enum class Route : u8 { Stay, Gate, Script, Border, Link, Return, Forced };
    struct Approach {
        Member member{};
        bool on_map{}, running{};
        u32 streak{};
    };
    struct Landing {
        u32 streak{};
        bool regenerate{}, poison{};
    };
    struct Probes {
        i32 (*gate)();
        i32 (*scripted)();
        void (*stage_link)();
        i32 (*border)();
        i32 (*linked)();
        i32 (*inside)();
        i32 (*forced)();
    };
    struct Travel {
        bool on_map, forced, pending;
    };

    struct Boundary {
        u32 counter{};
        bool change{}, arrived{};
    };

    static constexpr u32 kDefaultEntryTicks = 4u;
    static constexpr u32 kDefaultLargeEntryTicks = 6u;
    static constexpr u32 kDefaultExitTicks = 3u;
    static constexpr u32 kDefaultRunThreshold = 17u;

    // Request the next area before its last outgoing stride. On arrival the
    // extra count returns control to the player without moving another cell.
    u32 entry{kDefaultEntryTicks}, large_entry{kDefaultLargeEntryTicks}, exit{kDefaultExitTicks};
    Boundary (*boundary)(bool, u32, u32) noexcept = [](bool leaving, u32 counter, u32 last) noexcept {
        if (leaving) return Boundary{counter + 1, counter + 1 == last, false};
        return Boundary{counter - 1, false, counter == 1};
    };

    u32 run_threshold{kDefaultRunThreshold};
    Landing (*land)(Approach, u32) noexcept = [](Approach step, u32 threshold) noexcept {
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

    u32 (*distance)(WalkStep::Facing) noexcept = [](WalkStep::Facing facing) noexcept {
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

    [[nodiscard]] bool Valid() const noexcept {
        return boundary && land && route && distance && encounter && continue_walk && rest;
    }
};

} // namespace bof3
