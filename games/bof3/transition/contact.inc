#include "session_contact.h"

static unsigned contact_role(void) {
    switch (g_Game.current->chr.character_id) {
    case CHAR_ID_GARR: return CONTACT_GARR;
    case CHAR_ID_REI: return CONTACT_REI;
    case CHAR_ID_TEEPO: return CONTACT_TEEPO;
    case CHAR_ID_PECO: return CONTACT_PECO;
    case CHAR_ID_RYU_PAJAMAS: return CONTACT_PAJAMAS;
    case CHAR_ID_WHELP: return CONTACT_WHELP;
    default: return CONTACT_OTHER;
    }
}

static void contact_personal(void) {
    SELF(Actor)->header.mode = FIELD_TASK_MODE_PERSONAL_ACTION;
    ACTOR_CLEAR_STEP();
    g_Game.current->u.field.mode.unsigned_value = GAME_PANEL_MODE_PERSONAL_ACTION;
}

MATCH bool Game_RequestPersonalAction(void) {
    if (!session_personal(contact_role(), g_PadStates[0].pressed & g_InputMasks[FIELD_INPUT_PERSONAL_ACTION],
                          g_GameRequestFlags & AREA_LOAD_FLAG_WORLD_MAP)) return 0;
    contact_personal();
    return 1;
}

MATCH bool Game_RequestRockKick(s32 walk_speed) {
    if (!session_kick(contact_role(), SELF(Actor)->direction & 1, (u8)walk_speed == FIELD_SPEED_RUN)) return 0;
    const s8 rock = Game_FindRockAhead();
    if (rock == -1) return 0;
    g_Game.current->u.field.mode.unsigned_value = GAME_PANEL_MODE_PERSONAL_ACTION;
    SELF(Actor)->param.value = (u8)rock;
    SELF(Actor)->header.mode = FIELD_TASK_MODE_PERSONAL_ACTION;
    SELF(Actor)->header.step = 1;
    SELF(Actor)->vars[0] = 0;
    return 1;
}

MATCH bool Game_RequestGarrPush(void) {
    const u8 elapsed = (u8)(SELF(Actor)->param.value + 1);
    const unsigned push = session_push(contact_role(), SELF(Actor)->direction & 1, elapsed);
    if (push == PUSH_NONE) return 0;
    SELF(Actor)->param.value = elapsed;
    if (push != PUSH_START) return 0;
    contact_personal();
    return 1;
}

static int contact_actor(unsigned saved, int adjust) {
    if (adjust) Area_TestCellCodeAhead(0x30);
    else SELF(Actor)->direction = (u8)saved;
    const u8 slot = (u8)Area_FindInteractTarget();
    if (slot == BYTE_MASK) return 0;
    const unsigned leader = g_Game.current->chr.character_id;
    const unsigned action = session_talk(g_Actors[slot].vars[3] != 9, g_GameRequestFlags & AREA_LOAD_FLAG_NO_ACTOR_SCRIPT,
                                         g_GameRequestFlags & AREA_LOAD_FLAG_WORLD_MAP,
                                         leader < CHAR_ID_SLOT_COUNT && contact_alternate[leader]);
    if (action == TALK_ROUTE) {
        g_Actors[slot].interaction_flags |= ACTOR_INTERACTION_SCRIPT_PENDING;
        Actor_RequestRoute(SELF(Actor)->direction);
        ACTOR_CLEAR_STEP();
        g_GameFlags |= GAME_FLAG_SCRIPT_ACTIVE;
    } else if (action != TALK_IGNORE) {
        if (action == TALK_DIRECT) Script_Request(SELF(Actor)->direction);
        if (action == TALK_ALTERNATE) Script_Request((SELF(Actor)->direction >> 1) + 0x34);
        g_Game.current->status.field.slot = slot;
        SELF(Actor)->header.mode = 0xB;
        ACTOR_CLEAR_STEP();
    }
    return 1;
}

static int contact_event(void) {
    if (!(u8)Area_TestCellCodeAhead(0x51) || !Game_ScenarioCall(SP_REF(u16, 0x0u), GAME_ENTITY_ENTRY_DATA)) return 0;
    Actor_RequestRoute(SELF(Actor)->direction);
    ACTOR_CLEAR_STEP();
    return 1;
}

static int contact_inspect(unsigned saved) {
    SELF(Actor)->direction = (u8)saved;
    if (!((u8)Area_TestCellCodeAhead(0x50) || (u8)Area_TestCellCodeAhead(0x53) ||
          (u8)Area_TestCellCodeAhead(0x55) || (u8)Area_TestCellCodeAhead(0x52))) return 0;
    Psx_ReturnZeroIfNullExamine(Actor_FindExamineRecord(), &SELF(Actor)->direction, (u8)saved);
    const u8 selector = ((TileRun*)Actor_FindExamineRecord())->flags & 15;
    if (selector != 8 && selector != SELF(Actor)->direction) {
        SELF(Actor)->direction = (u8)saved;
        return 0;
    }
    SELF(Actor)->header.mode = 7;
    ACTOR_CLEAR_STEP();
    return 1;
}

MATCH bool Game_RequestInteract(void) {
    return session_interact(g_Game.action_cooldown, g_PadStates[0].pressed & g_InputMasks[FIELD_INPUT_INTERACT],
                            SELF(Actor)->direction, contact_actor, contact_event, contact_inspect);
}
