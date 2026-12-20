#include "session_status_fade.h"

MATCH void Battle_StartStatusFade(u32 status) {
    StatusFadePalette fade;

    if (session_status_fade_start((unsigned)status, &fade) != 0) {
        GFX_PaletteAllocFade(SELF(void), fade.red, fade.green, fade.blue, fade.flags);
    }
}

MATCH static void Battle_SpawnPartyEffect(void) {
    PartyMember* target;
    PartyMember* source;
    u32 index;

    index = Battle_AllocEffect(BATTLE_EFFECT_MODE_BATTLER, session_status_fade_spawn_type(1)) & BYTE_MASK;
    target = SELF(PartyMember);
    g_BattleEffects[index].arg.count = (u8)session_status_fade_spawn_count();
    source = SELF(PartyMember);
    g_BattleEffects[index].target.party = target;
    g_BattleEffects[index].pos.x = source->pos.x;
    g_BattleEffects[index].pos.y = source->pos.y;
    g_BattleEffects[index].pos.z.fixed = source->pos.z.fixed;
}

MATCH void Battle_SpawnActorEffects(void) {
    PartyMember* work;
    EnemyBattler* enemy;
    u8 index;

    index = 0u;
    while (index < BATTLE_PARTY_CHARACTERS_COUNT) {
        if (ACTOR_IN_USE(g_Game.members[index])) {
            work = &g_Game.members[index];
            SELF_SET(work);
            g_GameState = work;
            Battle_SpawnPartyEffect();
        } else {
            Battle_AllocEffect(BATTLE_EFFECT_MODE_BATTLER, session_status_fade_spawn_type(0));
        }
        index += 1u;
    }

    index = BATTLE_PARTY_CHARACTERS_COUNT;
    while (index < COMBATANT_COUNT) {
        if (ACTOR_IN_USE(ENEMY_COMBATANT(index))) {
            enemy = &ENEMY_COMBATANT(index);
            SELF_SET(enemy);
            g_BattleCurrentEnemy = enemy;
            Battle_SpawnPartyEffect();
        } else {
            Battle_AllocEffect(BATTLE_EFFECT_MODE_BATTLER, session_status_fade_spawn_type(0));
        }
        index += 1u;
    }
}

MATCH u8 Battle_RollStatusRecovery(u32 battler_index) {
    u32 counter_slot;
    u32 resistance_slot;
    u8 counter;
    u32 resistance;
    s32 roll;
    u8 recovered;

    counter_slot = battler_index & BYTE_MASK;
    if (BATTLER_IS_PLAYER(counter_slot)) {
        counter = g_Game.members[counter_slot].u.turn.counter;
    } else {
        counter = ENEMY_COMBATANT(counter_slot).turn.counter;
    }
    if (counter == 0u) {
        return 0u;
    }

    if (session_status_fade_recovery_chance((unsigned)counter, (int)RANDOM_PERCENT()) != 0) {
        return HOOK_VALUE(HOOK_STATUS_RECOVERY, 1u, counter_slot);
    }

    resistance_slot = battler_index & BYTE_MASK;
    if (BATTLER_IS_PLAYER(resistance_slot)) {
        resistance = g_Game.members[resistance_slot].chr.stats.resistances[RES_INDEX_STATUS];
    } else {
        resistance = ENEMY_COMBATANT(resistance_slot).stats.resistances[RES_INDEX_STATUS];
    }

    roll = (s32)RANDOM_MOD(10000);
    recovered = (u8)(session_status_fade_recovery_success((unsigned)resistance, (int)roll) != 0);
    return HOOK_VALUE(HOOK_STATUS_RECOVERY, recovered, counter_slot);
}
