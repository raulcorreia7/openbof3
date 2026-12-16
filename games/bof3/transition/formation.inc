#include "session_formation.h"

#include <stddef.h>

enum {
    FORMATION_ROWS = 8,
    FORMATION_TYPES = (PSX_ARENA_AREA_WORK - PSX_ARENA_ENCOUNTER - FORMATION_ROWS * ENCOUNTER_STRIDE) / ENEMY_STRIDE,
    FORMATION_PARTY_HEIGHT = 32
};

unsigned formation_row_count(void) {
    return HOOK_TABLE_COUNT(formations, FORMATION_ROWS);
}

static int formation_wide(unsigned id) {
    return id == CHAR_ID_GARR || id == CHAR_ID_PECO;
}
int formation_large(unsigned slot) {
    return g_EncounterPartySlots[slot].key;
}
int formation_occupied(int enemy, unsigned slot) {
    return enemy ? g_EncounterEnemies[slot].active : g_EncounterPartySlots[slot].active;
}

int formation_separated(int enemy, struct FormationPoint at, unsigned reach, unsigned other) {
    if (enemy) {
        const EncounterEnemy* peer = &g_EncounterEnemies[other];
        return Area_IsWithinReach(at.x, at.y, peer->pos.x, peer->pos.y, (u8)reach, ENCOUNTER_ENEMIES[peer->id].reach) &
               BYTE_MASK;
    }
    const FormationPos* peer = &g_AreaEncounterPlacement.party[other];
    return Area_IsWithinReach(at.x, at.y, peer->x.fixed, peer->y.fixed, (u8)reach, g_EncounterPartySlots[other].key) &
           BYTE_MASK;
}

void formation_party_write(unsigned slot, struct FormationPoint at) {
    g_AreaEncounterPlacement.party[slot].x.fixed = at.x;
    g_AreaEncounterPlacement.party[slot].y.fixed = at.y;
}

int formation_party_probe(unsigned slot, struct FormationPoint at) {
    if (!(Area_CanWalkBetween(FIX_INT(g_EncounterOriginX), FIX_INT(g_EncounterOriginY), FIX_INT(at.x), FIX_INT(at.y)) &
          BYTE_MASK))
        return 0;
    const unsigned key = g_EncounterPartySlots[slot].key;
    SELF(Actor)->pos.z.fixed = (s32)TO_COORD((u32)Area_HeightSample(at.x, at.y));
    return (Area_CheckReach(at.x, at.y, key) & BYTE_MASK) && Actor_FindInRange(at.x, at.y, key) == -1;
}

struct FormationPoint formation_spiral(unsigned probe) {
    const int x = s_EncounterSpawnOffsets[probe].x;
    const int y = s_EncounterSpawnOffsets[probe].y;
    return (struct FormationPoint){x, y};
}

int formation_enemy_probe(unsigned slot, struct FormationPoint at, unsigned reach) {
    g_EncounterEnemies[slot].pos.x = at.x;
    g_EncounterEnemies[slot].pos.y = at.y;
    return Area_CheckReach(at.x, at.y, reach) & BYTE_MASK;
}

static void formation_nudge(void) {
    unsigned i;
    s32 x = g_EncounterOriginX, y = g_EncounterOriginY;
    for (i = 0; i < ARRAY_COUNT(s_EncounterOriginNudges); ++i) {
        x = (s32)((u32)g_EncounterOriginX + (u32)s_EncounterOriginNudges[i].x);
        y = (s32)((u32)g_EncounterOriginY + (u32)s_EncounterOriginNudges[i].y);
        // The build tests a diagonal start cell, using origin Y on both axes.
        const s16 from = FIX_INT(g_EncounterOriginY);
        if ((Area_CheckReach(x, y, 1) & BYTE_MASK) &&
            (Area_CanWalkBetween(from, from, FIX_INT(x), FIX_INT(y)) & BYTE_MASK))
            break;
    }
    g_EncounterOriginX = x;
    g_EncounterOriginY = y;
}

static struct FormationPoint formation_origin(void) {
    return (struct FormationPoint){g_EncounterOriginX, g_EncounterOriginY};
}

static int formation_party(void) {
    unsigned i;
    const unsigned mode = g_SaveData.party.formation;
    const unsigned count = Party_CountOrder(PARTY_ORDER_BATTLE) & BYTE_MASK;
    if (count > PARTY_SLOT_COUNT) return 0;
    for (i = 0; i < PARTY_SLOT_COUNT; ++i) {
        const unsigned id = g_SaveData.party.order[PARTY_ORDER_BATTLE][i];
        if (i < count && id >= CHAR_ID_SLOT_COUNT) return 0;
        s_PartySlotOrder[i] = (u8)i;
        g_EncounterPartySlots[i].active = 0;
        g_EncounterPartySlots[i].key = id < CHAR_ID_SLOT_COUNT && formation_wide(g_CharSlot[id]);
    }
    if (session_formation_order(s_PartySlotOrder, count)) formation_nudge();
    for (i = 0; i < count; ++i) {
        const unsigned slot = s_PartySlotOrder[i];
        const unsigned row = (count - 1) * (count - 1) + mode;
        if (row >= FORMATION_COUNT) return 0;
        const Offset2 off = g_FormationPartyOffsets[row * PARTY_SLOT_COUNT + slot];
        const struct FormationPoint offset = {off.x, off.y};
        const unsigned flip = RANDOM_MASK(1);
        if (!session_formation_party(slot, formation_origin(), offset, g_EncounterScrollDir, flip, PARTY_SLOT_COUNT))
            return 0;
        g_EncounterPartySlots[slot].active = 1;
    }
    return 1;
}

static int formation_enemies(void) {
    unsigned i;
    const unsigned n = g_EncounterRolledEnemyCount;
    g_EncounterPlacedEnemyCount = 0;
    for (i = 0; i < ENCOUNTER_ENEMY_COUNT; ++i) {
        EncounterEnemy* entry = &g_EncounterEnemies[i];
        if (!entry->active) continue;
        const unsigned row = g_EncounterPlacedEnemyCount + n * (n - 1) / 2;
        if (row >= ARRAY_COUNT(s_EncounterEnemyOffsets)) return 0;
        const Offset2 off = s_EncounterEnemyOffsets[row];
        const struct FormationPoint offset = {off.x, off.y};
        const unsigned reach = ENCOUNTER_ENEMIES[entry->id].reach;
        if (session_formation_enemy(i, formation_origin(), offset, g_EncounterScrollDir, ENTITY_SPAWN_SEARCH_COUNT,
                                    reach))
            ++g_EncounterPlacedEnemyCount;
        else
            entry->active = 0;
    }
    return g_EncounterPlacedEnemyCount != 0;
}

static int formation_paths(void) {
    unsigned i;
    g_EncounterPlacedEnemyCount = 0;
    for (i = 0; i < ENCOUNTER_ENEMY_COUNT; ++i) {
        EncounterEnemy* e = &g_EncounterEnemies[i];
        if (!e->active) continue;
        unsigned reached = 0;
        unsigned j;
        for (j = 0; j < (Party_CountOrder(PARTY_ORDER_BATTLE) & BYTE_MASK); ++j) {
            if (j >= PARTY_SLOT_COUNT) return 0;
            const FormationPos* p = &g_AreaEncounterPlacement.party[j];
            if (Area_CanWalkBetween(COORD_INT(p->x), COORD_INT(p->y), FIX_INT(e->pos.x), FIX_INT(e->pos.y)) &
                BYTE_MASK) {
                ++g_EncounterPlacedEnemyCount;
                reached = 1;
                break;
            }
        }
        e->active = (u8)reached;
    }
    return g_EncounterPlacedEnemyCount != 0;
}

static int formation_visible(void) {
    unsigned i;
    for (i = 0; i < (Party_CountOrder(PARTY_ORDER_BATTLE) & BYTE_MASK); ++i) {
        if (i >= PARTY_SLOT_COUNT) return 0;
        const FormationPos* p = &g_AreaEncounterPlacement.party[i];
        const unsigned id = g_SaveData.party.order[PARTY_ORDER_BATTLE][i];
        if (!(Area_IsFootprintOnScreen(p->x.fixed, p->y.fixed, formation_wide(id), FORMATION_PARTY_HEIGHT) & BYTE_MASK))
            return 0;
    }
    for (i = 0; i < ENCOUNTER_ENEMY_COUNT; ++i) {
        EncounterEnemy* e = &g_EncounterEnemies[i];
        if (!e->active) continue;
        if (!(Area_IsFootprintOnScreen(e->pos.x, e->pos.y, ENCOUNTER_ENEMIES[e->id].reach,
                                       ENCOUNTER_ENEMIES[e->id].height) &
              BYTE_MASK)) {
            e->active = 0;
            --g_EncounterPlacedEnemyCount;
        }
    }
    return g_EncounterPlacedEnemyCount != 0;
}

MATCH s32 Area_EncounterBuild(u8 work_mode, s32 work_index) {
    unsigned i;
    HOOK_FUNC(HOOK_FUNC_AREA_ENCOUNTER_BUILD, s32, work_mode, work_index);
    SELF_SET(&g_EncounterBuildActor);
    g_EncounterScrollDir = work_mode < 4 ? work_mode : (g_EncounterScrollDir + 1) & 3;
    if (!(work_index & BYTE_MASK)) {
        g_EncounterOriginX = g_AreaCamera.scroll_x.fixed & -COORD_HALF;
        g_EncounterOriginY = g_AreaCamera.scroll_y.fixed & -COORD_HALF;
    }
    // The destination table hook runs before the draw, the weight table hook after it.
    EncounterFormation* table = ENCOUNTER_FORMATIONS;
    const unsigned draw = (unsigned)rand();
    const unsigned pick = session_formation_pick(draw, (const u8*)ENCOUNTER_FORMATIONS, sizeof(EncounterFormation),
                                                 offsetof(EncounterFormation, weight));
    if (pick > BYTE_MASK) return 0;
    g_EncounterFormation = PSX_PACK_ADDR(&table[pick]);
    const EncounterFormation* formation = PSX_UNPACK_ADDR(EncounterFormation, g_EncounterFormation);
    unsigned rolled = 0;
    for (i = 0; i < ENCOUNTER_ENEMY_COUNT; ++i) {
        EncounterEnemy* e = &g_EncounterEnemies[i];
        e->id = formation->enemies[i];
        if (e->id != GAME_NONE && e->id >= FORMATION_TYPES) return 0;
        e->active = e->id != GAME_NONE && session_formation_spawn(s_EncounterSpawnChances[i], (unsigned)rand());
        rolled += e->active;
    }
    g_EncounterRolledEnemyCount = (u8)rolled;
    if (!rolled) return 0;
    g_Battle.scroll_dir = g_EncounterScrollDir;
    const int placed = formation_party() && formation_enemies() && formation_paths();
    // Camera checks also run when a party or enemy probe failed.
    PushMatrix();
    Camera_SetEncounter(g_EncounterScrollDir);
    const int visible = formation_visible();
    PopMatrix();
    return placed && visible;
}
