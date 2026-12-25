#include <bof3/systems/party/personal_actions.hpp>
#include <bof3/assets/schema/types.hpp>

#include <cstdlib>

namespace bof3 {

namespace {

constexpr i32 kRyuChildWalkDistance = 10;
constexpr i32 kRyuAdultWalkDistance = 20;
constexpr i32 kRyuWalkFrames = 5;
constexpr i32 kTeepoKickFrames = 8;
constexpr i32 kPecoKickFrames = 11;
constexpr u8 kScriptTurnDefault = 0x40;
constexpr u8 kScriptTurnAlt = 0x41;
constexpr u8 kScriptRyuSoloRight = 0x50;
constexpr u8 kScriptRyuSoloDown = 0x52;
constexpr u8 kFacingMask = 7U;
constexpr i32 kCellLowByteMask = 0xFF;
constexpr i32 kDebrisCellId = 0xF4;
constexpr u32 kKickDebrisBonusThreshold = 6U;
constexpr u32 kBerryOutcomeLimit = 7U;
constexpr u32 kCaterpillarOutcomeThreshold = 12U;
constexpr i32 kLinkedSpawnZOffset = 0x200;
constexpr i32 kUnlinkedSpawnZOffset = 0x100;

} // namespace

FieldTurnProfile PersonalActionRules::RouteProfile(CharacterForm form) noexcept {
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

PersonalActionProfile PersonalActionRules::ActionProfile(CharacterForm form) noexcept {
    switch (form) {
    case CharacterForm::RyuChild:
        return {PersonalActionKind::WalkInteract, kRyuChildWalkDistance, kRyuWalkFrames, false, false, false, false};
    case CharacterForm::RyuAdult:
        return {PersonalActionKind::WalkInteract, kRyuAdultWalkDistance, kRyuWalkFrames, true, false, false, false};
    case CharacterForm::NinaChild:
    case CharacterForm::NinaAdult:
        return {PersonalActionKind::SpawnedActorTurn, 0, 0, false, false, false, false};
    case CharacterForm::Garr:
        return {PersonalActionKind::GarrFieldTask, 0, 0, false, false, false, false};
    case CharacterForm::Momo:
        return {PersonalActionKind::LinkSlot, 0, 0, false, false, false, false};
    case CharacterForm::Teepo:
        return {PersonalActionKind::PersonalKick, 0, kTeepoKickFrames, false, false, false, false};
    case CharacterForm::Peco:
        return {PersonalActionKind::PersonalKick, 0, kPecoKickFrames, false, true, true, true};
    case CharacterForm::Rei:
    case CharacterForm::Whelp:
    case CharacterForm::None:
        break;
    }
    return {};
}

u8 PersonalActionRules::ChooseTurnTarget(u8 direction, u8 back, u8 away) noexcept {
    const i32 dist_back = std::abs(static_cast<i32>(direction) - static_cast<i32>(back));
    const i32 dist_away = std::abs(static_cast<i32>(direction) - static_cast<i32>(away));
    return dist_back > dist_away ? away : back;
}

PersonalActionRules::TurnStart PersonalActionRules::StartRouteTurn(CharacterForm form, u8 direction, u8 scenario_id,
                                                                   bool cedar_flag_16, u32 field_party_count,
                                                                   bool area_is_shop) noexcept {
    const auto profile = RouteProfile(form);
    switch (profile.kind) {
    case FieldTurnKind::Clear:
        return {.clear_mode = true, .target_facing = 0, .arrival_script = 0, .timer = 0};
    case FieldTurnKind::RyuAdult:
        if (scenario_id == kScenarioMyriaStation) {
            return {.clear_mode = true, .target_facing = 0, .arrival_script = 0, .timer = 0};
        }
        return {.clear_mode = false,
                .target_facing = ChooseTurnTarget(direction, profile.facing_back, profile.facing_away),
                .arrival_script = 0,
                .timer = kTurnTimerTicks};
    case FieldTurnKind::RyuChild: {
        if (!cedar_flag_16) {
            return {.clear_mode = false,
                    .target_facing = kFacingDown,
                    .arrival_script = kScriptTurnAlt,
                    .timer = kTurnTimerTicks};
        }
        if (field_party_count == 1 && !area_is_shop) {
            const i32 dist_down = std::abs(static_cast<i32>(direction) - static_cast<i32>(kFacingDown));
            const i32 dist_right = std::abs(static_cast<i32>(direction) - static_cast<i32>(kFacingRight));
            if (dist_down > dist_right) {
                return {.clear_mode = false,
                        .target_facing = kFacingRight,
                        .arrival_script = kScriptRyuSoloRight,
                        .timer = kTurnTimerTicks};
            }
            return {.clear_mode = false,
                    .target_facing = kFacingDown,
                    .arrival_script = kScriptRyuSoloDown,
                    .timer = kTurnTimerTicks};
        }
        return {.clear_mode = false,
                .target_facing = kFacingRight,
                .arrival_script = kScriptTurnDefault,
                .timer = kTurnTimerTicks};
    }
    case FieldTurnKind::Turn:
        return {.clear_mode = false,
                .target_facing = ChooseTurnTarget(direction, profile.facing_back, profile.facing_away),
                .arrival_script = 0,
                .timer = kTurnTimerTicks};
    }
    return {.clear_mode = true, .target_facing = 0, .arrival_script = 0, .timer = 0};
}

PersonalActionRules::TurnStep PersonalActionRules::AdvanceRouteTurn(CharacterForm form, u8 direction, u8 target,
                                                                    u8 timer, i8 turn_delta, u8 ryu_script) noexcept {
    const auto profile = RouteProfile(form);
    if (direction == target) {
        if (profile.kind == FieldTurnKind::RyuChild) {
            if (ryu_script == kScriptRyuSoloRight) {
                return {.action = TurnAction::BeginScript,
                        .direction = direction,
                        .timer = timer,
                        .script = kScriptRyuSoloRight,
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
                    .script = kScriptTurnDefault,
                    .begin_code = 0,
                    .advance_step = true};
        }
        if (direction == profile.script41_facing) {
            return {.action = TurnAction::RequestScript,
                    .direction = direction,
                    .timer = timer,
                    .script = kScriptTurnAlt,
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
    const auto next_timer = static_cast<u8>(timer - 1);
    if (next_timer == 0) {
        const auto next_dir = static_cast<u8>((static_cast<i32>(direction) + static_cast<i32>(turn_delta)) & 7);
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

u8 PersonalActionRules::SnapOddBack(u8 direction) noexcept {
    return (direction & 1U) == 0U ? static_cast<u8>((direction - 1U) & kFacingMask) : direction;
}

u8 PersonalActionRules::FacingScriptId(u8 direction, u8 base) noexcept {
    return static_cast<u8>(((static_cast<i32>(direction) - 1) / 2) + static_cast<i32>(base));
}

bool PersonalActionRules::StepIsTooHigh(bool has_cell, i32 dist) noexcept {
    return has_cell && dist >= kBlockedStepHeight;
}

bool PersonalActionRules::ClearanceIsBlocked(bool has_cell, i32 dist, i32 actor_z, i32 cell_z) noexcept {
    return has_cell && dist >= kBlockedStepHeight && actor_z < cell_z;
}

bool PersonalActionRules::CellBlocksKick(i32 cell) noexcept {
    return ClassifyKickCell(cell) != KickCellKind::None;
}

PersonalActionRules::KickCellKind PersonalActionRules::ClassifyKickCell(i32 cell) noexcept {
    const auto plus_10 = static_cast<u8>(static_cast<u32>(cell) + 0x10U);
    if (plus_10 < 2U || (cell & kCellLowByteMask) == kDebrisCellId) return KickCellKind::Debris;
    const auto plus_a = static_cast<u8>(static_cast<u32>(cell) + 0x0AU);
    if (plus_a < 2U) return KickCellKind::BerryTree;
    return KickCellKind::None;
}

bool PersonalActionRules::KickDebrisBonus(u32 roll) noexcept {
    return roll >= kKickDebrisBonusThreshold;
}

PersonalActionRules::BerryOutcome PersonalActionRules::KickBerryOutcome(u32 roll) noexcept {
    if (roll < kBerryOutcomeLimit) return BerryOutcome::Berries;
    if (roll >= kCaterpillarOutcomeThreshold) return BerryOutcome::Caterpillar;
    return BerryOutcome::Empty;
}

PersonalActionRules::PaletteStep PersonalActionRules::EvaluatePaletteScript(u8 param_value) noexcept {
    bool load_palette = false;
    u8 state = param_value;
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

PersonalActionRules::LinkPollAction PersonalActionRules::EvaluateLinkPoll(u8 option_flags, bool anim_done,
                                                                          bool slot_free) noexcept {
    if (option_flags != 0U) {
        return anim_done ? LinkPollAction::RequestFacingAndClearOption : LinkPollAction::Wait;
    }
    return (anim_done && slot_free) ? LinkPollAction::Finish : LinkPollAction::Wait;
}

PersonalActionRules::GarrPauseAction PersonalActionRules::EvaluateGarrPause(u8 timer) noexcept {
    return timer == 0U ? GarrPauseAction::Finish : GarrPauseAction::StepMovement;
}

PersonalActionRules::ReleaseAction PersonalActionRules::EvaluateReleaseSpawned(bool anim_done, u8 counter) noexcept {
    if (anim_done) return ReleaseAction::FinishAnim;
    if (counter == 1U) return ReleaseAction::TriggerSpawned;
    return ReleaseAction::Wait;
}

PersonalActionRules::SpawnParams PersonalActionRules::MakeSpawnParams(bool linked) noexcept {
    return linked ? SpawnParams{.z_offset = kLinkedSpawnZOffset, .link = 1U}
                  : SpawnParams{.z_offset = kUnlinkedSpawnZOffset, .link = 0U};
}

} // namespace bof3
