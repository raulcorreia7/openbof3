#include "session_combat.h"

#include <string.h>

static void entry_frame(void) {
    Actor_RunInteractions();
    Area_RunLoadingFrame();
}

MATCH void Game_BattleTurnToEncounter(void) {
    Game_BattleQueueEncounterTurns();
    entry_frame();
    ++g_GameEntrySubstate;
}

MATCH void Game_BattleLoadPartySprites(void) {
    const u8 ready = Game_BattleLoadPartyScripts();
    entry_frame();
    if (!ready) return;
    SND_SetBankLayout(1);
    const unsigned direction = g_Battle.scroll_dir;
    const unsigned options = g_Battle.outcome.options;
    const struct EntryView view = session_entry_view(g_EncounterAverageHeight, g_AreaCameraHeight, direction,
                                                     !(options & BATTLE_OPT_SKIP_SPRITES));
    if (!(options & BATTLE_OPT_KEEP_CAMERA)) {
        if (direction >= CAMERA_DIR_COUNT) return;
        COORD_INT(g_AreaScrollTargetCoordX) += entry_steps[direction].x;
        g_AreaCameraSpeed = (s16)view.speed;
        g_AreaCameraHeightDelta = (s16)view.rise;
        COORD_INT(g_AreaScrollTargetCoordY) += entry_steps[direction].y;
    }
    if (view.sprites != ENTRY_SKIP)
        EMI_ArchiveLoadFamily(g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK,
                              view.sprites == ENTRY_UP ? EMI_FAMILY_BPLU : EMI_FAMILY_BPLD);
    g_AreaDrawMode = GFX_LAYER_BATTLE_SCENE;
    g_AreaCameraRefreshCount = (u8)view.refresh;
    g_AreaBattleSortX = g_Battle.scroll_dir & 1;
    ++g_GameEntrySubstate;
}

MATCH void Game_BattleWalkToEncounter(void) {
    const u8 ready = Game_BattleWalkMembersIn();
    entry_frame();
    const int loaded = EMI_IsReady();
    if (session_entry_ready(ready, loaded, g_AreaCameraMoving)) ++g_GameEntrySubstate;
}

static void entry_reset(int clear_flags) {
    g_Battle.outcome.event_flags = 0;
    if (clear_flags) g_Battle.flags = 0;
    g_Battle.phase.mode = BATTLE_MODE_ENTRANCE;
    g_Battle.phase.step = 0;
    g_Battle.phase.sub_step = 0;
    g_Battle.ui_step = 0;
    g_Battle.ui_mode = 0;
}

MATCH void Game_BattleLoadArchive(void) {
    enum { ENTRY_RESTORE_SEQUENCE = 1 << 6 };
    Party_BattlersBuild(PARTY_ORDER_BATTLE);
    Game_BattlePlaceMembers();
    entry_frame();
    if (!(g_Battle.outcome.options & BATTLE_OPT_KEEP_BGM)) {
        const unsigned track = g_SaveData.snd_bgm_id;
        if (track != GAME_NONE) {
            if (track >= BGM_TRACK_COUNT || g_BGMTracks[track].sep_slot >= SND_SLOT_COUNT) return;
            SsSepPause(g_SelectionEffectVoices[g_BGMTracks[track].sep_slot], g_BGMTracks[track].sequence);
            memcpy(D_8018E268, D_80148A50, SND_SEQ_STATE_SIZE);
            const unsigned stopped = g_SaveData.snd_bgm_id;
            if (stopped >= BGM_TRACK_COUNT) return;
            SND_SeqStop(g_BGMTracks[stopped].sep_slot, g_BGMTracks[stopped].sequence);
        }
        g_EmiStreamFlags |= ENTRY_RESTORE_SEQUENCE;
    }
    g_EmiPendingSequence = 0;
    g_EmiPendingSepSlot = 0;
    const unsigned archive =
        session_entry_archive(BATTLE_IS_SCRIPTED(), g_ScenarioState.scenario_id >= SCENARIO_ADULT_DAUNA);
    if (archive == ENTRY_BOSS) {
        if (g_Battle.encounter >= BATTLE_ENC_COUNT) return;
        const unsigned slot = s_BattleEncounters[g_Battle.encounter].boss_slot;
        if (slot >= BOSS_ARCHIVE_SLOT_COUNT) return;
        EMI_ArchiveLoad(g_BossArchiveSlots[slot]);
    } else
        EMI_ArchiveLoad(archive == ENTRY_CHILD ? EMI_SLOT_BATTLE : EMI_SLOT_BATTLE2);
    UI_PanelResetTasks();
    entry_reset(1);
    ++g_GameEntrySubstate;
}

MATCH void Game_BattleBeginEntrance(void) {
    const u8 ready = Game_BattleIsPartyInPlace();
    entry_frame();
    if (!session_entry_ready(ready, EMI_IsReady(), 0)) return;
    g_AreaCameraSpeed = 0;
    entry_reset(0);
    g_Battle.party_count = Party_CountOrder(PARTY_ORDER_BATTLE);
    ++g_GameEntrySubstate;
}
