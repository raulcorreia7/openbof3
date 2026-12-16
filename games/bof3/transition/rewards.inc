#include "session_inventory.h"

// A held button only skips the counter once the next archive is ready.
// The grant can change the pending pool, mode or step. Read them again
// after the call for a partial payment.
MATCH static void Battle_VictoryExpGive(void) {
    const int skip = g_PadStates[0].held && EMI_IsReady();
    const struct RewardPayment pay = session_payment((s32)g_Battle.outcome.reward_exp, g_Battle.step_counter, skip);
    Battle_GivePartyExp(pay.amount);
    if (pay.finish) {
        g_Battle.outcome.reward_exp = 0;
        ++g_Battle.ui_mode;
    } else {
        g_Battle.outcome.reward_exp -= g_Battle.step_counter;
    }
}

MATCH static void Battle_PayRewardZenny(void) {
    const int skip = g_PadStates[0].held && EMI_IsReady();
    const struct RewardPayment pay = session_payment(g_Battle.outcome.reward_zenny, g_Battle.step_counter, skip);
    Party_AddZenny(pay.amount, 0);
    if (pay.finish) {
        g_Battle.outcome.reward_zenny = 0;
        ++g_Battle.ui_mode;
    } else {
        g_Battle.outcome.reward_zenny -= g_Battle.step_counter;
    }
}
