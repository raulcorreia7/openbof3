#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    BMAGIC_FADE_BRIGHTEN = 0,
    BMAGIC_FADE_DARKEN = 1,
};

enum {
    BMAGIC_RING_EBONFIRE = 0,
    BMAGIC_RING_FLARE = 1,
};

enum {
    BMAGIC_BUFF_CELERITY = 0,
    BMAGIC_BUFF_STEROIDS = 1,
    BMAGIC_BUFF_LAST_RESORT = 2,
    BMAGIC_BUFF_REVIVE = 3,
};

enum {
    BMAGIC_BOLT_JOLT = 0,
    BMAGIC_BOLT_LIGHTNING = 1,
};

enum {
    BMAGIC_GROUP_HEAL_VITALIZE = 0,
    BMAGIC_GROUP_HEAL_VIGOR = 1,
};

typedef struct {
    int8_t delta;
    uint8_t finished;
} BMagicFadeStepMeta;

typedef struct {
    uint8_t effect_id;
    uint8_t band_count;
    uint8_t first_delay;
    uint8_t stagger;
    uint8_t expand_limit;
    uint8_t apply_damage_before_sound;
} BMagicRingMeta;

typedef struct {
    uint8_t effect_id;
    uint8_t initial_count;
    uint8_t child_count;
    uint8_t root_arg_count;
    uint8_t copy_palette;
    uint8_t copy_revive_palettes;
    uint8_t copy_variant_to_children;
    uint8_t clear_local_pool;
} BMagicBuffMeta;

typedef struct {
    uint8_t param_timer;
    uint8_t arg_count;
    uint8_t pick_vars;
    uint8_t set_pick_vars;
    uint8_t copy_owner_pos;
    uint8_t copy_owner_count_to_timer;
} BMagicBuffChildMeta;

typedef struct {
    uint8_t glow_mask;
    uint8_t play_sound;
    uint8_t advanced;
} BMagicBuffSpikeSpinMeta;

typedef struct {
    int16_t angle;
    int32_t radius;
    uint8_t finished;
} BMagicBuffSpikeOrbitMeta;

typedef void (*BMagicBreathActor)(uint8_t actor, uint8_t task_owner);
void session_bmagic_breath_start(uint8_t facing, uint8_t* delay, BMagicBreathActor spawn);
void session_bmagic_breath_grow(uint8_t* segments, uint8_t* ticks, uint8_t* step, uint8_t* signal);
void session_bmagic_breath_wait(uint8_t signal, uint8_t* mode, BMagicBreathActor spawn);

typedef uint8_t (*BMagicSpawnBolt)(uint8_t effect_id, uint8_t index, uint8_t battler, uint8_t delay);
typedef void (*BMagicSpawnHeal)(uint8_t effect_id, uint8_t battler, uint8_t delay);

uint8_t session_bmagic_alloc_slot(uint8_t* flags_base, size_t stride, size_t count, uint8_t in_use_mask);
uint8_t session_bmagic_step_countdown_advance(uint8_t* count, uint8_t* mode, uint8_t reload_count);
BMagicFadeStepMeta session_bmagic_step_palette_fade(uint8_t direction, uint8_t* count, uint8_t* mode);
uint8_t session_bmagic_step_wait_below(uint8_t live_count, uint8_t threshold, uint8_t* arg_count, uint8_t* mode);
uint8_t session_bmagic_sparkle_delay(uint8_t delay_step, uint8_t index);
BMagicRingMeta session_bmagic_ring_spec(uint8_t spell);
uint8_t session_bmagic_step_ring_expand(uint8_t* radius_step, uint8_t* shade_level, uint8_t* mode,
                                        uint8_t expand_limit);
uint8_t session_bmagic_step_ring_end(uint8_t live_rings, uint8_t* radius_step, uint8_t* shade_level);
BMagicBuffMeta session_bmagic_buff_spec(uint8_t spell);
BMagicBuffChildMeta session_bmagic_buff_child(uint8_t spell, uint8_t index);
BMagicBuffSpikeSpinMeta session_bmagic_step_buff_spike_spin(int32_t* var0, int32_t* var1, int32_t* var2, int32_t* var5,
                                                            uint8_t* arg_count, uint8_t* timer, uint8_t param_timer,
                                                            uint8_t* step);
BMagicBuffSpikeOrbitMeta session_bmagic_step_buff_spike_orbit(int32_t var0, int32_t* var1, uint8_t* arg_count,
                                                              uint8_t* param_timer, uint8_t* timer);
uint8_t session_bmagic_spawn_bolts(uint8_t spell, uint8_t first, uint8_t count, uint8_t (*blocked)(uint32_t),
                                   BMagicSpawnBolt spawn);
uint8_t session_bmagic_step_countdown_pick_random(uint8_t* arg_count, uint8_t* param_timer, uint8_t* timer,
                                                  uint8_t* step, uint8_t random_nibble);
uint8_t session_bmagic_step_bolt_rise(uint8_t* param_timer, uint8_t* timer, uint8_t* arg_count, uint8_t* step);
uint8_t session_bmagic_step_release_target(uint8_t* param_timer, uint8_t* arg_count, uint8_t* step);
uint8_t session_bmagic_target_battler_id(uint8_t enemy_side, uint8_t sub_battler);
void session_bmagic_spawn_heals(uint8_t spell, uint8_t first, uint8_t count, uint8_t* variant,
                                uint8_t (*blocked)(uint32_t), BMagicSpawnHeal spawn);
uint8_t session_bmagic_should_finish_zero_tick(uint8_t live_count, uint8_t busy_count);

#ifdef __cplusplus
}
#endif
