#include <bof3/personal_actions.hpp>

#include <cstdlib>

namespace bof3 {

FieldTurnProfile PersonalActionRules::route_profile(CharacterForm form) noexcept {
    switch (form) {
    case CharacterForm::RyuChild:
        return {FieldTurnKind::RyuChild,  kFacingRight, kFacingDown, kFacingRight, kFacingDown,
                FieldTurnFinish::EndRoute};
    case CharacterForm::NinaChild:
        return {FieldTurnKind::Turn, kFacingUp, kFacingLeft, kFacingUp, kFacingLeft, FieldTurnFinish::EndRoute};
    case CharacterForm::Garr:
    case CharacterForm::Teepo:
    case CharacterForm::NinaAdult:
        return {FieldTurnKind::Turn, kFacingRight, kFacingDown, kFacingDown, kFacingRight, FieldTurnFinish::EndRoute};
    case CharacterForm::Rei:
    case CharacterForm::Momo:
        return {FieldTurnKind::Turn, kFacingRight, kFacingDown, kFacingRight, kFacingDown, FieldTurnFinish::EndRoute};
    case CharacterForm::Peco:
        return {FieldTurnKind::Turn, kFacingRight, kFacingDown,
                kFacingRight,        kFacingDown,  FieldTurnFinish::LoopAnimation};
    case CharacterForm::RyuAdult:
        return {FieldTurnKind::RyuAdult,  kFacingRight, kFacingDown, kFacingRight, kFacingDown,
                FieldTurnFinish::EndRoute};
    case CharacterForm::Whelp:
    case CharacterForm::None:
        break;
    }
    return {};
}

PersonalActionProfile PersonalActionRules::action_profile(CharacterForm form) noexcept {
    switch (form) {
    case CharacterForm::RyuChild:
        return {PersonalActionKind::WalkInteract, 10, 5, false, false, false, false};
    case CharacterForm::RyuAdult:
        return {PersonalActionKind::WalkInteract, 20, 5, true, false, false, false};
    case CharacterForm::NinaChild:
    case CharacterForm::NinaAdult:
        return {PersonalActionKind::SpawnedActorTurn, 0, 0, false, false, false, false};
    case CharacterForm::Garr:
        return {PersonalActionKind::GarrFieldTask, 0, 0, false, false, false, false};
    case CharacterForm::Momo:
        return {PersonalActionKind::LinkSlot, 0, 0, false, false, false, false};
    case CharacterForm::Teepo:
        return {PersonalActionKind::PersonalKick, 0, 8, false, false, false, false};
    case CharacterForm::Peco:
        return {PersonalActionKind::PersonalKick, 0, 11, false, true, true, true};
    case CharacterForm::Rei:
    case CharacterForm::Whelp:
    case CharacterForm::None:
        break;
    }
    return {};
}

std::uint8_t PersonalActionRules::choose_turn_target(std::uint8_t direction, std::uint8_t back,
                                                     std::uint8_t away) noexcept {
    const int dist_back = std::abs(static_cast<int>(direction) - static_cast<int>(back));
    const int dist_away = std::abs(static_cast<int>(direction) - static_cast<int>(away));
    return dist_back > dist_away ? away : back;
}

PersonalActionRules::TurnStart PersonalActionRules::start_route_turn(CharacterForm form, std::uint8_t direction,
                                                                     std::uint8_t scenario_id, bool cedar_flag_16,
                                                                     unsigned field_party_count,
                                                                     bool area_is_shop) noexcept {
    const auto profile = route_profile(form);
    switch (profile.kind) {
    case FieldTurnKind::Clear:
        return {.clear_mode = true, .target_facing = 0, .arrival_script = 0, .timer = 0};
    case FieldTurnKind::RyuAdult:
        if (scenario_id == kScenarioMyriaStation) {
            return {.clear_mode = true, .target_facing = 0, .arrival_script = 0, .timer = 0};
        }
        return {.clear_mode = false,
                .target_facing = choose_turn_target(direction, profile.facing_back, profile.facing_away),
                .arrival_script = 0,
                .timer = kTurnTimerTicks};
    case FieldTurnKind::RyuChild: {
        if (!cedar_flag_16) {
            return {
                .clear_mode = false, .target_facing = kFacingDown, .arrival_script = 0x41, .timer = kTurnTimerTicks};
        }
        if (field_party_count == 1 && !area_is_shop) {
            const int dist_down = std::abs(static_cast<int>(direction) - static_cast<int>(kFacingDown));
            const int dist_right = std::abs(static_cast<int>(direction) - static_cast<int>(kFacingRight));
            if (dist_down > dist_right) {
                return {.clear_mode = false,
                        .target_facing = kFacingRight,
                        .arrival_script = 0x50,
                        .timer = kTurnTimerTicks};
            }
            return {
                .clear_mode = false, .target_facing = kFacingDown, .arrival_script = 0x52, .timer = kTurnTimerTicks};
        }
        return {.clear_mode = false, .target_facing = kFacingRight, .arrival_script = 0x40, .timer = kTurnTimerTicks};
    }
    case FieldTurnKind::Turn:
        return {.clear_mode = false,
                .target_facing = choose_turn_target(direction, profile.facing_back, profile.facing_away),
                .arrival_script = 0,
                .timer = kTurnTimerTicks};
    }
    return {.clear_mode = true, .target_facing = 0, .arrival_script = 0, .timer = 0};
}

PersonalActionRules::TurnStep PersonalActionRules::advance_route_turn(CharacterForm form, std::uint8_t direction,
                                                                      std::uint8_t target, std::uint8_t timer,
                                                                      std::int8_t turn_delta,
                                                                      std::uint8_t ryu_script) noexcept {
    const auto profile = route_profile(form);
    if (direction == target) {
        if (profile.kind == FieldTurnKind::RyuChild) {
            if (ryu_script == 0x50) {
                return {.action = TurnAction::BeginScript,
                        .direction = direction,
                        .timer = timer,
                        .script = 0x50,
                        .begin_code = 2,
                        .advance_step = true};
            }
            return {.action = TurnAction::SelectScript,
                    .direction = direction,
                    .timer = timer,
                    .script = ryu_script,
                    .begin_code = 0,
                    .advance_step = true};
        }
        if (direction == profile.script40_facing) {
            return {.action = TurnAction::RequestScript,
                    .direction = direction,
                    .timer = timer,
                    .script = 0x40,
                    .begin_code = 0,
                    .advance_step = true};
        }
        if (direction == profile.script41_facing) {
            return {.action = TurnAction::RequestScript,
                    .direction = direction,
                    .timer = timer,
                    .script = 0x41,
                    .begin_code = 0,
                    .advance_step = true};
        }
        return {.action = TurnAction::AdvanceOnly,
                .direction = direction,
                .timer = timer,
                .script = 0,
                .begin_code = 0,
                .advance_step = true};
    }
    const auto next_timer = static_cast<std::uint8_t>(timer - 1);
    if (next_timer == 0) {
        const auto next_dir =
            static_cast<std::uint8_t>((static_cast<int>(direction) + static_cast<int>(turn_delta)) & 7);
        return {.action = TurnAction::Rotate,
                .direction = next_dir,
                .timer = kTurnTimerTicks,
                .script = next_dir,
                .begin_code = 0,
                .advance_step = false};
    }
    return {.action = TurnAction::Wait,
            .direction = direction,
            .timer = next_timer,
            .script = 0,
            .begin_code = 0,
            .advance_step = false};
}

std::uint8_t PersonalActionRules::snap_odd_back(std::uint8_t direction) noexcept {
    return (direction & 1U) == 0U ? static_cast<std::uint8_t>((direction - 1U) & 7U) : direction;
}

std::uint8_t PersonalActionRules::facing_script_id(std::uint8_t direction, std::uint8_t base) noexcept {
    return static_cast<std::uint8_t>(((static_cast<int>(direction) - 1) / 2) + static_cast<int>(base));
}

bool PersonalActionRules::step_is_too_high(bool has_cell, int dist) noexcept {
    return has_cell && dist >= kBlockedStepHeight;
}

bool PersonalActionRules::clearance_is_blocked(bool has_cell, int dist, int actor_z, int cell_z) noexcept {
    return has_cell && dist >= kBlockedStepHeight && actor_z < cell_z;
}

bool PersonalActionRules::cell_blocks_kick(int cell) noexcept {
    return classify_kick_cell(cell) != KickCellKind::None;
}

PersonalActionRules::KickCellKind PersonalActionRules::classify_kick_cell(int cell) noexcept {
    const auto plus_10 = static_cast<std::uint8_t>(static_cast<unsigned>(cell) + 0x10U);
    if (plus_10 < 2U || (cell & 0xFF) == 0xF4) return KickCellKind::Debris;
    const auto plus_a = static_cast<std::uint8_t>(static_cast<unsigned>(cell) + 0x0AU);
    if (plus_a < 2U) return KickCellKind::BerryTree;
    return KickCellKind::None;
}

bool PersonalActionRules::kick_debris_bonus(unsigned roll) noexcept {
    return roll >= 6U;
}

PersonalActionRules::BerryOutcome PersonalActionRules::kick_berry_outcome(unsigned roll) noexcept {
    if (roll < 7U) return BerryOutcome::Berries;
    if (roll >= 12U) return BerryOutcome::Caterpillar;
    return BerryOutcome::Empty;
}

PersonalActionRules::PaletteStep PersonalActionRules::evaluate_palette_script(std::uint8_t param_value) noexcept {
    bool load_palette = false;
    std::uint8_t state = param_value;
    if (state == 1U) {
        load_palette = true;
        state = 2U;
    }
    if (state == 0U) {
        return {.load_palette = load_palette, .next_param = 0U, .action = PaletteAction::StepOnceDoneCheck};
    }
    if (state == 2U) {
        return {.load_palette = load_palette, .next_param = 2U, .action = PaletteAction::StepOnceSelectNext};
    }
    return {.load_palette = load_palette, .next_param = state, .action = PaletteAction::StepLoopWaitIdle};
}

PersonalActionRules::LinkPollAction PersonalActionRules::evaluate_link_poll(std::uint8_t option_flags, bool anim_done,
                                                                            bool slot_free) noexcept {
    if (option_flags != 0U) {
        return anim_done ? LinkPollAction::RequestFacingAndClearOption : LinkPollAction::Wait;
    }
    return (anim_done && slot_free) ? LinkPollAction::Finish : LinkPollAction::Wait;
}

PersonalActionRules::GarrPauseAction PersonalActionRules::evaluate_garr_pause(std::uint8_t timer) noexcept {
    return timer == 0U ? GarrPauseAction::Finish : GarrPauseAction::StepMovement;
}

PersonalActionRules::ReleaseAction PersonalActionRules::evaluate_release_spawned(bool anim_done,
                                                                                 std::uint8_t counter) noexcept {
    if (anim_done) return ReleaseAction::FinishAnim;
    if (counter == 1U) return ReleaseAction::TriggerSpawned;
    return ReleaseAction::Wait;
}

PersonalActionRules::SpawnParams PersonalActionRules::spawn_params(bool linked) noexcept {
    return linked ? SpawnParams{.z_offset = 0x200, .link = 1U} : SpawnParams{.z_offset = 0x100, .link = 0U};
}

} // namespace bof3
