#pragma once

#ifdef __cplusplus
extern "C" {
#else
typedef struct WoodsInput WoodsInput;
typedef struct WoodsHit WoodsHit;
#endif

struct WoodsInput {
    unsigned area;
    double x, y;
    int facing;
    const unsigned char* flags;
};

struct WoodsHit {
    unsigned scene, sub_step, warp_area;
    float warp_x, warp_y;
    unsigned warp_facing, set_flag;
    int blocks_step, script_active, request, signal, preserve_sub_step, door_sound, switch_entry;
};

WoodsHit session_woods(WoodsInput input);

#ifdef __cplusplus
}
#endif
