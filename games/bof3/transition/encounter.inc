#include "session_pace.h"
#include "session_encounter.h"

// All area lists share one array. A gap in one area can reach a later
// catch-all rectangle, so the bound is the end of storage, not the next list.
extern StoredEncounterZone g_AreaEncounterZones[MAP_ZONE_COUNT];
MATCH u8* Area_EncounterFindZoneOf(s32 map_x, s32 map_y, s32 table_index) {
    static const EncounterZone missing = {0};
    const unsigned area = table_index & HALF_MASK;
    if (area >= AREA_COUNT) return (u8*)&missing;
    StoredEncounterZone* rows = g_EncounterZones[area];
    const unsigned count = (unsigned)(g_AreaEncounterZones + MAP_ZONE_COUNT - rows);
    const unsigned offset =
        session_encounter_find((const u8*)rows, count, sizeof(*rows), map_x & BYTE_MASK, map_y & BYTE_MASK);
    return offset < count ? (u8*)&rows[offset] : (u8*)&missing;
}

enum {
    ENCOUNTER_DISABLED = 1 << 5,
    ENCOUNTER_RUN_RATE = 4,
    ENCOUNTER_ROLL_MASK = 31,
    ENCOUNTER_BUILD_MODE = 4,
    ENCOUNTER_CORNER_CODE = 0x10
};

static unsigned encounter_rate(void) {
    const EncounterZone* zone = (const EncounterZone*)Area_EncounterFindZoneOf(
        COORD_INT(g_Game.members[0].pos.x), COORD_INT(g_Game.members[0].pos.y), g_GameArea.area_id);
    return zone->rate;
}

unsigned encounter_random(void) {
    return (u32)rand() & ENCOUNTER_ROLL_MASK;
}

unsigned encounter_party_size(void) {
    const unsigned count = Party_CountOrder(PARTY_ORDER_FIELD);
    return count <= PARTY_SLOT_COUNT ? count : PARTY_SLOT_COUNT;
}

int encounter_equipped(unsigned slot, int mantle) {
    return slot < PARTY_SLOT_COUNT && (Char_CountEquipped(g_Game.members[slot].character_index, EQUIP_GROUP_ACCESSORY,
                                                          mantle ? ACCESSORY_HOLY_MANTLE : ACCESSORY_BELL_COLLAR) &
                                       BYTE_MASK);
}

MATCH void Area_EncounterRollThreshold(u32 keep_armed) {
    if (g_Game.flags & ENCOUNTER_DISABLED) {
        session_threshold_set(0);
        return;
    }
    const unsigned index = 2 * encounter_rate();
    if (index + 1 >= ENCOUNTER_STEP_THRESHOLD_COUNT) {
        session_threshold_set(0);
        return;
    }
    session_threshold_set(session_encounter_arm(s_EncounterStepThresholds[index], s_EncounterStepThresholds[index + 1],
                                                session_threshold(), keep_armed & BYTE_MASK));
}

static s32 encounter_clearance(void) {
    Actor* saved = SELF(Actor);
    u8 ok = (u8)Area_EncounterBuild(ENCOUNTER_BUILD_MODE, 0);
    SELF_SET(saved);
    unsigned i;
    for (i = 0; ok && i < g_Game.party_size; ++i) {
        if (i >= AREA_FORMATION_PARTY_COUNT || i >= PARTY_SLOT_COUNT) return 0;
        const unsigned id = g_SaveData.party.order[PARTY_ORDER_BATTLE][i];
        if (id >= CHAR_ID_SLOT_COUNT) return 0;
        ok = Area_CellTestCorners(g_AreaEncounterPlacement.party[i].x.fixed, g_AreaEncounterPlacement.party[i].y.fixed,
                                  g_CharFootprintFlags[id], ENCOUNTER_CORNER_CODE, 1);
    }
    return ok;
}

MATCH s32 Area_EncounterCanStart(void) {
    HOOK_FUNC(HOOK_FUNC_AREA_ENCOUNTER_CAN_RUN, s32);
    if (g_Game.flags & ENCOUNTER_DISABLED) session_threshold_set(0);
    if (!encounter_rate()) session_threshold_set(0);
    const unsigned armed = session_threshold();
    if (!armed) return 0;
    const unsigned distance = session_encounter_distance(
        session_steps(), g_Game.members[0].u.field.counter.unsigned_value >= ENCOUNTER_RUN_RATE);
    const unsigned threshold = HOOK_VALUE(HOOK_ENCOUNTER, armed, distance);
    unsigned i;
    if (g_Game.party_size > PARTY_SLOT_COUNT) return 0;
    for (i = 0; i < g_Game.party_size; ++i) {
        if (g_Game.members[i].header.flags & ACTOR_FLAG_HIDDEN) break;
    }
    const unsigned route =
        session_encounter_route(distance, threshold, g_SysDrawTime,
                                g_Game.members[0].status.field.flags.unsigned_value & AREA_LOAD_FLAG_WORLD_MAP,
                                g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP, i != g_Game.party_size);
    if (route == ENCOUNTER_FIELD) return encounter_clearance();
    if (route != ENCOUNTER_WORLD) return 0;
    const Actor* actor = SELF(Actor);
    const u32 x = (u32)actor->pos.x.fixed + (u32)actor->vel.x * actor->timer;
    const u32 y = (u32)actor->pos.y.fixed + (u32)actor->vel.y * actor->timer;
    return !(AREA_CELL_CODE_S16(FIX_INT(x), FIX_INT(y)) & BYTE_MASK);
}
