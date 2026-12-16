#include "session_battle.h"
#include "session_whelp.h"

static int session_whelp_breath(void) {
    // Only the active leader's ability command guarantees this record is readable.
    return g_Battle.active_battler == 0 && g_Battle.action_type == BATTLE_ACTION_ABILITY &&
           g_Battle.action->ability_id == ABILITY_WHELP_BREATH;
}

static u8 session_whelp_event(u32 mode, unsigned pair) {
    struct EncounterEvent event = {.pair = pair};
    struct EncounterChanges effects;
    switch (mode & BYTE_MASK) {
    case BOSS_EVENT_BATTLE_RESET:
        event.moment = WHELP_RESET;
        break;
    case BOSS_EVENT_RESTART_BEGIN:
        event.moment = WHELP_BEFORE_SWAP;
        event.reprisal = (g_Battle.flags & BATTLE_STATE_REPRISAL_PENDING) != 0;
        event.targets_leader = g_Battle.target_selector == 0;
        break;
    case BOSS_EVENT_RESTART_END:
        event.moment = WHELP_AFTER_SWAP;
        event.armed = g_Battle.boss_flags & 1;
        break;
    case BOSS_EVENT_TICK:
        if (pair == WHELP_GARY_MOGU) return 0;
        event.moment = WHELP_TICK;
        event.knocked_out = g_Game.members[0].chr.hp == 0;
        break;
    case BOSS_EVENT_ACTION_START:
        event.moment = WHELP_ACTION;
        event.leader_breath = session_whelp_breath();
        break;
    default:
        return 0;
    }
    effects = session_battle(event);
    if (effects.dragon) g_Game.members[0].u.turn.action_flags.value |= BATTLER_ACTION_DRAGON_FORM;
    if (effects.arm) g_Battle.boss_flags |= 1;
    if (effects.cast) {
        g_Game.members[0].u.turn.command.type =
            pair == WHELP_WORKER_OPERATOR ? BATTLE_ACTION_ABILITY : BATTLE_COMMAND_ABILITY;
        g_Battle.action_type = BATTLE_ACTION_ABILITY;
        g_Game.members[0].u.turn.command.target = BATTLE_TARGET_ENEMY_SIDE;
        g_Battle.target_selector = BATTLE_TARGET_ENEMY_SIDE;
        g_Game.members[0].u.turn.command.id = ABILITY_WHELP_BREATH;
    }
    if (pair != WHELP_WORKER_OPERATOR && effects.weaken) {
        g_BattleEnemyBattlers[0].hp = (u16)effects.hp;
        g_BattleEnemyBattlers[0].stats.max_hp = (u16)effects.hp;
        g_BattleEnemyBattlers[1].hp = (u16)effects.hp;
        g_BattleEnemyBattlers[1].stats.max_hp = (u16)effects.hp;
    }
    if (effects.fallen && pair == WHELP_WORKER_OPERATOR)
        g_Game.members[0].u.turn.action_flags.volatile_value &= ~BATTLER_ACTION_DRAGON_FORM;
    else if (effects.weaken || effects.fallen)
        g_Game.members[0].u.turn.action_flags.value &= ~BATTLER_ACTION_DRAGON_FORM;
    return 0;
}

static struct EncounterChanges session_whelp_ending(unsigned pair) {
    return session_battle((struct EncounterEvent){.moment = WHELP_END,
                                                  .pair = pair,
                                                  .defeat = (g_Battle.outcome.result & BATTLE_RESULT_DEFEAT) != 0,
                                                  .step = g_ScenarioState.step,
                                                  .sub_step = g_ScenarioState.sub_step});
}

static inline void session_whelp_finish(unsigned pair) {
    const struct EncounterChanges ending = session_whelp_ending(pair);
    if (ending.restore_scene_party) {
        // The escape script publishes sub-step 50 only after the field handler returns.
        g_Game.battle_order = (u8)ending.scene_order;
        g_Battle.outcome.options |= BATTLE_OPT_RUN_SCENE_PARTY;
        Battle_EndToArea();
        g_ScenarioState.sub_step = (u8)ending.sub_step;
        session_whelp_reset();
        return;
    }
    if (ending.defeat) g_ScenarioState.step = (u8)ending.step;
    g_ScenarioState.sub_step = (u8)ending.sub_step;
    session_whelp_reset();
    Battle_EndToArea();
}
