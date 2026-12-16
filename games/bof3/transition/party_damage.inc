#include "session_combat.h"

MATCH static u32 Battle_CalcPartyDefense(void) {
    u32 total = 0;
    unsigned i;
    for (i = 0; i < g_Battle.party_count; ++i) total += g_Game.members[i].chr.stats.defense;
    // The original accumulator narrows before division, including for large custom stats.
    return session_party_defense((u16)total, g_Battle.party_count, g_BattleCalcStats[0].defense);
}

MATCH void Battle_SetPoisonDamage(u32 battler_index) {
    const u8 slot = (u8)battler_index;
    if (BATTLER_IS_PLAYER(slot)) {
        if (HAS_STATUS(g_Game.members[slot], STATUS_POISONED))
            g_Game.members[slot].u.turn.hp_change = (s16)session_poison_damage(g_Game.members[slot].chr.hp);
    } else if (ENEMY_COMBATANT(slot).status & STATUS_POISONED) {
        ENEMY_COMBATANT(slot).turn.hp_change = (s16)session_poison_damage(ENEMY_COMBATANT(slot).hp);
    }
}
