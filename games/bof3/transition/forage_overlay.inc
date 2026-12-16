#include "session_forage.h"

MATCH void PlChar_RunWalkInteractMode(void) {
    unsigned step = SELF(Actor)->header.step;
    if (step == 0) PLCHAR_START_INTERACT();
    else if (step < PLCHAR_WALK_INTERACT_STEPS) party_forage(step, CHAR_SPAWN_CUE_SCALE, PlChar_SpawnActor);
}
