// The original collision handler also runs the cell hook unless the scene consumes the step.
MATCH s8 Scene_TestStepTrigger(s32 x, s32 y) {
    if (!g_SceneFlags) return 0;
    const MineHit hit = session_mine_step(g_GameArea.area_id, g_GameArea.cell_type, FIX_INT(x),
                                          (const u8*)g_SceneFlags, sizeof(g_SaveData.scene_flag_rows[0]));
    if (!hit.scene || hit.scene >= sizeof(g_SceneStateHandlers) / sizeof(g_SceneStateHandlers[0])) return 0;
    if (hit.script_active) Game_SetScriptActive();
    g_ScenarioState.step = (u8)hit.scene;
    g_ScenarioState.sub_step = 0;
    session_whelp_reset();
    return hit.blocks_step;
}
