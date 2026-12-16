#pragma once

#include <stdint.h>

typedef struct {
    uint8_t escape, sub_step, request, strength;
    uint16_t timer;
    uint8_t frame, roll, room_step, blocked, idle, ready, full;
    int8_t quake;
} WhelpInput;

// Each observation covers one dispatch. Unrequested effects are zero.
typedef struct WhelpProbe {
    unsigned step, sub_step;
    uint8_t request, strength;
    uint16_t timer;
    unsigned draws, bit, game_flags, scene_flags;
    int camera_z, refresh, focus_z, actor_x, actor_y;
    int script, party, encounter, battle;
    int find_slot, spawn_type, white_out, hide, xa, bgm, cue_level;
    int area, x, y, facing, white_in, entry_mode, previous;
#ifdef __cplusplus
    bool operator==(const WhelpProbe&) const = default;
#endif
} WhelpProbe;

#ifdef __cplusplus
extern "C" {
#endif
WhelpProbe compat_whelp(WhelpInput input, int port);
#ifdef __cplusplus
}
#endif
