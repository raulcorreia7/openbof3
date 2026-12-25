#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/party/ladder_climb.hpp>
#include <bof3/systems/party/ladder_transit.hpp>

namespace bof3 {

// Owns both inter-area ladder transit (Up/Down) and in-area ladder climbing
// (leader and follower grab, mount, climb, dismount, and jump-off).
// Area scripts may place actors directly into an entry or climb phase, and a
// callback can change the active actor, including its current step.
struct PartyLadder {
    using Facing = party_ladder::Facing;
    using Up = party_ladder::Up;
    using Down = party_ladder::Down;
    using ClimbStep = party_ladder::ClimbStep;
    using MountPhase = party_ladder::MountPhase;
    using DismountPhase = party_ladder::DismountPhase;
    using ClimbInput = party_ladder::ClimbInput;
    using ClimbMode = party_ladder::ClimbMode;
    using Rules = party_ladder::Rules;
    using FollowerGuide = party_ladder::FollowerGuide;
    using Effects = party_ladder::TransitEffects;
    using ClimbEffects = party_ladder::ClimbEffects;

    Rules rules{};

    void (*ascend)(Rules, Up, const Effects&) = &party_ladder::AscendStep;
    void (*descend)(const Rules&, Down, const Effects&) = &party_ladder::DescendStep;
    ClimbInput (*follower_action)(const Rules&, FollowerGuide) noexcept = &party_ladder::FollowerActionStep;
    void (*grab)(Rules, const ClimbEffects&) = &party_ladder::GrabStep;
    void (*mount_approach_begin)(const Rules&, const ClimbEffects&) = &party_ladder::MountApproachBeginStep;
    bool (*mount_approach)(Rules, const ClimbEffects&) = &party_ladder::MountApproachStep;
    bool (*mount_turn)(Rules, const ClimbEffects&) = &party_ladder::MountTurnStep;
    bool (*mount_turn_wait)(Rules, const ClimbEffects&) = &party_ladder::MountTurnWaitStep;
    bool (*mount_lower)(Rules, const ClimbEffects&) = &party_ladder::MountLowerStep;
    void (*dismount_begin)(Rules, const ClimbEffects&) = &party_ladder::DismountBeginStep;
    bool (*dismount_rise)(Rules, const ClimbEffects&) = &party_ladder::DismountRiseStep;
    bool (*dismount_exit_begin)(const Rules&, const ClimbEffects&) = &party_ladder::DismountExitBeginStep;
    bool (*dismount_exit)(Rules, const ClimbEffects&) = &party_ladder::DismountExitStep;
    void (*climb_up)(Rules, const ClimbEffects&) = &party_ladder::ClimbUpStep;
    void (*climb_down)(const Rules&, const ClimbEffects&) = &party_ladder::ClimbDownStep;
    void (*jump_off)(Rules, const ClimbEffects&) = &party_ladder::JumpOffStep;

    static void DefaultMount(const PartyLadder& self, MountPhase phase, const ClimbEffects& fx);
    static void DefaultDismount(const PartyLadder& self, DismountPhase phase, const ClimbEffects& fx);
    static void DefaultClimbLadder(const PartyLadder& self, ClimbMode mode, const ClimbEffects& fx);
    static void DefaultClimb(const PartyLadder& self, ClimbMode mode, ClimbStep step, u32 phase,
                             const ClimbEffects& fx);

    void (*mount)(const PartyLadder&, MountPhase, const ClimbEffects&) = &DefaultMount;
    void (*dismount)(const PartyLadder&, DismountPhase, const ClimbEffects&) = &DefaultDismount;
    void (*climb_ladder)(const PartyLadder&, ClimbMode, const ClimbEffects&) = &DefaultClimbLadder;
    void (*climb)(const PartyLadder&, ClimbMode, ClimbStep, u32, const ClimbEffects&) = &DefaultClimb;

    [[nodiscard]] bool MountValid() const noexcept {
        return grab && mount_approach_begin && mount_approach && mount_turn && mount_turn_wait && mount_lower;
    }

    [[nodiscard]] bool DismountValid() const noexcept {
        return dismount_begin && dismount_rise && dismount_exit_begin && dismount_exit;
    }

    [[nodiscard]] bool Valid() const noexcept {
        return ascend && descend && follower_action && MountValid() && DismountValid() && climb_up && climb_down &&
               jump_off && mount && dismount && climb_ladder && climb;
    }
};

} // namespace bof3
