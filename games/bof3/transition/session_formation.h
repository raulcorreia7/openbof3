#pragma once
#ifdef __cplusplus
namespace bof3 {
struct BattleMembers;
struct PartyGather;
} // namespace bof3
bof3::BattleMembers session_battle_members();
bof3::PartyGather& session_party_gather();

extern "C" {
#endif

struct FormationPoint {
    int x, y;
};

unsigned session_formation_pick(unsigned draw, const unsigned char* rows, unsigned stride, unsigned offset);
int session_formation_spawn(unsigned chance, unsigned draw);
int session_formation_order(unsigned char* order, unsigned count);
int session_formation_party(unsigned slot, struct FormationPoint origin, struct FormationPoint offset, unsigned facing,
                            unsigned flip, unsigned capacity);
int session_formation_enemy(unsigned slot, struct FormationPoint origin, struct FormationPoint offset, unsigned facing,
                            unsigned probes, unsigned reach);

void session_battle_lineup(unsigned encounter, struct FormationPoint origin);
int session_battle_position(unsigned character, unsigned slot, struct FormationPoint offset, unsigned direction,
                            struct FormationPoint* output);

struct GatherState {
    unsigned active, mode, slot;
    struct FormationPoint origin;
};
struct GatherState session_gather_state(void);
void session_gather_begin(unsigned mode, int x, int y);
void session_gather_stop(void);
void session_gather_cursor(unsigned slot);

struct GatherFrame {
    unsigned count, skipped;
    struct FormationPoint leader;
    int forward, previous_ready, leader_ready;
};
struct GatherPlan {
    unsigned next, row;
    int leader, followers, drop, land, complete;
};
struct GatherPlan session_gather(struct GatherFrame frame);

unsigned formation_row_count(void);
int formation_large(unsigned slot);
int formation_occupied(int enemy, unsigned slot);
int formation_separated(int enemy, struct FormationPoint at, unsigned reach, unsigned other);
int formation_party_probe(unsigned slot, struct FormationPoint at);
void formation_party_write(unsigned slot, struct FormationPoint at);
struct FormationPoint formation_spiral(unsigned probe);
int formation_enemy_probe(unsigned slot, struct FormationPoint at, unsigned reach);

#ifdef __cplusplus
}
#endif
