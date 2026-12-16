#pragma once

#ifdef __cplusplus
extern "C" {
#else
typedef struct CedarInput CedarInput;
typedef struct CedarUpdate CedarUpdate;
#endif

enum CedarStage { CEDAR_ENTER_WOODS, CEDAR_ENTER_CABIN, CEDAR_ENTER_MAP, CEDAR_ARRIVAL, CEDAR_WAKING };

enum CedarCue {
    CEDAR_IDLE,
    CEDAR_BEGIN,
    CEDAR_SHOW,
    CEDAR_REVISIT,
    CEDAR_BEAM,
    CEDAR_REVEAL,
    CEDAR_WORLD,
    CEDAR_TREE,
    CEDAR_PAN,
    CEDAR_HOME,
    CEDAR_BEDSIDE,
    CEDAR_DOORWAY,
    CEDAR_DREAM,
    CEDAR_FLASH,
    CEDAR_FADE,
    CEDAR_MORNING,
    CEDAR_OUTSIDE,
    CEDAR_CONTROL
};

struct CedarInput {
    enum CedarStage stage;
    unsigned phase, request, route, signal;
    int complete, idle, moving;
};

struct CedarUpdate {
    unsigned phase, request, route, signal;
    int x, y;
    enum CedarCue cue;
};

CedarUpdate session_cedar(CedarInput input);

#ifdef __cplusplus
}
#endif
