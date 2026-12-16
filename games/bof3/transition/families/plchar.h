#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PLCHAR_ROUTE_CLEAR = 0, PLCHAR_ROUTE_TURN = 1, PLCHAR_ROUTE_RYU_CHILD = 2, PLCHAR_ROUTE_RYU_ADULT = 3 };

enum { PLCHAR_FINISH_END_ROUTE = 0, PLCHAR_FINISH_LOOP_ANIM = 1 };

enum {
    PLCHAR_ACTION_CLEAR = 0,
    PLCHAR_ACTION_WALK_INTERACT = 1,
    PLCHAR_ACTION_SPAWNED_ACTOR_TURN = 2,
    PLCHAR_ACTION_GARR_FIELD_TASK = 3,
    PLCHAR_ACTION_LINK_SLOT = 4,
    PLCHAR_ACTION_PERSONAL_KICK = 5
};

enum {
    PLCHAR_TURN_WAIT = 0,
    PLCHAR_TURN_ROTATE = 1,
    PLCHAR_TURN_REQUEST_SCRIPT = 2,
    PLCHAR_TURN_BEGIN_SCRIPT = 3,
    PLCHAR_TURN_SELECT_SCRIPT = 4,
    PLCHAR_TURN_ADVANCE_ONLY = 5
};

enum { PLCHAR_KICK_CELL_NONE = 0, PLCHAR_KICK_CELL_DEBRIS = 1, PLCHAR_KICK_CELL_BERRY_TREE = 2 };

enum { PLCHAR_BERRY_FOUND = 0, PLCHAR_BERRY_EMPTY = 1, PLCHAR_BERRY_CATERPILLAR = 2 };

enum { PLCHAR_PALETTE_STEP_ONCE_DONE = 0, PLCHAR_PALETTE_STEP_ONCE_SELECT = 1, PLCHAR_PALETTE_STEP_LOOP_IDLE = 2 };

enum { PLCHAR_LINK_POLL_WAIT = 0, PLCHAR_LINK_POLL_REQUEST_FACING = 1, PLCHAR_LINK_POLL_FINISH = 2 };

enum { PLCHAR_GARR_PAUSE_FINISH = 0, PLCHAR_GARR_PAUSE_STEP = 1 };

enum { PLCHAR_RELEASE_FINISH_ANIM = 0, PLCHAR_RELEASE_WAIT = 1, PLCHAR_RELEASE_TRIGGER = 2 };

typedef struct {
    uint8_t kind;
    uint8_t finish;
} PlCharRouteMeta;

typedef struct {
    uint8_t kind;
    uint8_t cue_scale;
    uint8_t windup_ticks;
    uint8_t adult_height_check;
    uint8_t has_cue;
    uint8_t has_clearance_check;
    uint8_t clear_rotation_on_unused;
} PlCharActionMeta;

typedef struct {
    uint8_t clear_mode;
    uint8_t target_facing;
    uint8_t arrival_script;
    uint8_t timer;
} PlCharTurnStartResult;

typedef struct {
    uint8_t action;
    uint8_t direction;
    uint8_t timer;
    uint8_t script;
    uint8_t begin_code;
    uint8_t advance_step;
} PlCharTurnStepResult;

typedef struct {
    uint8_t load_palette;
    uint8_t next_param;
    uint8_t action;
} PlCharPaletteStepResult;

typedef struct {
    int z_offset;
    uint8_t link;
} PlCharSpawnMeta;

uint8_t session_plchar_form(unsigned overlay_index, unsigned script_section);
PlCharRouteMeta session_plchar_route_meta(uint8_t form);
PlCharActionMeta session_plchar_action_meta(uint8_t form);
PlCharTurnStartResult session_plchar_start_turn(uint8_t form, uint8_t direction, uint8_t scenario_id, int cedar_flag_16,
                                                unsigned field_party_count, int area_is_shop);
PlCharTurnStepResult session_plchar_advance_turn(uint8_t form, uint8_t direction, uint8_t target, uint8_t timer,
                                                 int8_t turn_delta, uint8_t ryu_script);
uint8_t session_plchar_snap_odd_back(uint8_t direction);
uint8_t session_plchar_facing_script_id(uint8_t direction, uint8_t base);
int session_plchar_step_too_high(int has_cell, int dist);
int session_plchar_clearance_blocked(int has_cell, int dist, int actor_z, int cell_z);
int session_plchar_cell_blocks_kick(int cell);
uint8_t session_plchar_classify_kick_cell(int cell);
int session_plchar_kick_debris_bonus(unsigned roll);
uint8_t session_plchar_kick_berry_outcome(unsigned roll);
PlCharPaletteStepResult session_plchar_palette_step(uint8_t param_value);
uint8_t session_plchar_link_poll(uint8_t option_flags, int anim_done, int slot_free);
uint8_t session_plchar_garr_pause(uint8_t timer);
uint8_t session_plchar_release_spawned(int anim_done, uint8_t counter);
PlCharSpawnMeta session_plchar_spawn_meta(int linked);

void bof3_plchar_route_mode(unsigned overlay_index);
void bof3_plchar_character_mode(unsigned overlay_index);

#ifdef __cplusplus
}
#endif
