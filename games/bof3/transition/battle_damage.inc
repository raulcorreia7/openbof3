#include "session_battle_damage.h"

MATCH static u32 Battle_RollHitOnParty(s16 damage, u32 battler_index, u32 target_index) {
    u16 blind;
    u8 battler;
    u32 target;
    s32 threshold;
    int hit;

    if (g_Battle.flags & BATTLE_STATE_CRITICAL) return damage;
    battler = battler_index & BYTE_MASK;
    target = target_index & BYTE_MASK;
    if (BATTLER_IS_PLAYER(battler)) blind = g_Game.members[battler].chr.status & STATUS_BLIND;
    else blind = ENEMY_COMBATANT(battler).status & STATUS_BLIND;
    hit = 1;
    if (blind && session_battle_evade_roll(RANDOM_MASK(2))) hit = 0;
    if (hit) {
        threshold = HOOK_VALUE(HOOK_HIT_CHANCE, g_BattleCalcStats[0].evasion, battler, target, 1);
        if (!session_battle_party_hit_lands(threshold, RANDOM_PERCENT())) hit = 0;
    }
    if (hit) return damage;
    g_Game.members[target].u.turn.target_flags &= ~BATTLE_HIT_HP_LANDED;
    return 0u;
}

MATCH static u32 Battle_RollHitOnEnemy(s16 damage, u8 attacker, u8 target) {
    u8 threshold;

    if (g_Battle.flags & BATTLE_STATE_CRITICAL) return damage;
    if (BATTLER_IS_PLAYER(attacker)) {
        if (HAS_STATUS(g_Game.members[attacker], STATUS_BLIND) &&
            session_battle_evade_roll(RANDOM_MASK(2))) {
            ENEMY_COMBATANT(target).turn.target_flags &= ~BATTLE_HIT_HP_LANDED;
            return 0;
        }
    } else if ((ENEMY_COMBATANT(attacker).status & STATUS_BLIND) &&
               session_battle_evade_roll(RANDOM_MASK(2))) {
        ENEMY_COMBATANT(target).turn.target_flags &= ~BATTLE_HIT_HP_LANDED;
        return 0;
    }
    if (attacker < 3 && (g_Game.members[attacker].u.turn.action_flags.value & BATTLER_ACTION_ALWAYS_HITS)) {
        return damage;
    }
    if ((ENEMY_COMBATANT(target).event_flags & ENEMY_EVENT_EVADE) && session_battle_evade_roll(RANDOM_MASK(2))) {
        ENEMY_COMBATANT(target).turn.target_flags &= ~BATTLE_HIT_HP_LANDED;
        return 0;
    }
    if (!BATTLER_IS_PLAYER(attacker)) return damage;
    threshold = HOOK_VALUE(HOOK_HIT_CHANCE, g_BattleCalcStats[1].accuracy, attacker, target, 0);
    if (session_battle_enemy_hit_lands(threshold, RANDOM_PERCENT())) return damage;
    ENEMY_COMBATANT(target).turn.target_flags &= ~BATTLE_HIT_HP_LANDED;
    return 0;
}

MATCH static u32 Battle_RollBaseDamage(u8 attacker_slot, u8 target_slot, u8 skip_reduction) {
    s32 base;
    s32 damage;
    s32 style;
    s32 low;
    u32 party_defense;
    s32 enemy_level;

    if (attacker_slot < PARTY_SLOT_COUNT) {
        base = g_BattleCalcStats[1].power;
        low = RANDOM_MASK(1);
        damage = session_battle_base_damage(base, skip_reduction == 0 ? g_BattleCalcStats[0].defense : 0,
                                            skip_reduction != 0, low);
    } else if (target_slot < PARTY_SLOT_COUNT) {
        base = g_BattleCalcStats[1].power;
        party_defense = 0;
        if (skip_reduction == 0) party_defense = Battle_CalcPartyDefense();
        enemy_level = ENEMY_COMBATANT(attacker_slot).level;
        style = RANDOM_MOD(2);
        low = RANDOM_MASK(1);
        damage = session_battle_party_base_damage(base, g_BattleCalcStats[0].defense, party_defense,
                                                  skip_reduction != 0, enemy_level, s_BattleDamageBandDivisors,
                                                  BATTLE_DAMAGE_BAND_DIVISOR_BYTES, style, low);
    } else {
        base = g_BattleCalcStats[1].power;
        low = RANDOM_MASK(1);
        damage = session_battle_base_damage(base, skip_reduction == 0 ? g_BattleCalcStats[0].defense : 0,
                                            skip_reduction != 0, low);
    }
    return (u32)(s16)(Battle_ScaleDamage(attacker_slot, target_slot, damage));
}

MATCH static u32 Battle_ScaleDamage(u32 unused, u8 battler_index, s32 damage_value) {
    u16 elements;
    s32 element;
    s32 holy_rate;
    s32 multiplier;
    u32 slot;

    (void)unused;
    multiplier = g_BattleDamageMultipliers[RANDOM_MASK(7u)];
    elements = *g_ScratchPad.cells.halves;
    element = 0;
    if (elements & (ELEM_FIRE | ELEM_FROST | ELEM_ELECTRIC | ELEM_EARTH | ELEM_WIND)) {
        element = Battle_SumElementDamage(battler_index, elements);
    }
    holy_rate = 0;
    if ((elements & ELEM_HOLY) != 0u) {
        if (BATTLER_IS_PLAYER(battler_index)) {
            holy_rate = g_BattleResistanceRates[g_Game.members[battler_index].chr.stats.resistances[RES_INDEX_HOLY]];
        } else {
            slot = battler_index - BATTLE_PARTY_CHARACTERS_COUNT;
            holy_rate = g_BattleResistanceRates[g_BattleEnemyBattlers[slot].stats.resistances[RES_INDEX_HOLY]];
        }
    }
    return (u32)session_battle_scale_damage(damage_value, multiplier, elements, element, holy_rate);
}
