MATCH static u8 Boss_RunBattleEvent(u32 mode) {
    switch (mode & BYTE_MASK) {
    case BOSS_EVENT_ACTION_START: {
        const struct EncounterChanges action = session_battle((struct EncounterEvent){
            .moment = WHELP_ACTION, .pair = WHELP_WORKER_OPERATOR, .leader_breath = session_whelp_breath()});
        if (!action.capture) return 0;
        u8* text = (u8*)&g_TextVariable14;
        g_BattleResult |= 4;
        g_Game.members[0].u.turn.action_flags.value &= ~BATTLER_ACTION_DRAGON_FORM;
        SYS_CopyString(text, (u8*)&g_Abilities[ABILITY_WHELP_BREATH], 12);
        Battle_QueueEvent(1, 1, 0, 30, text);
        *(u8*)&g_BattleMessageState = 1;
        SELF_SET(&g_Game.members[0]);
        Script_Select(0x2C);
        g_BattleSelection = (u8)action.countdown;
        g_Battle.phase.mode = BATTLE_MODE_ROUND_END;
        g_Battle.phase.step = 2;
        return 0;
    }
    case BOSS_EVENT_TURN_END: {
        if (!(g_BattleResult & 4)) return 0;
        // The live byte decrements modulo 256, even if a script reset it to zero.
        const struct EncounterChanges wait = session_battle(
            (struct EncounterEvent){.moment = WHELP_TURN_END,
                                    .pair = WHELP_WORKER_OPERATOR,
                                    .countdown = g_BattleSelection ? g_BattleSelection : BYTE_MASK + 1u});
        g_BattleSelection = (u8)wait.countdown;
        return wait.pending ? BOSS_EVENT_PENDING : 0;
    }
    default:
        return session_whelp_event(mode, WHELP_WORKER_OPERATOR);
    }
}

MATCH static void Boss_ChooseBattleEnding(void) {
    const struct EncounterChanges ending = session_whelp_ending(WHELP_WORKER_OPERATOR);
    g_Game.battle_order = (u8)ending.scene_order;
    if (ending.defeat) {
        g_ScenarioState.step = (u8)ending.step;
    } else {
        g_AreaDrawFlags = 0;
        g_BattleResult |= BATTLE_RESULT_NO_BGM;
        g_SaveData.snd_bgm_id = (u8)ending.music;
    }
    g_ScenarioState.sub_step = (u8)ending.sub_step;
    session_whelp_reset();
    Battle_EndToArea();
}
