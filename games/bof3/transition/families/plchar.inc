#ifndef BOF3_COMPAT_PLCHAR_HARNESS
  #include "menu/save_data.h"
  #include "session_forage.h"
  #include "plchar.h"

void Actor_EndRoute(void);
#endif

static void plchar_spawn_field_actor(u8 type, s32 x, s32 y, int linked) {
    u8 slot = Actor_FindFreeSpawned();
    if (slot != GAME_NONE) {
        PlCharSpawnMeta meta = session_plchar_spawn_meta(linked);
        g_SpawnedActors[slot].header.flags = ACTOR_FLAG_IN_USE;
        g_SpawnedActors[slot].type = 0x34;
        g_SpawnedActors[slot].header.mode = type;
        g_SpawnedActors[slot].pos.x.fixed = TO_COORD(x);
        g_SpawnedActors[slot].pos.y.fixed = TO_COORD(y);
        COORD_INT(g_SpawnedActors[slot].pos.z) =
            Area_HeightSample(g_SpawnedActors[slot].pos.x.fixed, g_SpawnedActors[slot].pos.y.fixed) + meta.z_offset;
        g_SpawnedActors[slot].link = meta.link;
    }
}

static void plchar_spawn_unlinked(u8 type, s32 x, s32 y) {
    plchar_spawn_field_actor(type, x, y, 0);
}

static void plchar_probe_facing_clearance(void) {
    s16 dist;
    s32 x;
    s32 y;

    SELF(Actor)->rotation = 1;
    x = SELF(Actor)->pos.x.fixed + g_FacingStepOffsets[FACING_RIGHT].x;
    y = SELF(Actor)->pos.y.fixed + g_FacingStepOffsets[FACING_RIGHT].y;
    dist = Area_HeightReadStep(x, y, FACING_RIGHT);
    if (session_plchar_step_too_high(g_ScratchPad.cells.bytes[0] != 0, dist) &&
        session_plchar_clearance_blocked(1, dist, COORD_INT(SELF(Actor)->pos.z), Area_HeightRead(x, y))) {
        SELF(Actor)->rotation = 0;
    }
    x = SELF(Actor)->pos.x.fixed + g_FacingStepOffsets[FACING_DOWN].x;
    y = SELF(Actor)->pos.y.fixed + g_FacingStepOffsets[FACING_DOWN].y;
    dist = Area_HeightReadStep(x, y, FACING_DOWN);
    if (session_plchar_step_too_high(g_ScratchPad.cells.bytes[0] != 0, dist) &&
        session_plchar_clearance_blocked(1, dist, COORD_INT(SELF(Actor)->pos.z), Area_HeightRead(x, y))) {
        SELF(Actor)->rotation = 0;
    }
}

static s32 plchar_check_facing_cell(void) {
    s32 cx = SELF(Actor)->pos.x.fixed + g_FacingStepOffsets[SELF(Actor)->direction].x * 2;
    s32 cy = SELF(Actor)->pos.y.fixed + g_FacingStepOffsets[SELF(Actor)->direction].y * 2;
    u8 hit = Actor_FindInRange(cx, cy, 0) != -1;
    if ((Area_CellGetCode(FIX_INT(cx), FIX_INT(cy)) & BYTE_MASK) == 0xF2) hit = 1;
    if ((cx & HALF_MASK) != 0) {
        if ((Area_CellGetCode((s16)(FIX_INT(cx) + 1), FIX_INT(cy)) & BYTE_MASK) == 0xF2) hit = 1;
    }
    if ((cy & HALF_MASK) != 0) {
        if ((Area_CellGetCode(FIX_INT(cx), (s16)(FIX_INT(cy) + 1)) & BYTE_MASK) == 0xF2) hit = 1;
    }
    return hit;
}

static s32 plchar_check_facing_blocked(void) {
    Actor* task = SELF(Actor);
    u8 direction = task->direction;
    s32 x = task->pos.x.fixed + g_FacingStepOffsets[direction].x * 2;
    s32 y = task->pos.y.fixed + g_FacingStepOffsets[direction].y * 2;
    u8 blocked = Actor_FindInRange(x, y, 0) != -1;
    if (Game_FindRockAhead() != -1) blocked = 1;
    if (session_plchar_cell_blocks_kick(Area_CellGetCode(FIX_INT(x), FIX_INT(y)))) blocked = 1;
    if ((x & HALF_MASK) != 0) {
        if (session_plchar_cell_blocks_kick(Area_CellGetCode((s16)(FIX_INT(x) + 1), FIX_INT(y)))) blocked = 1;
    }
    if ((y & HALF_MASK) != 0) {
        if (session_plchar_cell_blocks_kick(Area_CellGetCode(FIX_INT(x), (s16)(FIX_INT(y) + 1)))) blocked = 1;
    }
    return blocked;
}

static void plchar_snap_even_facing(s32 (*probe)(void)) {
    u8 direction = SELF(Actor)->direction;
    if ((direction & 1) == 0) {
        SELF(Actor)->direction = (direction - 1) & 7;
        if ((probe() & BYTE_MASK) == 0) {
            SELF(Actor)->direction = (SELF(Actor)->direction + 2) & 7;
            if ((probe() & BYTE_MASK) == 0) {
                SELF(Actor)->direction = (SELF(Actor)->direction - 2) & 7;
            }
        }
    }
}

static void plchar_walk_interact_start(int adult_height_check) {
    s16 dist;
    s32 x;
    s32 y;

    plchar_snap_even_facing(plchar_check_facing_cell);
    x = SELF(Actor)->pos.x.fixed + g_FacingStepOffsets[SELF(Actor)->direction].x;
    y = SELF(Actor)->pos.y.fixed + g_FacingStepOffsets[SELF(Actor)->direction].y;
    if (adult_height_check) {
        dist = (s16)(Area_HeightRead(x, y) - COORD_INT(SELF(Actor)->pos.z));
        Area_HeightReadStep(x, y, SELF(Actor)->direction);
    } else {
        dist = Area_HeightReadStep(x, y, SELF(Actor)->direction);
    }
    if (session_plchar_step_too_high(g_ScratchPad.cells.bytes[0] != 0, dist)) {
        Script_Request(session_plchar_facing_script_id(SELF(Actor)->direction, 0x46));
        SELF(Actor)->header.step++;
    } else {
        plchar_probe_facing_clearance();
        SND_PlaySectionSE(SELF(Actor)->script_section);
        Script_Request(session_plchar_facing_script_id(SELF(Actor)->direction, 0x42));
        SELF(Actor)->counter = 5;
    }
    SELF(Actor)->param.value = 0;
    SELF(Actor)->header.step++;
}

static void plchar_run_spawned_actor_turn(void) {
    if (SELF(Actor)->header.step == 0) {
        u8 slot;
        SELF(Actor)->direction = session_plchar_snap_odd_back(SELF(Actor)->direction);
        slot = Actor_FindFreeSpawned();
        SELF(Actor)->param.actor_slot = slot;
        if (SELF(Actor)->param.actor_slot != GAME_NONE) {
            g_SpawnedActors[SELF(Actor)->param.actor_slot].header.flags = ACTOR_FLAG_IN_USE;
            g_SpawnedActors[SELF(Actor)->param.actor_slot].type = 0x1B;
        }
        Script_Request(session_plchar_facing_script_id(SELF(Actor)->direction, 0x42));
        SND_PlaySectionSE(SELF(Actor)->script_section);
        SELF(Actor)->header.step++;
    } else if (SELF(Actor)->header.step == 1) {
        if (g_SpawnedActors[SELF(Actor)->param.actor_slot].header.flags == 0) {
            g_Game.current->u.field.mode.value = 0;
        }
        Script_AnimStepLoop();
    }
}

static s8 plchar_find_garr_actor_slot(void) {
    PartyMember* member = g_GameState;
    s32 direction;
    s32 i;
    s32 pos_x;
    s32 pos_y;

    if (member->chr.character_id != CHAR_ID_GARR) return -1;
    if ((member->status.field.flags.unsigned_value & 0x01) != 0) return -1;

    direction = SELF(Actor)->direction;
    pos_x = SELF(Actor)->pos.x.fixed + g_FacingStepOffsets[direction].x;
    pos_y = SELF(Actor)->pos.y.fixed + g_FacingStepOffsets[direction].y;

    for (i = 0; i < ACTOR_SLOT_COUNT; i++) {
        if (g_SpawnedActors[i].header.flags != 0 && g_SpawnedActors[i].type == ACTOR_TYPE_BLOCK) {
            if ((Actor_IsInRange(pos_x, pos_y, COORD_INT(SELF(Actor)->pos.z), 1, (Actor*)&g_SpawnedActors[i]) &
                 BYTE_MASK) != 0 &&
                (g_SpawnedActors[i].pos.x.fixed == SELF(Actor)->pos.x.fixed ||
                 g_SpawnedActors[i].pos.y.fixed == SELF(Actor)->pos.y.fixed)) {
                return (s8)i;
            }
        }
    }
    return -1;
}

static s32 plchar_follower_in_reach(u8 index) {
    s32 i;
    for (i = 1; i < g_PartySize; i++) {
        if (Actor_IsInRange(g_SpawnedActors[index].pos.x.fixed, g_SpawnedActors[index].pos.y.fixed,
                            COORD_INT(g_SpawnedActors[index].pos.z) + 0x200, 1, (Actor*)&g_Game.members[i])) {
            return 1;
        }
    }
    return 0;
}

static s32 plchar_check_facing_follower(u8 index) {
    s32 i;
    s32 x = g_SpawnedActors[index].pos.x.fixed + g_FacingStepOffsets[SELF(Actor)->direction].x * 2;
    s32 y = g_SpawnedActors[index].pos.y.fixed + g_FacingStepOffsets[SELF(Actor)->direction].y * 2;
    for (i = 1; i < g_PartySize; i++) {
        if (Actor_IsInRange(x, y, COORD_INT(g_SpawnedActors[index].pos.z), 1, (Actor*)&g_Game.members[i]) & BYTE_MASK) {
            return 1;
        }
    }
    return 0;
}

static void plchar_run_garr_field_task(void) {
    if (SELF(Actor)->header.step == 0) {
        u8 actor_slot = (u8)plchar_find_garr_actor_slot();
        if (actor_slot != GAME_NONE) {
            if ((plchar_follower_in_reach(actor_slot) & BYTE_MASK) == 0 &&
                (plchar_check_facing_follower(actor_slot) & BYTE_MASK) == 0) {
                g_SpawnedActors[actor_slot].link = 1;
                SND_PlaySectionSE(SELF(Actor)->script_section);
                Script_Request(SELF(Actor)->direction + 8);
                g_GameState->u.field.counter.unsigned_value = 2;
                g_GameFlags |= 0x1000;
                Area_RunWalk();
                SELF(Actor)->timer--;
                Actor_MovementUpdate();
                g_GameState->u.field.mode.unsigned_value = 1;
                SELF(Actor)->header.step++;
                return;
            }
        } else {
            s32 pos_x = SELF(Actor)->pos.x.fixed + g_FacingStepOffsets[SELF(Actor)->direction].x * 2;
            s32 pos_y = SELF(Actor)->pos.y.fixed + g_FacingStepOffsets[SELF(Actor)->direction].y * 2;
            if ((g_GameState->status.field.flags.unsigned_value & 0x01) == 0) {
                u8 other_slot = (u8)Actor_FindInRange(pos_x, pos_y, 1);
                if (other_slot != actor_slot) {
                    g_Actors[other_slot].interaction_flags |= ACTOR_INTERACTION_PENDING;
                }
            }
        }
        g_GameState->u.field.mode.unsigned_value = 0;
    } else if (SELF(Actor)->header.step == 1) {
        if (session_plchar_garr_pause(SELF(Actor)->timer) == PLCHAR_GARR_PAUSE_FINISH) {
            g_Game.current->u.field.mode.value = 0;
            g_GameFlags &= ~0x1000;
        } else {
            SELF(Actor)->timer--;
            Actor_MovementUpdate();
        }
        Script_AnimStepLoop();
    }
}

static void plchar_run_link_slot(void) {
    switch (SELF(Actor)->header.step) {
    case 0:
        SELF(Actor)->direction = session_plchar_snap_odd_back(SELF(Actor)->direction);
        plchar_probe_facing_clearance();
        Script_Request(session_plchar_facing_script_id(SELF(Actor)->direction, 0x42));
        SELF(Actor)->header.step++;
        break;
    case 1:
        Script_AnimStepLoop();
        if (SELF(Actor)->script_pc == 10) {
            SELF(Actor)->param.actor_slot = Actor_FindFreeSpawned();
            if (SELF(Actor)->param.actor_slot != GAME_NONE) {
                g_SpawnedActors[SELF(Actor)->param.actor_slot].header.flags = ACTOR_FLAG_IN_USE;
                g_SpawnedActors[SELF(Actor)->param.actor_slot].type = ACTOR_TYPE_FACING_CHECK;
            }
            SND_PlaySectionSE(SELF(Actor)->script_section);
            SELF(Actor)->option_flags = 0;
            SELF(Actor)->header.step++;
        }
        break;
    case 2: {
        int anim_done = (Script_AnimStepOnce() & BYTE_MASK) != 0;
        int slot_free = 0;
        uint8_t action;
        if (SELF(Actor)->option_flags == 0 && anim_done) {
            slot_free = g_SpawnedActors[SELF(Actor)->param.actor_slot].header.flags == 0;
        }
        action = session_plchar_link_poll(SELF(Actor)->option_flags, anim_done, slot_free);
        if (action == PLCHAR_LINK_POLL_REQUEST_FACING) {
            Script_Request(SELF(Actor)->direction);
            SELF(Actor)->option_flags = 0;
        } else if (action == PLCHAR_LINK_POLL_FINISH) {
            SELF(Actor)->rotation = 0;
            g_Game.current->u.field.mode.value = 0;
        }
        break;
    }
    default:
        break;
    }
}

static s32 plchar_spawn_linked_from_cell(s16 x, s16 y) {
    s32 cell = Area_CellGetCode(x, y);
    uint8_t kind = session_plchar_classify_kick_cell(cell);
    if (kind == PLCHAR_KICK_CELL_DEBRIS) {
        plchar_spawn_field_actor(0, x, y, 1);
        if (session_plchar_kick_debris_bonus(RANDOM_MASK(7))) {
            plchar_spawn_field_actor(4, x, y, 1);
        }
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 11));
        return 1;
    }
    if (kind == PLCHAR_KICK_CELL_BERRY_TREE) {
        uint8_t outcome;
        plchar_spawn_field_actor(0, x, y, 1);
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 11));
        outcome = session_plchar_kick_berry_outcome(RANDOM_MASK(0xF));
        if (outcome == PLCHAR_BERRY_FOUND) {
            s32 i;
            u8* record;
            plchar_spawn_field_actor(3, x, y, 1);
            record = Item_GetRecord(ITEM_CATEGORY_ITEM, ITEM_BERRIES);
            for (i = 0; i < 12; i++) g_TextVariables[0][i] = record[i];
            g_TextVariableNameEnd[0] = 0;
            if (Item_Add(ITEM_CATEGORY_ITEM, ITEM_BERRIES,
                         HOOK_VALUE(HOOK_REWARD_ITEM_COUNT, 1, SOURCE_FORAGE, ITEM_CATEGORY_ITEM, ITEM_BERRIES), 0) &
                BYTE_MASK) {
                SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 6));
                UI_MessageRequest(MSG_SYSTEM_FOUND_ITEM);
            } else {
                UI_MessageRequest(MSG_SYSTEM_FOUND_ITEM_NO_ROOM);
            }
            SELF(Actor)->param.value = 2;
        } else if (outcome == PLCHAR_BERRY_CATERPILLAR) {
            plchar_spawn_field_actor(2, x, y, 1);
            Party_FlashDamage(PARTY_DAMAGE_COLOR_RED);
            Char_HPLose(1, g_Game.current->chr.character_id);
            UI_MessageRequest(MSG_SYSTEM_STUNG_BY_CATERPILLAR);
            g_GameRequest = GAME_REQUEST_MESSAGE;
            SELF(Actor)->param.value = 1;
        }
        g_GameRequest = GAME_REQUEST_MESSAGE;
        return 1;
    }
    return 0;
}

static void plchar_run_personal_kick(PlCharActionMeta meta) {
    if (SELF(Actor)->header.step == 0) {
        switch (SELF(Actor)->vars[0]) {
        case 0:
            plchar_snap_even_facing(plchar_check_facing_blocked);
            if (meta.has_clearance_check) {
                plchar_probe_facing_clearance();
            } else {
                SND_PlaySectionSE(SELF(Actor)->script_section);
            }
            Script_Request(session_plchar_facing_script_id(SELF(Actor)->direction, 0x42) & BYTE_MASK);
            SELF(Actor)->param.value = 0;
            if (!meta.has_clearance_check) SELF(Actor)->vars[3] = 0;
            SELF(Actor)->counter = meta.windup_ticks;
            SELF(Actor)->vars[0] = 1;
            break;
        case 1:
            if (SELF(Actor)->counter != 0) {
                SELF(Actor)->counter--;
                if (SELF(Actor)->counter == 0) {
                    s8 slot;
                    if (meta.has_cue) SND_PlaySectionSE(SELF(Actor)->script_section);
                    slot = Game_FindRockAhead();
                    if (slot != -1) {
                        u8 direction;
                        if (meta.has_cue) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 11));
                        direction = SELF(Actor)->direction;
                        g_SpawnedActors[slot].counter = 1;
                        g_SpawnedActors[slot].direction = direction;
                        if (!meta.has_cue) SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 11));
                        SELF(Actor)->vars[3] = (u8)slot;
                        SELF(Actor)->vars[0]++;
                    } else {
                        s32 x = SELF(Actor)->pos.x.fixed + g_FacingStepOffsets[SELF(Actor)->direction].x * 2;
                        s32 y = SELF(Actor)->pos.y.fixed + g_FacingStepOffsets[SELF(Actor)->direction].y * 2;
                        s32 hit = Actor_FindInRange(x, y, 0);
                        s32 cell_x;
                        s32 cell_y;
                        if (hit != slot) {
                            g_Actors[hit].interaction_flags |= ACTOR_INTERACTION_PENDING;
                            SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 11));
                        }
                        cell_x = FIX_INT(x);
                        cell_y = FIX_INT(y);
                        hit = plchar_spawn_linked_from_cell((s16)cell_x, (s16)cell_y);
                        if ((hit & BYTE_MASK) == 0 && (x & HALF_MASK) != 0) {
                            hit = plchar_spawn_linked_from_cell((s16)(cell_x + 1), (s16)cell_y);
                        }
                        if ((hit & BYTE_MASK) == 0 && (y & HALF_MASK) != 0) {
                            plchar_spawn_linked_from_cell((s16)cell_x, (s16)(cell_y + 1));
                        }
                    }
                    SELF(Actor)->vars[0]++;
                }
            }
            Script_AnimStepOnce();
            break;
        case 2: {
            PlCharPaletteStepResult pal = session_plchar_palette_step(SELF(Actor)->param.value);
            u8 done = 0;
            if (pal.load_palette) {
                GFX_PaletteLoad((SELF(Actor)->vars[2] << 6) + GAME_PALETTE_STAGE, 0);
                SELF(Actor)->param.value = pal.next_param;
            }
            if (pal.action == PLCHAR_PALETTE_STEP_ONCE_DONE) {
                if (Script_AnimStepOnce() & BYTE_MASK) done = 1;
            } else {
                if (pal.action == PLCHAR_PALETTE_STEP_ONCE_SELECT) {
                    if (Script_AnimStepOnce() & BYTE_MASK) {
                        Script_Select(SELF(Actor)->direction);
                        SELF(Actor)->param.value = 3;
                    }
                } else {
                    Script_AnimStepLoop();
                }
                if (g_GameRequest == GAME_REQUEST_IDLE) done = 1;
            }
            if (done & BYTE_MASK) {
                SELF(Actor)->rotation = 0;
                g_Game.current->u.field.mode.value = 0;
            }
            break;
        }
        case 3:
            if (Script_AnimStepOnce() & BYTE_MASK) {
                Script_Select(SELF(Actor)->direction);
                SELF(Actor)->vars[0]++;
            }
            break;
        case 4: {
            Actor* actor = SELF(Actor);
            if ((g_SpawnedActors[actor->vars[3]].header.flags == 0 ||
                 g_SpawnedActors[actor->vars[3]].header.mode == 1) &&
                g_AreaCameraMoving == 0) {
                actor->vars[3] = 0;
                SELF(Actor)->vars[0] -= 2;
            }
            break;
        }
        default:
            break;
        }
    } else if (SELF(Actor)->header.step == 1) {
        switch (SELF(Actor)->vars[0]) {
        case 0:
            if (meta.has_clearance_check) {
                plchar_probe_facing_clearance();
            } else {
                SND_PlaySectionSE(SELF(Actor)->script_section);
            }
            Script_Request(session_plchar_facing_script_id(SELF(Actor)->direction, 0x42) & BYTE_MASK);
            SELF(Actor)->counter = meta.windup_ticks;
            SELF(Actor)->vars[0] = 1;
            break;
        case 1: {
            int anim_done = (Script_AnimStepOnce() & BYTE_MASK) != 0;
            uint8_t rel = session_plchar_release_spawned(anim_done, SELF(Actor)->counter);
            if (rel == PLCHAR_RELEASE_FINISH_ANIM) {
                Script_Request(SELF(Actor)->direction);
                SELF(Actor)->vars[0] = 2;
                return;
            }
            if (SELF(Actor)->counter != 0) {
                SELF(Actor)->counter--;
                if (rel == PLCHAR_RELEASE_TRIGGER) {
                    if (meta.has_cue) SND_PlaySectionSE(SELF(Actor)->script_section);
                    g_SpawnedActors[SELF(Actor)->param.actor_slot].direction = SELF(Actor)->direction;
                    if (SELF(Actor)->option_flags == 0) SELF(Actor)->option_flags = ACTOR_OPT_HIDDEN_ON_SPAWN;
                    g_SpawnedActors[SELF(Actor)->param.actor_slot].counter = SELF(Actor)->option_flags;
                    SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 11));
                }
            }
            break;
        }
        case 2: {
            Actor* work = SELF(Actor);
            if ((g_SpawnedActors[work->param.actor_slot].header.flags == 0 ||
                 g_SpawnedActors[work->param.actor_slot].header.mode == 1) &&
                g_AreaCameraMoving == 0) {
                if (meta.clear_rotation_on_unused) work->rotation = 0;
                g_Game.current->u.field.mode.value = 0;
            }
            Script_AnimStepLoop();
            break;
        }
        default:
            break;
        }
    }
}

void bof3_plchar_route_mode(unsigned overlay_index) {
    uint8_t form = session_plchar_form(overlay_index, SELF(Actor)->script_section);
    PlCharRouteMeta meta = session_plchar_route_meta(form);
    if (meta.kind == PLCHAR_ROUTE_CLEAR) {
        g_Game.current->u.field.mode.value = 0;
        return;
    }
    switch (SELF(Actor)->header.step) {
    case 0: {
        int cedar_flag = 0;
        unsigned party_count = 0;
        int is_shop = 0;
        PlCharTurnStartResult start;
        if (meta.kind == PLCHAR_ROUTE_RYU_CHILD) {
            cedar_flag = SYS_TestFlag(g_SaveData.scene_flag_rows[SCENARIO_CEDAR_WOODS], 0x16) != 0;
            if (cedar_flag) {
                party_count = Party_CountOrder(PARTY_ORDER_FIELD);
                is_shop = (g_GameArea.request_flags & AREA_LOAD_FLAG_SHOP) != 0;
            }
        }
        start = session_plchar_start_turn(form, SELF(Actor)->direction, g_ScenarioState.scenario_id, cedar_flag,
                                          party_count, is_shop);
        if (start.clear_mode) {
            g_Game.current->u.field.mode.value = 0;
            return;
        }
        if (meta.kind == PLCHAR_ROUTE_RYU_CHILD) {
            SELF(Actor)->vars[1] = start.arrival_script == 0x52 ? 0x50 : start.arrival_script;
        }
        SELF(Actor)->param.turn_delta = (s8)Actor_GetTurnStep(start.target_facing);
        SELF(Actor)->vars[0] = start.target_facing;
        if (meta.kind == PLCHAR_ROUTE_RYU_CHILD) SELF(Actor)->vars[1] = start.arrival_script;
        SELF(Actor)->timer = start.timer;
        SELF(Actor)->header.step++;
        break;
    }
    case 1: {
        PlCharTurnStepResult step =
            session_plchar_advance_turn(form, SELF(Actor)->direction, SELF(Actor)->vars[0], SELF(Actor)->timer,
                                        SELF(Actor)->param.turn_delta, SELF(Actor)->vars[1]);
        SELF(Actor)->direction = step.direction;
        SELF(Actor)->timer = step.timer;
        switch (step.action) {
        case PLCHAR_TURN_ROTATE:
        case PLCHAR_TURN_REQUEST_SCRIPT:
            Script_Request(step.script);
            break;
        case PLCHAR_TURN_BEGIN_SCRIPT:
            Script_Begin(step.script, step.begin_code);
            break;
        case PLCHAR_TURN_SELECT_SCRIPT:
            Script_Select(step.script);
            break;
        case PLCHAR_TURN_WAIT:
        case PLCHAR_TURN_ADVANCE_ONLY:
        default:
            break;
        }
        if (step.advance_step) SELF(Actor)->header.step++;
        break;
    }
    case 2:
        if (meta.finish == PLCHAR_FINISH_LOOP_ANIM) {
            Script_AnimStepLoop();
        } else {
            Actor_EndRoute();
        }
        break;
    default:
        break;
    }
}

void bof3_plchar_character_mode(unsigned overlay_index) {
    uint8_t form = session_plchar_form(overlay_index, SELF(Actor)->script_section);
    PlCharActionMeta meta = session_plchar_action_meta(form);
    switch (meta.kind) {
    case PLCHAR_ACTION_CLEAR:
        g_Game.current->u.field.mode.value = 0;
        break;
    case PLCHAR_ACTION_WALK_INTERACT:
        if (SELF(Actor)->header.step == 0) {
            plchar_walk_interact_start(meta.adult_height_check);
        } else if (SELF(Actor)->header.step < 3) {
            party_forage(SELF(Actor)->header.step, meta.cue_scale, plchar_spawn_unlinked);
        }
        break;
    case PLCHAR_ACTION_SPAWNED_ACTOR_TURN:
        plchar_run_spawned_actor_turn();
        break;
    case PLCHAR_ACTION_GARR_FIELD_TASK:
        plchar_run_garr_field_task();
        break;
    case PLCHAR_ACTION_LINK_SLOT:
        plchar_run_link_slot();
        break;
    case PLCHAR_ACTION_PERSONAL_KICK:
        plchar_run_personal_kick(meta);
        break;
    default:
        break;
    }
}
