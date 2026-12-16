#pragma once

#include <stdint.h>

typedef struct {
    uint8_t phase, scene, cursor, has_save, top, bottom, shade;
    unsigned notice, cues;
} ChoiceProbe;

#ifdef __cplusplus
extern "C" {
#endif
ChoiceProbe compat_choice_scan(unsigned first, unsigned second);
ChoiceProbe compat_choice_step(unsigned pressed, unsigned confirm, int enabled, int idle);
#ifdef __cplusplus
}
#endif
