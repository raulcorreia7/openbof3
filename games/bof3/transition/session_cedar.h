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
    CEDAR_FARM_PARTY,
    CEDAR_AMBUSH,
    CEDAR_AMBUSH_INPUT,
    CEDAR_AMBUSH_SPAWNED,
    CEDAR_PLATE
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
    CEDAR_ASSEMBLE,
    CEDAR_AMBUSH_START,
    CEDAR_LIFT,
    CEDAR_SETTLE,
    CEDAR_PROMPT,
    CEDAR_SIGNAL,
    CEDAR_AMBUSH_READY,
    CEDAR_ROAD_PARTY,
    CEDAR_TRACK,
    CEDAR_FIRST_SHOT,
    CEDAR_THEME,
    CEDAR_SHOT,
    CEDAR_LAST_SHOT,
    CEDAR_LOCK,
    CEDAR_AMBUSH_END,
    CEDAR_LOCKED,
    CEDAR_PICK_LOCK,
    CEDAR_RETURN,
    CEDAR_UNLOCK,
    CEDAR_ENTER_HUT,
    CEDAR_INSIDE,
    CEDAR_AWARD
};

struct CedarInput {
    enum CedarStage stage;
    unsigned phase, request, route, signal;
    int complete, idle, moving, invited;
    unsigned next_tick;
    int pressed, actor_busy, rei_leads, message;
};

struct CedarUpdate {
    unsigned phase, request, route, signal;
    int x, y;
    enum CedarCue cue;
    int pajamas, release_whelp, teepo, rei;
    int offset;
    unsigned tick;
    int speed, pitch, roll, plates;
};

CedarUpdate session_cedar(CedarInput input);

#ifdef __cplusplus
}
#endif
