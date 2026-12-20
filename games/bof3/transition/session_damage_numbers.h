#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    DAMAGE_NUMBERS_DRAW_NONE = 0,
    DAMAGE_NUMBERS_DRAW_ROLLING = 1,
    DAMAGE_NUMBERS_DRAW_NUMBER = 2,
    DAMAGE_NUMBERS_DRAW_LABEL = 3
};

typedef struct DamageNumbersStartInput {
    uint16_t screen_x;
    uint16_t screen_y;
    int8_t panel_offset_x;
    int8_t panel_offset_y;
    int lower_by_nine;
    int32_t target_index;
    uint8_t mode;
} DamageNumbersStartInput;

typedef struct DamageNumbersStartResult {
    int16_t x;
    int16_t y;
    uint8_t timer;
    uint8_t count;
    uint8_t depth;
    uint8_t mode;
} DamageNumbersStartResult;

typedef struct DamageNumbersHoldInput {
    uint8_t count;
    uint8_t mode;
} DamageNumbersHoldInput;

typedef struct DamageNumbersHoldResult {
    uint8_t count;
    uint8_t mode;
    int advance;
} DamageNumbersHoldResult;

typedef struct DamageNumbersRiseInput {
    int32_t pos_y;
    int16_t pos_x_int;
    uint8_t count;
    uint8_t mode;
} DamageNumbersRiseInput;

typedef struct DamageNumbersRiseResult {
    int32_t pos_y;
    int32_t vars0;
    int32_t vars1;
    int32_t anchor_y;
    int32_t anchor_x;
    uint8_t count;
    uint8_t mode;
    int advance;
} DamageNumbersRiseResult;

typedef struct DamageNumbersBounceInput {
    int32_t pos_x;
    int32_t pos_y;
    int32_t anchor_x;
    int32_t anchor_y;
    int32_t vx;
    int32_t vy;
    uint8_t mode;
} DamageNumbersBounceInput;

typedef struct DamageNumbersBounceResult {
    int32_t pos_x;
    int32_t pos_y;
    int32_t vy;
    uint8_t count;
    uint8_t mode;
    int advance;
} DamageNumbersBounceResult;

typedef struct DamageNumbersEndInput {
    uint8_t count;
} DamageNumbersEndInput;

typedef struct DamageNumbersEndResult {
    uint8_t count;
    int finish;
} DamageNumbersEndResult;

typedef struct DamageNumbersViewInput {
    uint8_t label;
    uint8_t mode;
    int16_t x;
    int16_t y;
    uint8_t palette;
    uint16_t value;
} DamageNumbersViewInput;

typedef struct DamageNumbersDrawPlan {
    int kind;
    int16_t x;
    int16_t y;
    uint8_t palette;
    uint16_t value;
    int32_t label;
} DamageNumbersDrawPlan;

typedef struct DamageNumbersGlyphInput {
    int16_t digit;
    int8_t index;
    uint16_t x;
    int16_t y;
    uint8_t palette;
} DamageNumbersGlyphInput;

typedef struct DamageNumbersGlyph {
    int16_t x;
    int16_t y;
    uint8_t palette;
    uint16_t value;
} DamageNumbersGlyph;

DamageNumbersStartResult session_damage_numbers_start(DamageNumbersStartInput input);
DamageNumbersDrawPlan session_damage_numbers_view(DamageNumbersViewInput input);
DamageNumbersHoldResult session_damage_numbers_hold(DamageNumbersHoldInput input);
DamageNumbersRiseResult session_damage_numbers_rise(DamageNumbersRiseInput input);
DamageNumbersBounceResult session_damage_numbers_bounce(DamageNumbersBounceInput input);
DamageNumbersEndResult session_damage_numbers_end(DamageNumbersEndInput input);
int16_t session_damage_numbers_rolling_advance(int16_t digit);
DamageNumbersGlyph session_damage_numbers_rolling_glyph(DamageNumbersGlyphInput input);

#ifdef __cplusplus
}
#endif
