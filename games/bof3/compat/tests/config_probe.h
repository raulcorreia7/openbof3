#pragma once

#include <stdint.h>

typedef struct ConfigProbe {
    uint8_t phase, row, timer, substep;
    uint8_t message_speed, window_style, window_clut, mono, auto_run, muted, hidden;
    uint16_t masks[9], pressed, repeated;
    unsigned events;
    int new_game;
#ifdef __cplusplus
    bool operator==(const ConfigProbe&) const = default;
#endif
} ConfigProbe;

#ifdef __cplusplus
extern "C"
#endif
    void
    compat_config_pick(ConfigProbe* frame);
