#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum { ENCOUNTER_BEGIN, WHELP_RESET, WHELP_BEFORE_SWAP, WHELP_AFTER_SWAP, WHELP_ACTION, WHELP_TICK, WHELP_END };
enum { WHELP_GARY_MOGU, WHELP_MINER_ENGINEER, WHELP_ENGINEER_FOREMAN, WHELP_MINER_FOREMAN };

struct EncounterEvent {
    unsigned moment, pair;
    unsigned encounter, options;
    int reprisal, targets_leader, armed, leader_breath, knocked_out, defeat;
    unsigned step, sub_step;
};

struct EncounterChanges {
    unsigned encounter, options;
    int surprise, dragon, arm, cast, weaken, fallen, defeat, restore_scene_party;
    unsigned scene_order, hp, step, sub_step;
};

struct EncounterChanges session_battle(struct EncounterEvent input);

#ifdef __cplusplus
}
#endif
