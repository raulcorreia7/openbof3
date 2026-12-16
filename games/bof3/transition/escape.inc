#include "session_combat.h"

MATCH static u8 Battle_CalcEscapeChance(s32 diff) {
    // Read the live threshold table before checking the first eligible party member.
    const unsigned base = session_escape_base(diff, g_BattleEscapeThresholds, 6);
    const unsigned attempt = g_Battle.outcome.attempts;
    u8 slot = 0;
    while (slot < g_Battle.party_count) {
        if (!Battle_SlotIsBlocked(slot) && HAS_STATUS(g_Game.members[slot], STATUS_LOW_HP)) break;
        ++slot;
    }
    const u8 points = (u8)session_escape_points(base, attempt, slot < g_Battle.party_count);
    return MIN(points, 0x40);
}
