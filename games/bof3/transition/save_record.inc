#include "session_pace.h"
#include "session_menu.h"

#include <string.h>

// Both character families must contain this index. The party lookup
// table has an extra row with no corresponding disc archive.
static int save_has_party_archive(void) {
    const unsigned index = g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK;
    return index < EMI_SLOT_PLP - EMI_SLOT_PL && index < EMI_DIR_SCENARIO - EMI_SLOT_PLP;
}

MATCH void SAVE_RunLoadVerify(void) {
    Menu_DrawClutStrip(g_SaveData.window_clut);
    MENU_DRAW_HEADER();
    SAVE_DrawSlots(SAVE_SLOTS_X, SAVE_SLOTS_Y, 0);
    SAVE_AccessFile(0, 0, 0, 0, 0);
    if (g_SaveCardStatus != CARD_EVENT_OK) {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 7));
    } else {
        memset(&SAVE_IMAGE, 0, SAVE_IMAGE_SIZE - SAVE_CHECKSUM_FIRST);
        TEXT_Format(g_UITextFormatBuffer, g_SaveFileNameFormat, g_SaveSlotFirst);
        if (SAVE_AccessFile(1, g_UITextFormatBuffer, 1, SAVE_FILE_SIZE, 0) != -1) {
            // The classic loader publishes even a corrupt payload before reporting the mismatch.
            const u16 stored = SAVE_IMAGE.checksum;
            SAVE_IMAGE.checksum = 0;
            memcpy(&g_SaveData, &SAVE_IMAGE, SAVE_CHECKSUM_LENGTH);
            g_Game.flags = g_SaveData.game_flags;
            const LoadVerification check =
                session_load_verify((const u8*)&g_SaveData, SAVE_CHECKSUM_LENGTH, stored, g_SaveData.snd_mono);
            if (check.sound == LOAD_CORRUPT || !save_has_party_archive()) {
                SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 7));
                g_SaveCardStatus = SAVE_LOAD_STATUS_BAD_CHECKSUM;
            } else {
                if (check.sound == LOAD_MONO)
                    SsSetMono();
                else
                    SsSetStereo();
                g_MenuSelectValue = check.confirmation_ticks > BYTE_MASK ? BYTE_MASK : (u8)check.confirmation_ticks;
                g_SaveCardStatus = SAVE_LOAD_STATUS_LOADED;
            }
        }
    }
    g_MenuCampStep = 0xD;
}

static int restore_party(void) {
    if (!save_has_party_archive()) return 0;
    g_Game.party_size = Party_CountOrder(PARTY_ORDER_FIELD);
    EMI_ArchiveLoadFamily(g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK, EMI_FAMILY_PLP);
    while (!EMI_IsReady()) SYS_ThreadWait(1);
    // Loading the code can yield and change the record before the data load.
    if (!save_has_party_archive()) return 0;
    EMI_ArchiveLoadFamily(g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK, EMI_FAMILY_PL);
    while (!EMI_IsReady()) SYS_ThreadWait(1);
    Party_BattlersBuild(PARTY_ORDER_FIELD);
    return 1;
}

MATCH void SAVE_RunLoadRestore(void) {
    const LoadRestore restore = session_load_restore(g_MenuStartTimer, g_SaveLoadResetControls);
    g_MenuStartTimer = (u8)(g_MenuStartTimer - 1u);
    if (restore != LOAD_FADE) {
        memcpy(g_InputMasks, g_SaveData.input_masks, sizeof(g_SaveData.input_masks));
        if (restore == LOAD_DEFAULTS) {
            g_InputMasks[INPUT_SLOT_MOVE] = PADRright;
            g_InputMasks[INPUT_SLOT_SPEAK] = PADRdown;
            g_InputMasks[INPUT_SLOT_ACTION] = PADRup;
            g_InputMasks[INPUT_SLOT_MENU] = PADRleft;
            g_InputMasks[INPUT_SLOT_VIEW] = PADR1;
            g_InputMasks[INPUT_SLOT_CHANGE] = PADL1;
            g_InputMasks[INPUT_SLOT_CONFIRM] = PADRdown;
            g_InputMasks[INPUT_SLOT_CANCEL] = PADRup;
            g_InputMasks[INPUT_SLOT_UNUSED] = PADselect;
        }
        const int ready = restore_party();
        // Re-read the chapter after the yielding party loads before choosing its flag row.
        const unsigned chapter = (unsigned)g_SaveData.scene_state.scenario_id;
        if (!ready || chapter >= sizeof(g_SaveData.scene_flag_rows) / sizeof(g_SaveData.scene_flag_rows[0])) {
            g_SaveCardStatus = SAVE_LOAD_STATUS_BAD_CHECKSUM;
            g_MenuCampStep = 0xD;
            return;
        }
        g_ScenarioState = g_SaveData.scene_state;
        session_phase_set(g_ScenarioState.last_encounter_steps);
        g_ScenarioState.last_encounter_steps = 0;
        g_SceneFlags = (u32*)g_SaveData.scene_flag_rows[chapter];
        memcpy(g_ScriptVars, g_SaveData.script_vars, sizeof(g_SaveData.script_vars));
        Scene_LoadOverlay();
        while (!EMI_IsReady()) SYS_ThreadWait(1);
        g_GameEntrySubstate = 4;
        g_MenuCampStep = 0;
        HOOK_EVENT(HOOK_GAME_LOADED);
    }
    if (WINDOW_EFFECT_BUSY()) {
        if (g_PadStates[0].held & PADstart) g_SaveLoadResetControls = 1;
        Menu_DrawClutStrip(g_SaveData.window_clut);
        MENU_DRAW_HEADER();
        SAVE_DrawSlots(SAVE_SLOTS_X, SAVE_SLOTS_Y, 0);
        UI_TextDraw(28, 21, UI_TEXT_NORMAL, TEXT_LENGTH_MAX, UI_MessageGetText(GAME_TEXT_LOAD_COMPLETE));
    }
}
