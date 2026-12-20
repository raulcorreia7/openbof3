#include "session_battle_rewards.h"

/* Character seven shares the first save record. Validate before narrowing:
 * an independent game can return a much wider slot than this save format. */
static int battle_reward_slot(s32 selector, u8* result) {
    u32 index = selector & BYTE_MASK;
    uint64_t slot;
    if (index >= ARRAY_COUNT(g_CharSlot)) return 0;
    slot = session_battle_rewards_character_slot(index, g_CharSlot, ARRAY_COUNT(g_CharSlot));
    if (slot >= ARRAY_COUNT(g_SaveData.characters)) return 0;
    *result = slot == 7 ? 0 : (u8)slot;
    return 1;
}

MATCH s32 Battle_GivePartyExp(s32 exp_gain) {
    u32 index;
    u8 slot;
    u32 current_exp;
    int fits;

    HOOK_FUNC(HOOK_FUNC_BATTLE_GIVE_PARTY_EXP, s32, exp_gain);
    for (index = 0; index < g_Battle.party_count; ++index) {
        if (!HOOK_VALUE(HOOK_EXP_RECIPIENT, (bool)Battle_IsExpRecipient(index), index)) continue;
        if (!battle_reward_slot(g_Game.members[index].chr.character_id, &slot)) continue;
        current_exp = g_SaveData.characters[slot].exp;
        fits = session_battle_rewards_exp_fits(current_exp, exp_gain,
                                              HOOK_VALUE(HOOK_LIMIT_EXP, HOOK_CAP(exp, 9999999U)));
        /* A hook may change the selected character or its experience. */
        if (!battle_reward_slot(g_Game.members[index].chr.character_id, &slot)) continue;
        if (fits) {
            g_SaveData.characters[slot].exp = session_battle_rewards_exp_add(g_SaveData.characters[slot].exp, exp_gain);
        } else {
            g_SaveData.characters[slot].exp =
                session_battle_rewards_exp_cap(HOOK_VALUE(HOOK_LIMIT_EXP, HOOK_CAP(exp, 9999999)));
        }
    }
    return exp_gain;
}

MATCH static u8 Battle_IsExpRecipient(u8 battler_index) {
    if (Battle_SlotIsBlocked(battler_index) == 0u) {
        return session_battle_rewards_exp_recipient(
                   0, g_Game.members[battler_index].u.turn.action_flags.value)
                   ? 1u
                   : 0u;
    }
    return session_battle_rewards_exp_recipient(1, 0u) ? 1u : 0u;
}

MATCH u8 Battle_GetCharacterSlot(s32 selector) {
    u8 slot;
    unsigned index;
    if (battle_reward_slot(selector, &slot)) return slot;
    /* Other level-up callers require a record. Retain the original mapping
     * for the requested character when a replacement is not representable. */
    index = selector & BYTE_MASK;
    if (index >= ARRAY_COUNT(g_CharSlot)) return 0;
    slot = g_CharSlot[index];
    return slot == 7 || slot >= ARRAY_COUNT(g_SaveData.characters) ? 0 : slot;
}

MATCH s32 Battle_WrapTargetIndex(s32 max_index, s32 min_index, s32 index) {
    return session_battle_rewards_wrap_target(max_index, min_index, index);
}

MATCH void Battle_PickTopLevelEnemy(void) {
    struct BattleRewardsEnemy enemies[COMBATANT_COUNT];
    unsigned count;
    unsigned slot;
    unsigned index;

    count = 0u;
    for (slot = BATTLE_PARTY_CHARACTERS_COUNT; slot < COMBATANT_COUNT; slot += 1u) {
        index = slot & BYTE_MASK;
        enemies[count].slot = (uint8_t)index;
        enemies[count].blocked = (uint8_t)(Battle_SlotIsBlocked(index) != 0u);
        if (enemies[count].blocked) {
            enemies[count].level = 0u;
            enemies[count].hp = 0u;
        } else {
            enemies[count].level = ENEMY_COMBATANT(index).level;
            enemies[count].hp = ENEMY_COMBATANT(index).hp;
        }
        count += 1u;
    }
    g_Battle.target_selector = (u8)session_battle_rewards_pick_top_level_enemy(enemies, count);
}
