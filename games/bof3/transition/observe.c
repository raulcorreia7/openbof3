#include "overlays/title/game/01/game_01.h"

unsigned transition_title_state(void) {
    return g_UITitleState;
}

unsigned transition_title_gate(void) {
    return g_UITitleInputGate;
}
