#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum { TURN_SIDE_PARTY = 0, TURN_SIDE_ENEMY = 1, TURN_PROVIDER_RANKS = 22 };

struct TurnOrderThresholds {
    unsigned average;
    unsigned maximum;
};

struct TurnOrderRank {
    int value;
    unsigned index;
};

int session_turn_order_able(int side, int present, unsigned status);
unsigned session_turn_order_threshold(unsigned level, unsigned table, const volatile unsigned char* thresholds,
                                      unsigned count);
int session_turn_order_party_speed(unsigned agility, unsigned command_type, unsigned ability_type, unsigned multiplier);
int session_turn_order_enemy_speed(unsigned agility, int roll);
struct TurnOrderThresholds session_turn_order_preemptive(const unsigned short* agility, unsigned count);
void session_turn_order_sort(struct TurnOrderRank* ranks, unsigned count);

#ifdef __cplusplus
}
#endif
