#include <bof3/battle_turn_vitals.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/types.hpp>

#include "session_battle_turn_vitals.h"
#include "session_combat.h"

namespace {

using Policy = bof3::BattleTurnVitals;
using bof3::i64;
using bof3::u16;
using bof3::u8;

const Policy& rules() {
    return session_combat().turn_vitals;
}

u8 cue_code(Policy::Cue cue) {
    switch (cue) {
    case Policy::Cue::PartyDamage:
        return BATTLE_TURN_VITALS_CUE_PARTY_DAMAGE;
    case Policy::Cue::PartyKo:
        return BATTLE_TURN_VITALS_CUE_PARTY_KO;
    case Policy::Cue::PartyHeal:
        return BATTLE_TURN_VITALS_CUE_PARTY_HEAL;
    case Policy::Cue::EnemyHeal:
        return BATTLE_TURN_VITALS_CUE_ENEMY_HEAL;
    case Policy::Cue::None:
    default:
        return BATTLE_TURN_VITALS_CUE_NONE;
    }
}

BattleTurnVitalsHpResult project(const Policy::HpResult& result) {
    BattleTurnVitalsHpResult out{};
    out.remaining = result.remaining;
    out.status = static_cast<u16>(result.status);
    out.cue = cue_code(result.cue);
    out.lethal = static_cast<u8>(result.lethal);
    out.queue_hp = static_cast<u8>(result.queue_hp);
    out.queue_ap = static_cast<u8>(result.queue_ap);
    return out;
}

} // namespace

extern "C" {

BattleTurnVitalsHpResult session_battle_turn_vitals_apply_party_hp(BattleTurnVitalsHpInput input) {
    Policy::HpInput in{};
    in.hp = static_cast<i64>(input.hp);
    in.max_hp = static_cast<i64>(input.max_hp);
    in.change = static_cast<i64>(input.change);
    in.status = static_cast<u16>(input.status);
    in.target_flags = static_cast<u8>(input.target_flags);
    return project(rules().apply_party_hp(in));
}

BattleTurnVitalsHpResult session_battle_turn_vitals_apply_enemy_hp(BattleTurnVitalsHpInput input) {
    Policy::HpInput in{};
    in.hp = static_cast<i64>(input.hp);
    in.max_hp = static_cast<i64>(input.max_hp);
    in.change = static_cast<i64>(input.change);
    in.status = static_cast<u16>(input.status);
    in.target_flags = static_cast<u8>(input.target_flags);
    return project(rules().apply_enemy_hp(in));
}

i64 session_battle_turn_vitals_cap_hp(i64 candidate, i64 max_hp) {
    return static_cast<i64>(rules().cap_hp(static_cast<i64>(candidate), static_cast<i64>(max_hp)));
}

BattleTurnVitalsCommandResult session_battle_turn_vitals_pay_command(BattleTurnVitalsCommandInput input) {
    Policy::CommandInput in{};
    in.ap = static_cast<i64>(input.ap);
    in.cost = static_cast<i64>(input.cost);
    in.command_type = static_cast<u8>(input.command_type);
    const auto result = rules().pay_command(in);
    BattleTurnVitalsCommandResult out{};
    out.ap = result.ap;
    out.command_type = static_cast<u8>(result.command_type);
    out.paid = static_cast<u8>(result.paid);
    out.deducted = static_cast<u8>(result.deducted);
    return out;
}

} // extern "C"
