#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int32_t session_battle_scale_damage(int32_t damage_value, int32_t multiplier, uint16_t elements,
                                    int32_t element_modifier, int32_t holy_rate);
/* Applies the active final-damage modifier once to a player-attributed hit, saturating to the s16 hit domain.
   Zero damage (miss/immune) and enemy hits pass through unchanged. */
int32_t session_battle_final_damage(int32_t damage, int player_attacker);
int32_t session_battle_base_damage(int32_t power, int32_t defense, int skip_reduction, int32_t random_low);
int32_t session_battle_party_base_damage(int32_t power, int32_t defense, unsigned party_defense, int skip_reduction,
                                         int32_t attacker_level, const unsigned char* band_divisors,
                                         unsigned band_divisor_count, int32_t random_style, int32_t random_low);
int session_battle_party_hit_lands(int32_t threshold, int32_t percent_roll);
int session_battle_enemy_hit_lands(int32_t threshold, int32_t percent_roll);
int session_battle_evade_roll(unsigned roll);
int32_t session_battle_family_damage(int32_t damage, int demon_weapon, int demon_target, int dragon_weapon,
                                     int dragon_target);
int session_battle_status_blocks_hit(unsigned status);
int32_t session_battle_status_blocked_damage(int32_t damage, unsigned status);
int32_t session_battle_status_minimum_damage(int32_t damage, unsigned status);
int32_t session_battle_spread_damage(int32_t damage, int32_t percent);
int32_t session_battle_critical_damage(int32_t damage, int32_t bonus);
int32_t session_battle_formation_damage(int32_t damage);
int32_t session_battle_poison_reduction(int32_t damage);
int32_t session_battle_immune_damage(int32_t damage, int immune);
int32_t session_battle_critical_minimum_damage(int32_t damage, int critical);

#ifdef __cplusplus
}
#endif
