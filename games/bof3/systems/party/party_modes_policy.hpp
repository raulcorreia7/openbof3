#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/party/field_modes.hpp>
#include <bof3/systems/party/leader_switch.hpp>

#include <array>

namespace bof3 {

// Per-world field party frame scheduling and mode handlers: leader switching,
// field menu handoff, battle gathering and personal-action updates.
struct PartyModes {
    using Offset = party_modes::Offset;
    using FrameEffects = party_modes::FrameEffects;
    using SwitchStep = party_modes::SwitchStep;
    using Camera = party_modes::Camera;
    using SwitchEffects = party_modes::SwitchEffects;
    using MenuEffects = party_modes::MenuEffects;
    using BattleGatherEffects = party_modes::BattleGatherEffects;
    using PersonalState = party_modes::PersonalState;
    using PersonalEffects = party_modes::PersonalEffects;

    static constexpr usize kOffsetCount = party_modes::kSwitchOffsetCount;
    static constexpr i32 kDefaultMaxStepHeight = 64;
    static constexpr u32 kDefaultSpinFrames = 4u;
    static constexpr u32 kDefaultSwitchCameraSpeed = 0x20u;
    static constexpr f64 kDefaultPersonalRange = 1.5;
    static constexpr std::array<Offset, kOffsetCount> kDefaultOffsets{party_modes::kDefaultSwitchOffsets};

    std::array<Offset, kOffsetCount> switch_offsets{kDefaultOffsets};
    i32 max_step_height{kDefaultMaxStepHeight};
    u32 spin_frames{kDefaultSpinFrames};
    u32 switch_camera_speed{kDefaultSwitchCameraSpeed};
    f64 personal_range{kDefaultPersonalRange};
    f64 wide_personal_range{2.0};

    void (*frame)(const FrameEffects&) = &party_modes::RunFrame;
    u32 (*camera_steps)(f64 dx, f64 dy) noexcept = &party_modes::CameraStepsDefault;
    i32 (*camera_height_delta)(i32 rise, u32 steps) noexcept = &party_modes::CameraHeightDeltaDefault;

    static bool TestSpot(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step) {
        return party_modes::TestSpot(fx, x, y, width, max_step);
    }

    static bool TestPath(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step) {
        return party_modes::TestPath(fx, x, y, width, max_step);
    }

    [[nodiscard]] bool Place(const SwitchEffects& fx, u32 member, u32 slot, u32 facing) const {
        return party_modes::PlaceMember(switch_offsets, max_step_height, fx, member, slot, facing);
    }

    void (*leader_switch)(const PartyModes&, SwitchStep, const SwitchEffects&) =
        [](const PartyModes& rules, SwitchStep step, const SwitchEffects& fx) {
            switch (step) {
            case SwitchStep::Gather:
                party_modes::GatherSwitchMembers(rules.switch_offsets, rules.max_step_height, fx);
                return;
            case SwitchStep::SpinDarken:
                party_modes::SpinDarkenMembers(rules.spin_frames, fx);
                return;
            case SwitchStep::PlaceMembers:
                party_modes::PlaceSwitchMembers(rules.switch_offsets, rules.max_step_height, rules.spin_frames,
                                                rules.switch_camera_speed, rules.camera_steps, fx);
                return;
            case SwitchStep::SpinRestore:
                party_modes::SpinRestoreMembers(fx);
                return;
            case SwitchStep::End:
                if (!fx.camera_moving()) fx.finish_switch();
                return;
            }
        };

    void (*menu_run)(u32 step, const MenuEffects&) = &party_modes::RunMenu;
    void (*battle_gather)(u32 step, const BattleGatherEffects&) = &party_modes::RunBattleGather;

    void (*personal_action)(const PartyModes&, const PersonalState&, const PersonalEffects&) =
        [](const PartyModes& rules, const PersonalState& state, const PersonalEffects& fx) {
            party_modes::RunPersonalAction(rules.personal_range, rules.wide_personal_range, state, fx);
        };

    bool (*follower_resume)(bool active) noexcept = &party_modes::CanFollowerResume;

    [[nodiscard]] bool Valid() const noexcept {
        return frame && camera_steps && camera_height_delta && leader_switch && menu_run && battle_gather &&
               personal_action && follower_resume;
    }
};

} // namespace bof3
