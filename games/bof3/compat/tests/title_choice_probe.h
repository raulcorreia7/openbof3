#pragma once

#include <stdint.h>

typedef struct {
    uint8_t phase, scene, cursor, has_save, top, bottom, shade;
    unsigned notice, cues;
} ChoiceProbe;

typedef struct {
    uint8_t tiles[4];
    unsigned scroll, alpha, mural, prompt, open, panels, icons, labels;
} FadeProbe;

#ifdef __cplusplus
extern "C" {
#endif
FadeProbe compat_title_fade(int left, int begin, int open);
ChoiceProbe compat_choice_scan(unsigned first, unsigned second);
ChoiceProbe compat_choice_step(unsigned pressed, unsigned confirm, int enabled, int idle);
#ifdef __cplusplus
}
#endif
