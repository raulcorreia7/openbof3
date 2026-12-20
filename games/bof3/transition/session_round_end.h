#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct RoundEndRecovery {
    uint16_t status;
    uint8_t counter;
    int recovered;
};

struct RoundEndMessage {
    unsigned event_id;
    int single;
};

struct RoundEndFollowUp {
    uint8_t mode;
    uint8_t step;
    uint8_t pick;
    uint8_t sub_step;
    uint8_t target_flags;
};

struct RoundEndTurn {
    int16_t hp_change;
    int16_t ap_change;
};

int session_round_end_status_applies(int unlocked, unsigned status, unsigned mask);
struct RoundEndRecovery session_round_end_recover_status(unsigned status, unsigned counter, unsigned mask,
                                                         int recovered);
struct RoundEndMessage session_round_end_recovery_message(unsigned count, unsigned multi, unsigned single);
struct RoundEndFollowUp session_round_end_poison_followup(void);
struct RoundEndTurn session_round_end_party_turn(unsigned formation, unsigned character_id, int dragon_form,
                                                 unsigned battle_dragon_form, unsigned weapon, unsigned armor,
                                                 unsigned accessory_first, unsigned accessory_second, unsigned status,
                                                 unsigned hp, unsigned max_hp);
struct RoundEndTurn session_round_end_enemy_turn(unsigned status, unsigned max_hp);
int session_round_end_turn_active(int16_t hp_change, int16_t ap_change);
struct RoundEndFollowUp session_round_end_turn_followup(int16_t hp_change, int16_t ap_change);

#ifdef __cplusplus
}
#endif
