#pragma once

#include <bof3/domain/party/ladder_climb.hpp>
#include <bof3/domain/party/ladder_transit.hpp>
#include <bof3/types.hpp>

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

    void (*ascend)(Rules, Up, const Effects&) = &party_ladder::ascend_step;
    void (*descend)(const Rules&, Down, const Effects&) = &party_ladder::descend_step;
    ClimbInput (*follower_action)(const Rules&, FollowerGuide) noexcept = &party_ladder::follower_action_step;
    void (*grab)(Rules, const ClimbEffects&) = &party_ladder::grab_step;
    void (*mount_approach_begin)(const Rules&, const ClimbEffects&) = &party_ladder::mount_approach_begin_step;
    bool (*mount_approach)(Rules, const ClimbEffects&) = &party_ladder::mount_approach_step;
    bool (*mount_turn)(Rules, const ClimbEffects&) = &party_ladder::mount_turn_step;
    bool (*mount_turn_wait)(Rules, const ClimbEffects&) = &party_ladder::mount_turn_wait_step;
    bool (*mount_lower)(Rules, const ClimbEffects&) = &party_ladder::mount_lower_step;
    void (*dismount_begin)(Rules, const ClimbEffects&) = &party_ladder::dismount_begin_step;
    bool (*dismount_rise)(Rules, const ClimbEffects&) = &party_ladder::dismount_rise_step;
    bool (*dismount_exit_begin)(const Rules&, const ClimbEffects&) = &party_ladder::dismount_exit_begin_step;
    bool (*dismount_exit)(Rules, const ClimbEffects&) = &party_ladder::dismount_exit_step;
    void (*climb_up)(Rules, const ClimbEffects&) = &party_ladder::climb_up_step;
    void (*climb_down)(const Rules&, const ClimbEffects&) = &party_ladder::climb_down_step;
    void (*jump_off)(Rules, const ClimbEffects&) = &party_ladder::jump_off_step;

    void (*mount)(const PartyLadder&, MountPhase, const ClimbEffects&) = [](const PartyLadder& self, MountPhase phase,
                                                                            const ClimbEffects& fx) {
        switch (phase) {
        case MountPhase::ApproachBegin:
            self.mount_approach_begin(self.rules, fx);
            if (fx.leader() && fx.can_scroll()) fx.scroll_walk();
            fx.set_phase(static_cast<u32>(MountPhase::Approach));
            break;
        case MountPhase::Approach:
            if (self.mount_approach(self.rules, fx)) fx.set_phase(static_cast<u32>(MountPhase::Turn));
            break;
        case MountPhase::Turn:
            if (self.mount_turn(self.rules, fx)) fx.set_phase(static_cast<u32>(MountPhase::TurnWait));
            break;
        case MountPhase::TurnWait:
            if (self.mount_turn_wait(self.rules, fx)) fx.set_phase(static_cast<u32>(MountPhase::Lower));
            break;
        case MountPhase::Lower:
            if (self.mount_lower(self.rules, fx)) {
                fx.set_step(ClimbStep::Ladder);
                fx.set_phase(static_cast<u32>(MountPhase::ApproachBegin));
            }
            break;
        }
    };

    void (*dismount)(const PartyLadder&, DismountPhase,
                     const ClimbEffects&) = [](const PartyLadder& self, DismountPhase phase, const ClimbEffects& fx) {
        switch (phase) {
        case DismountPhase::Begin:
            self.dismount_begin(self.rules, fx);
            fx.set_phase(static_cast<u32>(DismountPhase::Rise));
            break;
        case DismountPhase::Rise:
            if (self.dismount_rise(self.rules, fx)) fx.set_phase(static_cast<u32>(DismountPhase::ExitBegin));
            break;
        case DismountPhase::ExitBegin:
            if (self.dismount_exit_begin(self.rules, fx)) {
                if (fx.leader() && fx.can_scroll()) fx.scroll_walk();
                fx.set_phase(static_cast<u32>(DismountPhase::Exit));
            }
            break;
        case DismountPhase::Exit:
            (void)self.dismount_exit(self.rules, fx);
            break;
        }
    };

    void (*climb_ladder)(const PartyLadder&, ClimbMode,
                         const ClimbEffects&) = [](const PartyLadder& self, ClimbMode mode, const ClimbEffects& fx) {
        const ClimbInput input =
            mode == ClimbMode::Leader ? fx.leader_input() : self.follower_action(self.rules, fx.follower_guide());
        switch (input) {
        case ClimbInput::Up:
            self.climb_up(self.rules, fx);
            break;
        case ClimbInput::Down:
            self.climb_down(self.rules, fx);
            break;
        case ClimbInput::JumpOff:
            self.jump_off(self.rules, fx);
            break;
        case ClimbInput::None:
            break;
        }
        if (mode == ClimbMode::Leader && fx.can_scroll()) {
            fx.scroll_advance(fx.height());
            fx.scroll_walk();
        }
    };

    void (*climb)(const PartyLadder&, ClimbMode, ClimbStep, u32, const ClimbEffects&) =
        [](const PartyLadder& self, ClimbMode mode, ClimbStep step, u32 phase, const ClimbEffects& fx) {
            switch (step) {
            case ClimbStep::Grab:
                self.grab(self.rules, fx);
                fx.set_step(ClimbStep::Ladder);
                break;
            case ClimbStep::Mount:
                if (phase <= static_cast<u32>(MountPhase::Lower)) self.mount(self, static_cast<MountPhase>(phase), fx);
                break;
            case ClimbStep::Ladder:
                self.climb_ladder(self, mode, fx);
                break;
            case ClimbStep::Dismount:
                if (phase <= static_cast<u32>(DismountPhase::Exit))
                    self.dismount(self, static_cast<DismountPhase>(phase), fx);
                break;
            }
        };

    [[nodiscard]] bool mount_valid() const noexcept {
        return grab && mount_approach_begin && mount_approach && mount_turn && mount_turn_wait && mount_lower;
    }

    [[nodiscard]] bool dismount_valid() const noexcept {
        return dismount_begin && dismount_rise && dismount_exit_begin && dismount_exit;
    }

    [[nodiscard]] bool valid() const noexcept {
        return ascend && descend && follower_action && mount_valid() && dismount_valid() && climb_up && climb_down &&
               jump_off && mount && dismount && climb_ladder && climb;
    }
};

} // namespace bof3
