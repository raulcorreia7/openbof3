#include "session_combat.h"

MATCH static u8 Battle_IsPartyAgilityHigh(u32 battler_index, u32 average_threshold, u32 max_threshold) {
    const u16 agility = g_Game.members[(u8)battler_index].chr.stats.agility;
    return (u8)session_extra_turn(agility, (u16)average_threshold, (u16)max_threshold);
}

MATCH static u8 Battle_IsEnemyAgilityHigh(u32 battler_index, u32 average_threshold, u32 max_threshold) {
    const u16 agility = ENEMY_COMBATANT((u8)battler_index).stats.agility;
    return (u8)session_extra_turn(agility, (u16)average_threshold, (u16)max_threshold);
}
