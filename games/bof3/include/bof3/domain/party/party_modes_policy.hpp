#pragma once

#include <bof3/domain/party/field_modes.hpp>
#include <bof3/domain/party/leader_switch.hpp>
#include <bof3/types.hpp>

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

    static constexpr std::array<Offset, 16> default_offsets{party_modes::kDefaultSwitchOffsets};

    std::array<Offset, 16> switch_offsets{default_offsets};
    i32 max_step_height{64};
    u32 spin_frames{4};
    u32 switch_camera_speed{0x20};
    f64 personal_range{1.5};
    f64 wide_personal_range{2.0};

    void (*frame)(const FrameEffects&) = &party_modes::run_frame;
    u32 (*camera_steps)(f64 dx, f64 dy) noexcept = &party_modes::camera_steps_default;
    i32 (*camera_height_delta)(i32 rise, u32 steps) noexcept = &party_modes::camera_height_delta_default;

    static bool test_spot(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step) {
        return party_modes::test_spot(fx, x, y, width, max_step);
    }

    static bool test_path(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step) {
        return party_modes::test_path(fx, x, y, width, max_step);
    }

    [[nodiscard]] bool place(const SwitchEffects& fx, u32 member, u32 slot, u32 facing) const {
        return party_modes::place_member(switch_offsets, max_step_height, fx, member, slot, facing);
    }

    void (*leader_switch)(const PartyModes&, SwitchStep, const SwitchEffects&) =
        [](const PartyModes& rules, SwitchStep step, const SwitchEffects& fx) {
            switch (step) {
            case SwitchStep::Gather:
                party_modes::gather_switch_members(rules.switch_offsets, rules.max_step_height, fx);
                return;
            case SwitchStep::SpinDarken:
                party_modes::spin_darken_members(rules.spin_frames, fx);
                return;
            case SwitchStep::PlaceMembers:
                party_modes::place_switch_members(rules.switch_offsets, rules.max_step_height, rules.spin_frames,
                                                  rules.switch_camera_speed, rules.camera_steps, fx);
                return;
            case SwitchStep::SpinRestore:
                party_modes::spin_restore_members(fx);
                return;
            case SwitchStep::End:
                if (!fx.camera_moving()) fx.finish_switch();
                return;
            }
        };

    void (*menu_run)(u32 step, const MenuEffects&) = &party_modes::run_menu;
    void (*battle_gather)(u32 step, const BattleGatherEffects&) = &party_modes::run_battle_gather;

    void (*personal_action)(const PartyModes&, const PersonalState&, const PersonalEffects&) =
        [](const PartyModes& rules, const PersonalState& state, const PersonalEffects& fx) {
            party_modes::run_personal_action(rules.personal_range, rules.wide_personal_range, state, fx);
        };

    bool (*follower_resume)(bool active) noexcept = &party_modes::can_follower_resume;

    [[nodiscard]] bool valid() const noexcept {
        return frame && camera_steps && camera_height_delta && leader_switch && menu_run && battle_gather &&
               personal_action && follower_resume;
    }
};

} // namespace bof3
