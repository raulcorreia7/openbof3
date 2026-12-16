#pragma once

#ifdef __cplusplus
namespace bof3 {
struct FieldControls;
struct WalkingParty;
} // namespace bof3
const bof3::FieldControls& session_field_controls();
bof3::WalkingParty session_walkers();

extern "C" {
#endif

struct FieldStride {
    unsigned remaining;
    int end, animate;
};

// Positions and planar velocity use full 16.16 words. Vertical velocity is integral.
struct FieldMotionFrame {
    int x, y, z, dx, dy, dz;
    unsigned remaining, facing;
};

void field_begin_walk(void);
struct FieldStride session_field_motion(unsigned slot, unsigned character, int first, int running,
                                        struct FieldMotionFrame* frame);
unsigned session_field_directions(unsigned keys, int confused);
int session_field_facing(unsigned keys);
unsigned session_turn_ticks(void);
int session_field_path(int x0, int y0, int x1, int y1, unsigned (*clearance)(int, int), int single);
int session_field_pace(int poisoned, int locked, int walk_only, int held, unsigned auto_run);
struct FieldStride session_field_stride(unsigned ticks, int running);

#ifdef __cplusplus
}
#endif
