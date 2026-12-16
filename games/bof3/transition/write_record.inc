#include "session_pace.h"
#include "session_menu.h"

#include <string.h>

// The transfer workspace extends past the serialized payload. Keep both
// extents explicit so clearing the tail cannot touch the next allocation.
typedef struct {
    SaveData payload;
    u8 tail[SAVE_IMAGE_SIZE - SAVE_BLOCK_SIZE];
} StagedSave;
_Static_assert(sizeof(StagedSave) == SAVE_IMAGE_SIZE, "save staging layout");

MATCH void SAVE_BuildSlotImage(void) {
    SAVE_FormatSlot();
    SAVE_BuildFileHeader(1, 0x13, (char*)g_UITextFormatBuffer);

    SaveData* data = &g_SaveData;
    data->scene_state = g_ScenarioState;
    data->scene_state.last_encounter_steps = (u16)session_phase();
    data->checksum = 0;
    memcpy(data->script_vars, g_ScriptVars, sizeof(data->script_vars));
    data->entry_x = (u32)g_Game.members[0].pos.x.fixed;
    data->entry_y = (u32)g_Game.members[0].pos.y.fixed;
    data->area_id = g_GameArea.area_id;
    data->entry_facing = g_Game.members[0].facing;
    memcpy(data->input_masks, g_InputMasks, sizeof(data->input_masks));

    // The slot shows Ryu's stats even when another member leads the field party.
    const Character* ryu = &data->characters[CHAR_INDEX_RYU];
    SaveSlotSummary* summary = &data->summary;
    memcpy(summary->name, ryu->name, sizeof(summary->name));
    memcpy(summary->party_order, data->party.order[PARTY_ORDER_FIELD], sizeof(summary->party_order));
    session_record_summary(summary->name, ARRAY_COUNT(summary->name), summary->party_order,
                           ARRAY_COUNT(summary->party_order), data->emi_loaded_character_index & EMI_LOADED_INDEX_MASK);
    summary->level = ryu->level;
    summary->play_clock = data->play_clock;
    summary->window_style = data->window_style;
    summary->window_clut = data->window_clut;
    summary->exp = ryu->exp;
    summary->event_flag = SYS_TestFlag(data->scene_event_flags, 0x92u);
    data->game_flags = (u8)g_Game.flags;

    StagedSave* image = MEM_PTR(StagedSave, PSX_ARENA_SAVE_IMAGE);
    memcpy(&image->payload, data, sizeof(image->payload));
    memset(image->tail, 0, sizeof(image->tail));
    const RecordSlot slot =
        session_record_build((const u8*)&image->payload, sizeof(image->payload), g_SaveSlotFirst, g_SaveSlotCount);
    image->payload.checksum = slot.checksum;
    if (g_SaveSlotFirst >= SAVE_SLOT_ROW_COUNT) return;
    if (slot.append) ++g_SaveSlotCount;
    Menu_SaveCopySlotRow(g_SaveSlotFirst, (u8*)data);
}
