#include "session_turn_order.h"

typedef char CheckTurnProviderRanks[(TURN_PROVIDER_RANKS == BATTLE_TURN_RANK_MAX) ? 1 : -1];

/* func_801DB434 */
MATCH static u32 Battle_FindLevelThreshold(u8 compare_value, u32 side) {
    return (u32)session_turn_order_threshold((unsigned)compare_value, side, g_BattleLevelThresholds,
                                             BATTLE_SIDE_COUNT * BATTLE_LEVEL_THRESHOLD_COUNT);
}

/* func_801DB2F8 */
MATCH static u8 Battle_IsBattlerAble(u32 battler_index) {
    const u32 index = battler_index & BYTE_MASK;
    if (index < 3u) {
        return (u8)session_turn_order_able(TURN_SIDE_PARTY, ACTOR_IN_USE(g_Game.members[index]) ? 1 : 0,
                                           g_Game.members[index].chr.status);
    }
    const u32 subindex = (battler_index - 3u) & BYTE_MASK;
    return (u8)session_turn_order_able(TURN_SIDE_ENEMY,
                                       (g_BattleEnemyBattlers[subindex].header.flags & 0x1u) != 0u ? 1 : 0,
                                       g_BattleEnemyBattlers[subindex].status);
}

/* func_801DAAE4 */
MATCH void Battle_BuildTurnOrder(void) {
    u16 total;
    u16 maximum;
    u16 agility;
    u16 enemy_agility;
    u8 index;
    u8 count;
    u8 rank;
    u8 enemy_rank;
    u8 ability_type;
    u8 i;
    s8 enemy_roll;
    struct TurnOrderRank ranks[BATTLE_TURN_RANK_MAX];

    HOOK_FUNC_VOID(HOOK_FUNC_BATTLE_BUILD_TURN_ORDER);
    total = 0;
    maximum = 0;
    for (count = 0; count < PARTY_SLOT_COUNT; count++) {
        if (g_Battle.preemptive_turn_active == 0 ||
            (g_Game.members[count].u.turn.action_flags.volatile_value & BATTLER_ACTION_PREEMPTIVE_TURN)) {
            if (Battle_CanBattlerAct(count)) {
                agility = g_Game.members[count].chr.stats.agility;
                total += agility;
                if (maximum < agility) {
                    maximum = agility;
                }
            }
        }
    }

    for (count = (u8)total >> 8, index = 0; index < PARTY_SLOT_COUNT; index++) {
        if (g_Battle.preemptive_turn_active == 0 ||
            (g_Game.members[index].u.turn.action_flags.volatile_value & BATTLER_ACTION_PREEMPTIVE_TURN)) {
            if (Battle_CanBattlerAct(index)) {
                g_BattleTurnRanks[count].index = index;
                g_BattleTurnRanks[count].value = 0;
                ability_type = 0;
                if (g_Game.members[index].u.turn.command.type == BATTLE_COMMAND_ABILITY) {
                    ability_type = (u8)g_Abilities[g_Game.members[index].u.turn.command.id].type;
                }
                rank = (u8)Battle_FindLevelThreshold(g_Game.members[index].chr.level, 1);
                if (rank >= BATTLE_TURN_PRIORITY_TIER_COUNT) rank = BATTLE_TURN_PRIORITY_TIER_COUNT - 1;
                g_BattleTurnRanks[count].value = (s16)session_turn_order_party_speed(
                    g_Game.members[index].chr.stats.agility, g_Game.members[index].u.turn.command.type, ability_type,
                    g_BattleTurnPriorityMultipliers[rank]);
                HOOK_UPDATE(HOOK_TURN_SPEED, g_BattleTurnRanks[count].value, index);
                count++;
            }
        }
    }

    for (index = 3; index < 11; index++) {
        if (g_Battle.preemptive_turn_active == 0 ||
            (g_BattleEnemyBattlers[index - 3].turn.action_flags.value & BATTLER_ACTION_PREEMPTIVE_TURN)) {
            if (Battle_CanBattlerAct(index)) {
                enemy_rank = (u8)Battle_FindLevelThreshold(g_BattleEnemyBattlers[index - 3].level, 0);
                if (enemy_rank >= BATTLE_AGILITY_TIER_COUNT) enemy_rank = BATTLE_AGILITY_TIER_COUNT - 1;
                enemy_agility = g_BattleEnemyBattlers[index - 3].stats.agility;
                enemy_roll = g_BattleEnemyAgilityRolls[enemy_rank][RANDOM_MASK(0xF)];
                g_BattleTurnRanks[count].value = (s16)session_turn_order_enemy_speed(enemy_agility, enemy_roll);
                g_BattleTurnRanks[count].index = index;
                HOOK_UPDATE(HOOK_TURN_SPEED, g_BattleTurnRanks[count].value, index);
                count++;
            }
        }
    }

    g_Battle.turn_count = count;
    if (count >= 2) {
        for (i = 0; i < g_Battle.turn_count; i++) {
            ranks[i].value = g_BattleTurnRanks[i].value;
            ranks[i].index = g_BattleTurnRanks[i].index;
        }
        session_turn_order_sort(ranks, g_Battle.turn_count);
        for (i = 0; i < g_Battle.turn_count; i++) {
            g_BattleTurnRanks[i].value = (s16)ranks[i].value;
            g_BattleTurnRanks[i].index = (u16)ranks[i].index;
        }
    }

    for (count = 0; count < 11; count++) {
        g_Battle.turn_order[count] = GAME_NONE;
    }
    for (count = 0; count < g_Battle.turn_count; count++) {
        g_Battle.turn_order[count] = g_BattleTurnRanks[count].index;
    }
    g_Battle.turn_cursor = 0;
}

/* func_801DB058 */
MATCH u8 Battle_FlagPreemptiveTurns(void) {
    u16 local_hits;
    u16 total;
    u16 maximum;
    u8 count;
    u32 index;
    struct TurnOrderThresholds thresholds;
    unsigned short agility[BATTLE_ENEMY_SLOT_COUNT];

    HOOK_FUNC(HOOK_FUNC_BATTLE_FLAG_PREEMPTIVE_TURNS, u8);
    local_hits = 0u;
    count = 0u;
    index = 3u;
    while ((u8)index < 11u) {
        if (Battle_IsBattlerAble((u8)index) != 0u) {
            agility[count] = g_BattleEnemyBattlers[(u8)index - 3u].stats.agility;
            count += 1u;
        }
        index += 1u;
    }
    thresholds = session_turn_order_preemptive(agility, (unsigned)count);
    total = (u16)thresholds.average;
    maximum = (u16)thresholds.maximum;

    count = 0u;
    index = 0u;
    while ((u8)index < 3u) {
        if ((Battle_CanBattlerAct((u8)index) != 0u) &&
            (HOOK_VALUE(HOOK_PREEMPTIVE_TURN, Battle_IsPartyAgilityHigh((u8)index, total, maximum), index) != 0u)) {
            g_Game.members[(u8)index].u.turn.action_flags.value |= BATTLER_ACTION_PREEMPTIVE_TURN;
            count += 1u;
        }
        index += 1u;
    }

    if (count != 0u) {
        local_hits += 1u;
    }

    count = 0u;
    index = 0u;
    while ((u8)index < 3u) {
        if (Battle_IsBattlerAble((u8)index) != 0u) {
            agility[count] = g_Game.members[(u8)index].chr.stats.agility;
            count += 1u;
        }
        index += 1u;
    }
    thresholds = session_turn_order_preemptive(agility, (unsigned)count);
    total = (u16)thresholds.average;
    maximum = (u16)thresholds.maximum;

    index = 3u;
    while ((u8)index < 11u) {
        if ((Battle_CanBattlerAct((u8)index) != 0u) &&
            (HOOK_VALUE(HOOK_PREEMPTIVE_TURN, Battle_IsEnemyAgilityHigh((u8)index, total, maximum), index) != 0u)) {
            u32 slot;

            slot = (u8)index - 3u;
            g_BattleEnemyBattlers[slot].turn.action_flags.value |= BATTLER_ACTION_PREEMPTIVE_TURN;
        }
        index += 1u;
    }

    return local_hits;
}
