#pragma once

#ifdef __cplusplus
extern "C" {
#else
typedef struct CedarInput CedarInput;
typedef struct CedarUpdate CedarUpdate;
#endif

enum CedarStage {
    CEDAR_ENTER_WOODS,
    CEDAR_ENTER_CABIN,
    CEDAR_ENTER_MAP,
    CEDAR_ARRIVAL,
    CEDAR_WAKING,
    CEDAR_ENTER_MCNEIL,
    CEDAR_ENTER_FARM,
    CEDAR_OPENING_PARTY,
    CEDAR_FARM_PARTY
};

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
    CEDAR_CONTROL,
    CEDAR_VISIT,
    CEDAR_CLEAR_FARM,
    CEDAR_RECRUIT,
    CEDAR_ASSEMBLE
};

struct CedarInput {
    enum CedarStage stage;
    unsigned phase, request, route, signal;
    int complete, idle, moving, invited;
};

struct CedarUpdate {
    unsigned phase, request, route, signal;
    int x, y;
    enum CedarCue cue;
    int pajamas, release_whelp, teepo, rei;
};

CedarUpdate session_cedar(CedarInput input);

#ifdef __cplusplus
}
#endif
