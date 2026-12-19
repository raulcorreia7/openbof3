#include "session_forage.h"

int party_forage_cell(s16 x, s16 y, unsigned scale, ForageSpawn spawn) {
    unsigned code = Area_CellGetCode(x, y) & BYTE_MASK;
    if (code == 0xf2) {
        // The probe and the spawn both check slot availability.
        if ((Actor_FindFreeSpawned() & BYTE_MASK) != GAME_NONE) {
            unsigned coins;
            spawn(0, x, y);
            coins = session_forage_coins(RANDOM_MASK(0xf));
            if (coins) {
                if ((g_GameArea.request_flags & 6) && !RANDOM_MASK(3)) coins *= scale;
                Game_RewardZenny(HOOK_VALUE(HOOK_REWARD_ZENNY, coins & BYTE_MASK, SOURCE_PICKUP));
                spawn(1, x, y);
            }
            SELF(Actor)->param.value = 1;
        }
    } else if (code == 0xf8) {
        unsigned i;
        u8* record;
        spawn(0, x, y);
        record = Item_GetRecord(ITEM_CATEGORY_ITEM, ITEM_HORSERADISH);
        for (i = 0; i < 12; ++i) g_TextVariables[0][i] = record[i];
        g_TextVariableNameEnd[0] = 0;
        if (Item_Add(ITEM_CATEGORY_ITEM, ITEM_HORSERADISH,
                     HOOK_VALUE(HOOK_REWARD_ITEM_COUNT, session_forage_quantity(), SOURCE_FORAGE,
                                ITEM_CATEGORY_ITEM, ITEM_HORSERADISH), 0) & BYTE_MASK) {
            SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 6));
            UI_MessageRequest(MSG_SYSTEM_FOUND_ITEM);
        } else {
            UI_MessageRequest(MSG_SYSTEM_FOUND_ITEM_NO_ROOM);
        }
        g_GameRequest = GAME_REQUEST_MESSAGE;
        SELF(Actor)->param.value = 1;
    } else {
        return 0;
    }
    Area_CellClear(x, y);
    return 1;
}

static void forage_probe(unsigned scale, ForageSpawn spawn) {
    const Offset2 facing = g_FacingStepOffsets[SELF(Actor)->direction];
    const s32 x = (s32)((u32)SELF(Actor)->pos.x.fixed + (u32)facing.x * 2);
    const s32 y = (s32)((u32)SELF(Actor)->pos.y.fixed + (u32)facing.y * 2);
    const s32 hit = Actor_FindInRange(x, y, 0);
    if (hit != -1) g_Actors[hit].interaction_flags |= ACTOR_INTERACTION_PENDING;
    session_forage_probe(x, y, scale, spawn);
}

void party_forage(unsigned step, unsigned scale, ForageSpawn spawn) {
    unsigned action = session_forage_action(step, SELF(Actor)->counter, SELF(Actor)->param.value);
    switch (action) {
    case FORAGE_WIND_UP:
    case FORAGE_PROBE:
        --SELF(Actor)->counter;
        if (action == FORAGE_PROBE) {
            forage_probe(scale, spawn);
            ++SELF(Actor)->header.step;
        }
        Script_AnimStepOnce();
        return;
    case FORAGE_SELECT:
        if (Script_AnimStepOnce() & BYTE_MASK) {
            Script_Select(SELF(Actor)->direction);
            SELF(Actor)->param.value = 2;
        }
        return;
    case FORAGE_FINISH:
        if (!(Script_AnimStepOnce() & BYTE_MASK)) return;
        break;
    case FORAGE_WAIT:
        Script_AnimStepLoop();
        if (g_GameRequest != GAME_REQUEST_IDLE) return;
        break;
    }
    SELF(Actor)->rotation = 0;
    g_Game.current->u.field.mode.unsigned_value = 0;
}
