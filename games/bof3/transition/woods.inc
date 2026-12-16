#include "session_woods.h"

// Publish all script changes before requesting a load, which can suspend the caller.
static s8 woods_event(unsigned area, double x, double y, int facing) {
    const WoodsInput input = {area, x, y, facing, (const u8*)g_SceneFlags};
    const s8 miss = facing < 0 ? 0 : -1;
    if (!input.flags) return miss;
    const WoodsHit hit = session_woods(input);
    if (hit.set_flag) SYS_SetFlag(g_SceneFlags, hit.set_flag);
    if (!hit.blocks_step) return miss;
    if (hit.script_active) Game_SetScriptActive();
    if (hit.door_sound) SND_SEPlay(EMI_SE_ID(SND_BANK_AREA, 2));
    if (hit.switch_entry) g_GameFlags = (g_GameFlags ^ 6) & 0xFF7F;
    if (hit.request >= 0) g_ScriptVars[0] = (u8)hit.request;
    if (hit.signal >= 0) g_ScriptVars[2] = (u8)hit.signal;
    if (!hit.preserve_sub_step) g_ScenarioState.sub_step = (u8)hit.sub_step;
    if (hit.scene) g_ScenarioState.step = (u8)hit.scene;
    if (hit.warp_area) Game_RequestAreaChange(hit.warp_area, (s32)(hit.warp_x * 65536.0f),
                                              (s32)(hit.warp_y * 65536.0f), hit.warp_facing);
    return 1;
}

MATCH s8 Scene_StartPositionEvent(s32 x, s32 y) {
    return woods_event(g_GameArea.area_id, x / 65536.0, y / 65536.0, -1);
}

MATCH s8 Scene_CheckWoodsCell(s32 x, s32 y) {
    return woods_event(LOHU(g_GameAreaId), (u8)x, (u8)y, PARTY_LEADER_FACING_LIVE());
}
