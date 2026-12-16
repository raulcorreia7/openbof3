#pragma once

#ifdef __cplusplus
  #include <bof3/encounter_pacing.hpp>
bof3::EncounterPacing::Progress& session_pace();

extern "C" {
#endif

unsigned session_steps(void);
void session_steps_set(unsigned value);
unsigned session_phase(void);
void session_phase_set(unsigned value);
unsigned session_threshold(void);
void session_threshold_set(unsigned value);
unsigned session_pace_release(void);
void session_pace_resume(unsigned flags);

struct PaceBeat {
    unsigned moves;
    int ready, start;
};
struct PaceBeat session_pace_actor(unsigned kind, int sample, int start, int pending);

#ifdef __cplusplus
}
#endif
