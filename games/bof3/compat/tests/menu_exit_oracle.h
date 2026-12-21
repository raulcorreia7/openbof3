#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ExitSample {
    uint32_t seed;
    unsigned order[8], draws[8], rebuilt, count, destination;
    uint8_t rolls[8], bonuses[40];
    uint32_t before_rebuild[8];
#ifdef __cplusplus
    bool operator==(const ExitSample&) const = default;
#endif
} ExitSample;

ExitSample compat_menu_exit(uint32_t seed, unsigned cursor, int idle);

#ifdef __cplusplus
}
#endif
