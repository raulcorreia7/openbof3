#pragma once

#ifdef __cplusplus
namespace bof3 {
struct FieldControls;
}
const bof3::FieldControls& session_field_controls();

extern "C" {
#endif

struct FieldStride {
    unsigned remaining;
    int end, animate;
};

unsigned session_field_directions(unsigned keys, int confused);
int session_field_facing(unsigned keys);
unsigned session_turn_ticks(void);
int session_field_path(int x0, int y0, int x1, int y1, unsigned (*clearance)(int, int), int single);
int session_field_pace(int poisoned, int locked, int walk_only, int held, unsigned auto_run);
struct FieldStride session_field_stride(unsigned ticks, int running);

#ifdef __cplusplus
}
#endif
