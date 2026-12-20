#pragma once

#ifdef __cplusplus
namespace bof3 {
struct FieldControls;
struct TurnRamps;
struct WalkingParty;
} // namespace bof3
const bof3::FieldControls& session_field_controls();
bof3::TurnRamps& session_turn_ramps();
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

enum RouteResponse { ROUTE_BLOCKED, ROUTE_RESTORE, ROUTE_MOVE, ROUTE_RESUME };
struct RouteUpdate {
    int slope, changed, orient, moving, reset;
};

struct FieldStride session_route_wait(unsigned remaining);
int session_route_alternative(unsigned facing, const unsigned char* preferred, unsigned count, unsigned attempt);
unsigned session_route_rotate(unsigned facing);
int session_route_respond(int clear, int walking, int waiting, int scripted);
struct RouteUpdate session_route_sync(int slope, int walking, int moving, int locked, int unset, int matches);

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
