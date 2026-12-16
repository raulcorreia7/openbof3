#pragma once

#ifdef __cplusplus
namespace bof3 {
struct ContinueMenu;
}
const bof3::ContinueMenu& session_continue();
extern "C" {
#endif

typedef enum { LOAD_WAIT, LOAD_ACCEPT, LOAD_BACK, LOAD_EMPTY } LoadAction;
typedef struct {
    unsigned char message, resume, scene;
} LoadReport;
typedef enum { LOAD_HOLD, LOAD_ACKNOWLEDGE, LOAD_ADVANCE, LOAD_COUNTDOWN, LOAD_EXPIRE } LoadResponse;
unsigned session_load_ports(int first, int second);
LoadReport session_load_report(int status);
LoadResponse session_load_response(int confirm, int loaded, unsigned remaining);
unsigned session_load_card(unsigned current, unsigned first, unsigned second, int move);
unsigned session_load_slot(unsigned current, unsigned count, int up, int down);
LoadAction session_load_action(int confirm, int cancel, int occupied);

typedef enum { LOAD_CORRUPT, LOAD_STEREO, LOAD_MONO } LoadSound;
typedef enum { LOAD_FADE, LOAD_SAVED, LOAD_DEFAULTS } LoadRestore;
typedef struct {
    LoadSound sound;
    unsigned confirmation_ticks;
} LoadVerification;

LoadVerification session_load_verify(const unsigned char* payload, unsigned length, unsigned short stored, int mono);
LoadRestore session_load_restore(unsigned remaining, int reset);

typedef struct {
    unsigned short checksum;
    int append;
} RecordSlot;
void session_record_summary(unsigned char* name, unsigned length, unsigned char* portraits, unsigned count,
                            unsigned archive);
RecordSlot session_record_build(const unsigned char* payload, unsigned length, unsigned row, unsigned count);

typedef struct {
    const unsigned char* rolls;
    unsigned members;
    unsigned char* bonuses;
    unsigned row_size;
    int (*draw)(void);
    void (*rebuild)(unsigned);
} ExitRoster;

typedef enum { EXIT_WAIT, EXIT_CONFIG, EXIT_RESUME } ExitPath;
ExitPath session_leave_start(int idle, const ExitRoster* roster);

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

typedef struct {
    unsigned char speed, style, color, mono, run;
} ConfigValues;

typedef struct {
    unsigned char editing, up, down, left, right, accept, cancel, start;
    unsigned short assignment;
    const unsigned short* bindings;
    unsigned count;
} ConfigKeys;

typedef struct {
    unsigned char phase, row, timer, reset, closing, entering, audio;
    int first, second, third;
    unsigned short binding;
    unsigned swap;
    ConfigValues values;
} ConfigView;

void session_config_reset(int new_game, ConfigValues values, const unsigned char* ranges, unsigned button_count);
ConfigView session_config_step(ConfigKeys keys);

void session_name_reset(const unsigned char* text, unsigned length);
NameView session_name_step(NameButtons buttons, const unsigned char* grid, unsigned rows, unsigned columns,
                           unsigned char* text, unsigned char* saved, unsigned length);

#ifdef __cplusplus
}
#endif
