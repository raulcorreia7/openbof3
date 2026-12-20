#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum BlockResponse { BLOCK_RESPONSE_SLIDE = 0, BLOCK_RESPONSE_SHATTER = 1 };
enum BlockFlagAction { BLOCK_FLAG_NONE = 0, BLOCK_FLAG_SET = 1, BLOCK_FLAG_CLEAR = 2 };

struct BlockPathProbe {
    int x, y;
    int (*find)(int x, int y, int reach);
    void (*signal)(unsigned slot);
    int (*solid)(int cell_x, int cell_y);
    int (*height)(int x, int y);
};

struct BlockCellEffects {
    void (*height_set)(int x, int y, unsigned value);
    unsigned (*cell_get)(int x, int y);
    void (*cell_set)(int x, int y, unsigned code);
};

struct BlockPush {
    unsigned direction;
    int vx, vy;
    unsigned timer;
    int move_x, move_y;
};

struct BlockSlide {
    int x, y;
    unsigned timer;
    int finished;
    int flag;
};

struct BlockShatter {
    unsigned timer;
    int clear;
};

struct BlockStart {
    unsigned direction;
    int tint_r, tint_g, tint_b;
    unsigned voice_flags, scratch_row, param, mode;
};

int session_block_cell_solid(unsigned cell_code);
int session_block_path_blocked(struct BlockPathProbe probe);
unsigned session_block_claim(int fixed_x, int fixed_y, struct BlockCellEffects effects);
void session_block_release(int fixed_x, int fixed_y, unsigned saved, struct BlockCellEffects effects);
struct BlockPush session_block_push(unsigned facing, int offset_x, int offset_y, int pos_x, int pos_y);
unsigned session_block_push_response(int blocked);
struct BlockSlide session_block_slide(int x, int y, int vx, int vy, unsigned timer, int angel_area);
struct BlockShatter session_block_shatter(unsigned timer);
struct BlockStart session_block_start(unsigned mode, unsigned param);

#ifdef __cplusplus
}
#endif
