#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct WalkEntrance {
    int dx, dy;
    unsigned delay;
};
struct WalkBoundary {
    unsigned counter;
    int change, arrived;
};
struct WalkEntrance session_walk_entrance(int large, int dx, int dy);
struct WalkBoundary session_walk_boundary(int leaving, unsigned counter);

struct ArrivalLanding {
    unsigned streak;
    int regenerate, poison;
};

enum
#ifdef __cplusplus
    : unsigned char
#endif
{
    ARRIVE_STAY,
    ARRIVE_GATE,
    ARRIVE_SCRIPT,
    ARRIVE_BORDER,
    ARRIVE_LINK,
    ARRIVE_RETURN,
    ARRIVE_FORCED
};

struct ArrivalProbes {
    int (*gate)(void);
    int (*scripted)(void);
    void (*stage_link)(void);
    int (*border)(void);
    int (*linked)(void);
    int (*inside)(void);
    int (*forced)(void);
};

struct ArrivalLanding session_arrival_land(int follower, int on_map, int running, unsigned streak);
unsigned session_arrival_route(int on_map, struct ArrivalProbes probes);
unsigned session_arrival_distance(unsigned facing);
int session_arrival_encounter(int on_map, int forced, int pending);
int session_arrival_continue(int scripted, int pending, int held);
int session_arrival_rest(int moving, int walking);

#ifdef __cplusplus
}
#endif
