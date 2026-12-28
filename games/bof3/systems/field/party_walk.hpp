#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/actor.hpp>
#include <bof3/systems/field/walk_step.hpp>

namespace bof3 {

// Each probe sees the active task after the preceding provider returned.
// A script can change the input or the countdown during its own request.
struct PartyWalk {
    enum class Intent : u8 { Wait, TryStep, Turn, Release, Camera, Gather, Observe };
    using Probe = i32 (*)();
    struct Leader {
        void* ctx = nullptr;
        i32 (*request)(void* ctx, u32);
        i32 (*turning)(void* ctx);
        i32 (*input)(void* ctx);
    };
    struct Follower {
        i32 (*request)(u32);
        Probe personal_action, idle;
    };
    struct Locks {
        bool camera, gathering, busy;
    };

    Intent (*leader)(bool, Leader) = [](bool locked, Leader probe) {
        if (locked) return Intent::Wait;
        using enum FieldRoutine::Request;
        constexpr FieldRoutine::Request kPriority[] = {Interact, Switch, Menu, Personal, Look, Scene};
        for (auto action : kPriority) {
            if (probe.request(probe.ctx, action)) return Intent::Wait;
        }
        if (probe.turning(probe.ctx)) return Intent::Turn;
        return probe.input(probe.ctx) ? Intent::TryStep : Intent::Release;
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

    static constexpr u32 kDefaultMarkerSteps = 4u;
    // Expiring the marker skips the cell read for the projected destination.
    u32 marker_steps{kDefaultMarkerSteps};
    bool (*clear_marker)(i64 remaining, Probe occupied) = [](i64 remaining, Probe occupied) {
        return !remaining || occupied();
    };

    [[nodiscard]] bool Valid() const noexcept { return leader && follower && move && ascending && clear_marker; }
};

} // namespace bof3
