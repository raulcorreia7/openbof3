#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CUE_START,
    CUE_HIT,
    CUE_IDLE_HIT,
    CUE_FINISH,
    CUE_RELEASE,
    CUE_UNDERFLOW,
    CUE_IMPACT,
    CUE_HOLD,
    CUE_FADE
} EffectCue;

// Per-world timing predicate; side effects stay in each handler so unrelated
// battle-magic overlays never pull in foreign symbol imports.
int session_effect_ready(EffectCue cue, int clock_ticks);

#ifdef __cplusplus
}
#endif
