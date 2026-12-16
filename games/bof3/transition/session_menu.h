#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Values crossing from the campaign's world to the remaining original draw calls.
typedef struct {
    unsigned char has_save, cursor, no_card, no_space;
    unsigned char top, bottom, slide, step;
    unsigned char moved, confirmed, finished, new_game;
} ChoiceView;

ChoiceView session_choice_begin(unsigned packed);
ChoiceView session_choice_step(int enabled, int vertical, int accept, int window_idle);

typedef struct {
    unsigned char up, down, left, right;
    unsigned char choose, next, back, erase, start;
} NameButtons;

typedef struct {
    unsigned char row, column, slot;
    int movement, selection, edit;
    unsigned char changed, quit, press_start, confirmed;
} NameView;

void session_name_reset(const unsigned char* text, unsigned length);
NameView session_name_step(NameButtons buttons, const unsigned char* grid, unsigned rows, unsigned columns,
                           unsigned char* text, unsigned char* saved, unsigned length);

#ifdef __cplusplus
}
#endif
