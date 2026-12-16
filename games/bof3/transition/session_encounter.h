#pragma once
#ifdef __cplusplus
extern "C" {
#endif

enum
#ifdef __cplusplus
    : unsigned char
#endif
{
    ENCOUNTER_WAIT,
    ENCOUNTER_WORLD,
    ENCOUNTER_FIELD
};

unsigned session_encounter_find(const unsigned char* rows, unsigned count, unsigned stride, unsigned x, unsigned y);
unsigned session_encounter_arm(unsigned base, unsigned cap, unsigned previous, int keep);
unsigned session_encounter_distance(unsigned steps, int running);
unsigned session_encounter_route(unsigned distance, unsigned threshold, int draw_time, int blocked, int on_map,
                                 int hidden);

unsigned encounter_random(void);
unsigned encounter_party_size(void);
int encounter_equipped(unsigned slot, int mantle);
#ifdef __cplusplus
}
#endif
