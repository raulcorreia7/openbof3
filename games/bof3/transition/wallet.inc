#include "session_inventory.h"

// The imported counters wrap at the width of the save fields. Both totals
// are visible to a limit hook, which may return a different value when read again.
MATCH bool Party_SpendZenny(u32 amount, s32 unused) {
    HOOK_FUNC(HOOK_FUNC_PARTY_SPEND_ZENNY, bool, amount);
    return session_wallet_spend(&g_SaveData.zenny, amount);
}

MATCH s32 Party_AddZenny(s32 amount, s32 skip_earned) {
    HOOK_FUNC(HOOK_FUNC_PARTY_ADD_ZENNY, s32, amount, skip_earned);
    session_wallet_credit(&g_SaveData.zenny, &g_SaveData.total_zenny_earned, (u32)amount, (skip_earned & BYTE_MASK) == 0);
    const u32 sum = g_SaveData.zenny;
    if (sum <= HOOK_VALUE(HOOK_LIMIT_ZENNY, HOOK_CAP(zenny, 9999999U))) return 1;
    g_SaveData.zenny = HOOK_VALUE(HOOK_LIMIT_ZENNY, HOOK_CAP(zenny, 9999999U));
    return 0;
}
