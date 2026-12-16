#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { CLOSE_CAMP, CLOSE_NEW_GAME, COUNT_DOWN, REQUEST_MINE } EntryEvent;

typedef struct {
    unsigned level, remaining, x, y;
    int resume_camp, launch;
} EntryStep;

EntryStep session_entry_step(EntryEvent event);

#ifdef __cplusplus
}
#endif
