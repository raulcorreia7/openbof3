#include "session_pace.h"
#include "session_chapter.h"
#include "session_whelp.h"

#include <string.h>

MATCH void Scene_RequestChapterAdvance(void) {
    // Keep requests in the live scenario so pending transitions survive save and restore.
    g_ScenarioState.flags_01 |= SCENARIO_STATE_CHAPTER_ADVANCE;
}

MATCH void Scene_LoadOverlay(void) {
    // Continue restores the cursor and both flag words before entering here.
    session_whelp_reset();
    EMI_ArchiveLoad(g_ScenarioState.scenario_id + EMI_SLOT_SCENA);
}

static int begin_chapter(u8 current, int advance) {
    const struct ChapterStart opening = session_chapter_start(current, advance);
    ScenarioState* state = &g_ScenarioState;
    // Check the save layout before publishing a custom opening or an invalid successor.
    if (opening.chapter >= sizeof(g_SaveData.scene_flag_rows) / sizeof(g_SaveData.scene_flag_rows[0]) ||
        opening.scene > 127u || opening.step > 255u || opening.timer > 65535u) return 0;
    state->scenario_id = (s8)opening.chapter;
    state->mode = 0;
    state->staged_actor_slot = 0;
    state->step = (s8)opening.scene;
    state->timer = (u16)opening.timer;
    state->sub_step = (u8)opening.step;
    state->flags_01 = 0;
    session_phase_set(0);

    // The upper flag word and six trailing save bytes must survive a new chapter.
    u8* row = g_SaveData.scene_flag_rows[state->scenario_id];
    const u32 flags = opening.local_flags;
    memcpy(row, &flags, sizeof(flags));
    g_SceneFlags = (u32*)row;
    Scene_LoadOverlay();
    while (!EMI_IsReady()) {
        if (g_GameAreaId != 0xFFFFu && g_GameRequest != GAME_REQUEST_AREA_CHANGE) Area_RunLoadingFrame();
        SYS_ThreadWait(1u);
    }
    Game_ScenarioUpdate();
    return 1;
}

MATCH void Scene_Start(u8 scenario_index) {
    begin_chapter(scenario_index, 0);
}

static void advance_chapter_on_entry(void) {
    if (!(g_ScenarioState.flags_01 & SCENARIO_STATE_CHAPTER_ADVANCE)) return;
    const u8 previous = (u8)g_ScenarioState.scenario_id;
    if (!begin_chapter(previous, 1)) return;
    // The opening callback can change the active chapter before observers run.
    (void)HOOK_EVENT(HOOK_CHAPTER_CHANGE, previous, g_ScenarioState.scenario_id);
}
