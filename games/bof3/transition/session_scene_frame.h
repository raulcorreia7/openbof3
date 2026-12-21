#ifndef SESSION_SCENE_FRAME_H
#define SESSION_SCENE_FRAME_H
#include <stdint.h>

/* This is the legacy save and script ABI. Keep the opaque tail intact when saving. */
struct ScenarioState {
    int8_t scenario_id;
    uint8_t flags_01;
    uint8_t mode;
    uint8_t staged_actor_slot;
    int8_t step;
    uint8_t sub_step;
    uint16_t timer;
    uint16_t last_encounter_steps;
    uint8_t pad_0A[6];
};

struct SessionSceneFrame {
    struct ScenarioState cursor;
    union {
        uint8_t bytes[4];
        uint32_t word;
    } variables;
};

#ifndef __cplusplus
typedef struct ScenarioState ScenarioState;
typedef struct SessionSceneFrame SessionSceneFrame;
#endif

#ifdef __cplusplus
extern "C" {
#endif

SessionSceneFrame* session_scene_frame(void);

#ifdef __cplusplus
}
#endif

#endif
