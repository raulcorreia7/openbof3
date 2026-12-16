#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum { FIELD_ENTRY_TRAVEL, FIELD_ENTRY_HIDDEN, FIELD_ENTRY_DESERT };
enum {
    FIELD_HEAVY,
    FIELD_MEDIUM,
    FIELD_IDLE,
    FIELD_MAP,
    FIELD_INTERACT,
    FIELD_SWITCH,
    FIELD_MENU,
    FIELD_PERSONAL,
    FIELD_LOOK,
    FIELD_SCENE
};
struct FieldRequests {
    int (*request)(unsigned);
    int (*held)(void);
    int (*confused)(void);
    void (*reset)(void);
};

struct FieldPhase {
    unsigned mode, step, facing;
    int x, y, z;
};
struct FieldPhase session_field_resume(unsigned slot, unsigned character, int follower, struct FieldPhase phase);
int session_field_begin(int script, int pending, int leaving, struct FieldRequests actions);
unsigned session_field_entry(int hidden, int desert);

#ifdef __cplusplus
}
#endif
