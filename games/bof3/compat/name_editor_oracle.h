#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NamePickSample {
    uint8_t draft[5], dimmed, name[5];
    int8_t row, column;
    uint8_t slot, step, substate, fade;
    uint16_t pressed;
    uint8_t sounds[3], count;
#ifdef __cplusplus
    bool operator==(const NamePickSample&) const = default;
#endif
} NamePickSample;

const uint8_t* compat_native_name_grid(unsigned page);
void compat_native_name_pick(NamePickSample* sample, unsigned page, unsigned repeated);

#ifdef __cplusplus
}
#endif
