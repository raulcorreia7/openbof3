#include "session_scenario_variables.h"

static unsigned session_script_slot(const u8* operand) {
    return (operand[0] & SCRIPT_VAR_MASK) >> SCRIPT_VAR_SHIFT;
}

MATCH u8 Game_IsScriptVar0Equal(u8** cursor) {
    return (u8)session_script_equal(0, g_ScriptVars[0], **cursor);
}

MATCH u8 Game_IsScriptVar1Equal(u8** cursor) {
    return (u8)session_script_equal(1, g_ScriptVars[1], **cursor);
}

MATCH u8 Game_IsScriptVar2Equal(u8** cursor) {
    return (u8)session_script_equal(2, g_ScriptVars[2], **cursor);
}

MATCH u8 Game_IsScriptVar3Equal(u8** cursor) {
    return (u8)session_script_equal(3, g_ScriptVars[3], **cursor);
}

MATCH s32 Game_ScriptVarSet(u8* operand) {
    const unsigned slot = session_script_slot(operand);
    u8* var = &g_ScriptVars[slot];
    *var = session_script_assign(slot, *var, operand[1]);
    return 1;
}

MATCH s32 Game_ScriptVarIsEqual(u8* operand) {
    const unsigned slot = session_script_slot(operand);
    return session_script_equal(slot, g_ScriptVars[slot], operand[1]) ? 1 : -1;
}

MATCH s32 Game_ScriptVarInc(u8* operand) {
    const unsigned slot = session_script_slot(operand);
    u8* var = &g_ScriptVars[slot];
    *var = session_script_increment(slot, *var);
    return 0;
}

MATCH s32 Game_TestNever(u8* operand) {
    (void)operand;
    return 0;
}
