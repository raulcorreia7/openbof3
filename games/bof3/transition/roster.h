#pragma once

#ifdef __cplusplus
namespace bof3 {
struct PartyRoster;
}
const bof3::PartyRoster& session_roster();
extern "C" {
#endif

// Only these fields transfer between actors. The command's ability id,
// task headers and remaining work variables stay at their original slots.
struct RosterRow {
    unsigned char character;
    struct {
        unsigned char facing;
        signed char layer;
        unsigned char flags;
        int x, y, z;
    } placement;
    struct {
        int vars[3];
        unsigned char type, target;
    } command;
};
void roster_exchange(struct RosterRow* first, struct RosterRow* second, int hold_position);
unsigned roster_initiative(unsigned active, unsigned (*draw)(void), unsigned (*chance)(unsigned),
                           void (*mark)(unsigned));

struct RosterOrders {
    unsigned char *field, *battle;
    unsigned capacity, active;
    unsigned char empty;
};
struct RosterFollower {
    unsigned mode, step;
};
static const unsigned char ROSTER_FULL = 0, ROSTER_APPENDED = 1, ROSTER_REPLACED = 2;

unsigned roster_count(const unsigned char* order, unsigned size, unsigned char empty);
unsigned roster_add(struct RosterOrders rows, unsigned char id, const unsigned char* locked);
int roster_remove(struct RosterOrders rows, unsigned char id, void (*select)(unsigned), void (*move)(unsigned));
unsigned roster_formation(unsigned remaining, unsigned formation);
int roster_switch(int busy, const struct RosterFollower* followers, unsigned count, const unsigned char* allowed,
                  unsigned allowed_count);

#ifdef __cplusplus
}
#endif
