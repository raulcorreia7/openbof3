#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct PlacementHeightStep {
    int height;
    int active;
};

struct PlacementMapCells {
    int pos_x, pos_y;
    int flag;
    int wanted_code;
    unsigned char mask_cells;
    void* context;
    int (*cell_code)(void* context, int cell_x, int cell_y);
};

struct PlacementProbe {
    int pos_x, pos_y;
    int probe_flag;
    short probe_range;
    void* context;
    int (*cell_test_corners)(void* context, int pos_x, int pos_y, int flag, int wanted_code, unsigned char mask_cells);
    int (*height_read)(void* context, int pos_x, int pos_y);
    struct PlacementHeightStep (*height_step)(void* context, int pos_x, int pos_y, unsigned direction);
    int (*find_actor)(void* context, int pos_x, int pos_y, int mode);
    int (*actor_height)(void* context);
    void (*set_actor_height)(void* context, int height);
    int (*field_flags)(void* context);
};

unsigned char session_placement_map_cells(const struct PlacementMapCells* query);
int session_test_placement(const struct PlacementProbe* probe);

#ifdef __cplusplus
}
#endif
