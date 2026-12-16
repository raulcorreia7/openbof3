// Mind Sword and Prism invoke the same countdown from a second callback.
#define BMAGIC_TICK_ON_TIMER_ZERO(stride) \
    work = SELF(PartyMember); \
    work->arg.count -= (stride); \
    if (session_effect_ready(CUE_RELEASE, work->arg.count)) { \
        --g_BattleEffectBattler->param.timer; \
        Effect_Reset(); \
    }

MATCH void Effect_MarkDamagedOnZeroTick(void) {
    if (session_effect_ready(CUE_HIT, SELF(PartyMember)->param.timer)) {
        Battle_MarkDamaged(g_Battle.target_selector);
        g_Battle.flags |= BATTLE_STATE_EFFECT_PLAYING;
        Effect_Reset();
    }
}

MATCH void Effect_StartOnZeroTick(void) {
    if (session_effect_ready(CUE_START, SELF(PartyMember)->param.timer)) {
        g_Battle.flags |= BATTLE_STATE_EFFECT_PLAYING;
        Effect_Reset();
    }
}

MATCH void Effect_PlayOnIdleTick(void) {
    if (session_effect_ready(CUE_IDLE_HIT, BYTE_MASK - SELF(PartyMember)->param.timer)) {
        Battle_MarkDamaged(g_Battle.target_selector);
        g_Battle.flags |= BATTLE_STATE_EFFECT_PLAYING;
        Effect_Reset();
    }
}

MATCH void Effect_WaitThenDamage(void) {
    if (session_effect_ready(CUE_HIT, --SELF(PartyMember)->arg.count)) {
        Battle_MarkDamaged(g_Battle.target_selector);
        g_Battle.flags |= BATTLE_STATE_EFFECT_PLAYING;
        Effect_Reset();
    }
}

MATCH void Effect_EndOnZeroTick(void) {
    if (session_effect_ready(CUE_FINISH, SELF(PartyMember)->param.timer)) {
        Battle_MarkDamaged(SELF(PartyMember)->pick.vars);
        --g_BattleEffectBattler->param.timer;
        Effect_Reset();
    }
}

MATCH void Effect_TickOnZeroTick(void) {
    if (session_effect_ready(CUE_RELEASE, SELF(PartyMember)->param.timer)) {
        --g_BattleEffectBattler->param.timer;
        Effect_Reset();
    }
}

MATCH void Effect_WaitThenEnd(void) {
    if (session_effect_ready(CUE_RELEASE, --SELF(PartyMember)->timer)) {
        --g_BattleEffectBattler->param.timer;
        Effect_Reset();
    }
}

MATCH void Effect_CountDownByTwoAndEnd(void) {
    ++SELF(PartyMember)->param.timer;
    SELF(PartyMember)->timer -= 2;
    if (session_effect_ready(CUE_RELEASE, SELF(PartyMember)->timer)) {
        --g_BattleEffectBattler->param.timer;
        Effect_Reset();
    }
}

MATCH void Effect_TickOnTimerNegative(void) {
    SELF(PartyMember)->arg.count -= 2;
    if (session_effect_ready(CUE_UNDERFLOW, (s8)SELF(PartyMember)->arg.count)) {
        --g_BattleEffectBattler->param.timer;
        Effect_Reset();
    }
}

MATCH static void Effect_CountUpTimerCallSelector(void) {
    --SELF(PartyMember)->param.timer;
    if (session_effect_ready(CUE_IMPACT, ++SELF(PartyMember)->arg.count)) {
        Battle_ApplyDamageFlags(g_Battle.target_selector, BATTLER_DAMAGE_UNK_4);
        ++SELF(PartyMember)->header.step;
    }
}

MATCH static void Effect_HoldBreathStream(void) {
    if (session_effect_ready(CUE_HOLD, ++SELF(PartyMember)->arg.count)) {
        ++SELF(PartyMember)->header.step;
    }
}

MATCH static void Effect_FadeBreathStream(void) {
    ++SELF(PartyMember)->param.timer;
    --SELF(PartyMember)->pick.vars;
    if (session_effect_ready(CUE_FADE, ++SELF(PartyMember)->arg.count)) {
        g_BattleEffectBattler->param.timer = BYTE_MASK;
        Effect_Reset();
    }
}
