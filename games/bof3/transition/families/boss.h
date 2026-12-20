#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    BOSS_INIT_STANDARD = 0,
    BOSS_INIT_CONTEST_GARR = 1,
    BOSS_INIT_BOSS023_VARIANT = 2,
    BOSS_INIT_AMMONITE = 3,
    BOSS_INIT_UNUSED_STUB = 4
};

enum {
    BOSS_DEFEAT_STANDARD = 0,
    BOSS_DEFEAT_END_DEFEAT = 1,
    BOSS_DEFEAT_REQUEST_SCRIPT1_MIRROR = 2,
    BOSS_DEFEAT_REQUEST_SCRIPT0 = 3
};

enum { BOSS_EXIT_NONE = 0, BOSS_EXIT_VICTORY = 1, BOSS_EXIT_DEFEAT = 2, BOSS_EXIT_TO_AREA = 3 };

typedef struct {
    uint8_t parameterized;
    uint8_t init_kind;
    uint8_t defeat_kind;
    uint8_t has_entrance_step;
    uint8_t own_mode;
    const uint8_t* scripts;
    const uint16_t* sound_ids;
} BossEnemyMeta;

typedef struct {
    uint8_t parameterized_hooks;
    uint8_t center_camera_on_enemy7;
} BossEncounterMeta;

typedef struct {
    uint8_t exit;
    uint8_t set_sub_step;
    uint8_t sub_step;
    uint8_t set_script_var0;
    uint8_t script_var0;
    uint8_t set_party_order;
    uint8_t party_order;
    uint8_t set_bgm;
    uint8_t bgm_before_exit;
    uint8_t bgm_id;
    uint8_t set_no_bgm;
    uint8_t set_result_bit8;
    uint8_t clear_keep_bgm;
    uint8_t send_party_pose;
} BossEndingMeta;

typedef struct {
    uint8_t show_actor_mask;
    uint8_t clear_actor_mask;
    uint8_t select_actor0_script;
    uint8_t set_scene_record;
    uint16_t scene_record;
    uint8_t script_id;
    uint8_t set_current_actor;
    uint8_t set_mirror;
    uint8_t mirror_value;
    uint8_t clear_scale;
} BossEndBattleMeta;

enum { COLLAPSE_GARY, COLLAPSE_MOGU, COLLAPSE_MINE_CREW };
enum { COLLAPSE_NONE, COLLAPSE_START, COLLAPSE_WAIT, COLLAPSE_DROP, COLLAPSE_ANIMATE };

typedef struct {
    uint8_t phase;
    uint16_t timer;
    uint8_t actor;
    uint8_t mirror;
    uint8_t script_id;
    const uint8_t* scripts;
} MineCollapseMeta;

MineCollapseMeta session_mine_collapse(unsigned ai_id, unsigned encounter_id, uint8_t step, uint16_t shared_timer,
                                       uint8_t actor_timer);
BossEnemyMeta session_boss_enemy_meta(unsigned ai_id, uint8_t var2);
BossEncounterMeta session_boss_encounter_meta(unsigned encounter_id);
BossEndingMeta session_boss_evaluate_ending(unsigned encounter_id, uint8_t result_flags, uint8_t current_script_var0);
BossEndBattleMeta session_boss_evaluate_end_battle(unsigned encounter_id);
#undef bof3_boss_load_ammonite_alt
void bof3_boss_load_ammonite_alt(uint8_t battler_slot);

#ifdef __cplusplus
}
#endif
