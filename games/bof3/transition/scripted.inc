#include "session_battle.h"

MATCH void Game_BattleStartScripted(u8 mode_byte) {
    // Placement already emitted its own hook. The second runs before the live table read.
    (void)HOOK_EVENT(HOOK_BATTLE_BEFORE, mode_byte);
    const struct EncounterChanges plan = session_battle((struct EncounterEvent){
        .moment = ENCOUNTER_BEGIN, .encounter = mode_byte, .options = s_BattleEncounters[mode_byte].options});
    g_Battle.encounter = (u8)plan.encounter;
    g_Game.members[0].header.mode = 5;
    g_Game.members[0].header.step = 0;
    g_Game.members[0].sub.sub_step = 0;
    g_Game.members[0].pick.vars = 0;
    g_AreaWalkFlags |= AREA_WALK_TRANSITION;
    g_Battle.outcome.surprise = (u8)plan.surprise;
    g_Battle.outcome.options = (u8)plan.options;
}
