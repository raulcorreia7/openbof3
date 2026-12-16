#pragma once

#include <bof3/combat_bindings.hpp>

#include "session_battle.h"

namespace bof3::transition {

inline EncounterChanges dispatch_battle(const CombatBindings& controls, EncounterEvent input) {
    using Battle = ScriptedBattle;
    using Pair = Battle::Pair;
    using Phase = Battle::Phase;
    using Moment = Battle::Moment;
    static_assert(static_cast<int>(Moment::Begin) == ENCOUNTER_BEGIN &&
                  static_cast<int>(Moment::Reset) == WHELP_RESET &&
                  static_cast<int>(Moment::BeforeSwap) == WHELP_BEFORE_SWAP &&
                  static_cast<int>(Moment::AfterSwap) == WHELP_AFTER_SWAP &&
                  static_cast<int>(Moment::Action) == WHELP_ACTION && static_cast<int>(Moment::Tick) == WHELP_TICK &&
                  static_cast<int>(Moment::TurnEnd) == WHELP_TURN_END && static_cast<int>(Moment::End) == WHELP_END);
    static_assert(static_cast<int>(Pair::GaryMogu) == WHELP_GARY_MOGU &&
                  static_cast<int>(Pair::MinerEngineer) == WHELP_MINER_ENGINEER &&
                  static_cast<int>(Pair::EngineerForeman) == WHELP_ENGINEER_FOREMAN &&
                  static_cast<int>(Pair::MinerForeman) == WHELP_MINER_FOREMAN &&
                  static_cast<int>(Pair::WorkerOperator) == WHELP_WORKER_OPERATOR);
    auto& battle = *controls.battle;
    Battle::Event event{.moment = static_cast<Battle::Moment>(input.moment),
                        .pair = static_cast<Pair>(input.pair),
                        .encounter = input.encounter,
                        .options = input.options,
                        .reprisal = input.reprisal != 0,
                        .targets_leader = input.targets_leader != 0,
                        .armed = input.armed != 0,
                        .leader_breath = input.leader_breath != 0,
                        .knocked_out = input.knocked_out != 0,
                        .defeat = input.defeat != 0,
                        .current = {input.step, input.sub_step},
                        .countdown = input.countdown};
    if (!controls.advance_battle(battle, event)) return {};
    return {battle.encounter,
            battle.options,
            battle.surprise,
            battle.phase == Phase::Dragon,
            battle.phase == Phase::Armed,
            battle.phase == Phase::Casting,
            battle.phase == Phase::Breath,
            battle.phase == Phase::Fallen,
            battle.phase == Phase::Defeated,
            battle.restore_scene_party,
            battle.scene_order,
            battle.rules.charred_hp,
            battle.resume.step,
            battle.resume.sub_step,
            battle.phase == Phase::Captured,
            battle.phase == Phase::Waiting && battle.countdown != 0,
            battle.countdown,
            battle.rules.capture_music};
}

} // namespace bof3::transition
