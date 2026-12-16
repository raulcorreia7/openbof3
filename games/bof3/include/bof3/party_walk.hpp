#pragma once

#include <bof3/field_actor.hpp>
#include <bof3/walk_step.hpp>

#include <cstdint>

namespace bof3 {

// Each probe sees the active task after the preceding provider returned.
// A script can change the input or the countdown during its own request.
struct PartyWalk {
    enum class Intent : std::uint8_t { Wait, TryStep, Turn, Release, Camera, Gather, Observe };
    using Probe = int (*)();
    struct Leader {
        int (*request)(unsigned);
        Probe turning, input;
    };
    struct Follower {
        int (*request)(unsigned);
        Probe personal_action, idle;
    };
    struct Locks {
        bool camera, gathering, busy;
    };

    Intent (*leader)(bool, Leader) = [](bool locked, Leader probe) {
        if (locked) return Intent::Wait;
        using enum FieldRoutine::Request;
        constexpr FieldRoutine::Request priority[] = {Interact, Switch, Menu, Personal, Look, Scene};
        for (auto action : priority) {
            if (probe.request(action)) return Intent::Wait;
        }
        if (probe.turning()) return Intent::Turn;
        return probe.input() ? Intent::TryStep : Intent::Release;
    };
    Intent (*follower)(Locks, Follower) = [](Locks lock, Follower probe) {
        if (lock.camera) return Intent::Camera;
        if (lock.gathering) return Intent::Gather;
        if (lock.busy || probe.request(FieldRoutine::HeavyFloor) || probe.request(FieldRoutine::MediumFloor))
            return Intent::Wait;
        if (probe.personal_action()) return Intent::Observe;
        return probe.idle() ? Intent::Wait : Intent::TryStep;
    };

    using Action = WalkStep::Action;
    // Followers stop at passages, ladders and exits and wait for the leader.
    Action (*move)(bool, Action) noexcept = [](bool follower, Action action) noexcept {
        if (follower && (action == Action::Ladder || action == Action::Passage || action == Action::Exit))
            return Action::Blocked;
        return action;
    };
    bool (*ascending)(WalkStep::Facing) noexcept = [](WalkStep::Facing facing) noexcept {
        return facing == WalkStep::Facing::North || facing == WalkStep::Facing::West;
    };

    // Expiring the marker skips the cell read for the projected destination.
    unsigned marker_steps{4};
    bool (*clear_marker)(std::int64_t remaining, Probe occupied) = [](std::int64_t remaining, Probe occupied) {
        return !remaining || occupied();
    };

    [[nodiscard]] bool valid() const noexcept { return leader && follower && move && ascending && clear_marker; }
};

} // namespace bof3
