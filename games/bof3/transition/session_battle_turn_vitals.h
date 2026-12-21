#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    BATTLE_TURN_VITALS_CUE_NONE = 0,
    BATTLE_TURN_VITALS_CUE_PARTY_DAMAGE = 1,
    BATTLE_TURN_VITALS_CUE_PARTY_KO = 2,
    BATTLE_TURN_VITALS_CUE_PARTY_HEAL = 3,
    BATTLE_TURN_VITALS_CUE_ENEMY_HEAL = 4
};

typedef struct BattleTurnVitalsHpInput {
    int64_t hp;
    int64_t max_hp;
    int64_t change;
    uint16_t status;
    uint8_t target_flags;
} BattleTurnVitalsHpInput;

typedef struct BattleTurnVitalsHpResult {
    int64_t remaining;
    uint16_t status;
    uint8_t cue;
    uint8_t lethal;
    uint8_t queue_hp;
    uint8_t queue_ap;
} BattleTurnVitalsHpResult;

typedef struct BattleTurnVitalsCommandInput {
    int64_t ap;
    int64_t cost;
    uint8_t command_type;
} BattleTurnVitalsCommandInput;

typedef struct BattleTurnVitalsCommandResult {
    int64_t ap;
    uint8_t command_type;
    uint8_t paid;
    uint8_t deducted;
} BattleTurnVitalsCommandResult;

struct BattleTurnVitalsHpResult session_battle_turn_vitals_apply_party_hp(struct BattleTurnVitalsHpInput input);
struct BattleTurnVitalsHpResult session_battle_turn_vitals_apply_enemy_hp(struct BattleTurnVitalsHpInput input);
int64_t session_battle_turn_vitals_cap_hp(int64_t candidate, int64_t max_hp);
struct BattleTurnVitalsCommandResult session_battle_turn_vitals_pay_command(struct BattleTurnVitalsCommandInput input);

#ifdef __cplusplus
}
#endif
