#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct RockCellQuery {
    int raw_x, raw_y;
    short actor_z;
    int (*grid)(void* context, int cell_x, int cell_y);
    int (*height_sample)(void* context, int x, int y);
    int (*cell_code)(void* context, int cell_x, int cell_y);
};

struct RockPointQuery {
    int x, y;
    short actor_z;
    int velocity_x, velocity_y;
    unsigned char direction;
    int (*height_probe)(void* context, int x, int y, unsigned direction);
    int (*grid)(void* context, int cell_x, int cell_y);
    int (*height_sample)(void* context, int x, int y);
    int (*cell_code)(void* context, int cell_x, int cell_y);
};

struct RockAheadQuery {
    struct RockPointQuery point;
    int step_x, step_y;
};

struct RockHitQuery {
    int x, y;
    int (*find_actor)(void* context, int x, int y, int reach);
    void (*signal_actor)(void* context, int slot);
    int (*find_party)(void* context, int x, int y, int reach);
    void (*signal_party)(void* context, int slot);
    void (*set_mode_end)(void* context);
    void (*anim_step_loop)(void* context);
    void (*set_draw_mode)(void* context);
};

struct RockProjectileQuery {
    int x, y;
    short leader_z;
    int (*find_actor)(void* context, int x, int y, int reach);
    void (*signal_actor)(void* context, int slot);
    int (*height_sample)(void* context, int x, int y);
    int (*cell_code)(void* context, int cell_x, int cell_y);
};

int session_rock_cell_blocked(struct RockCellQuery query);
int session_rock_point_blocked(struct RockPointQuery query);
int session_rock_blocked_ahead(struct RockAheadQuery query);
int session_rock_blocked_at_edge(struct RockPointQuery query);
int session_rock_hit(struct RockHitQuery query);
int session_rock_projectile_hit(struct RockProjectileQuery query);

#ifdef __cplusplus
}
#endif
