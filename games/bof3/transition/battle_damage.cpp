#include <bof3/battle_damage.hpp>
#include <bof3/combat_formulas.hpp>

#include "session_battle_damage.h"
#include "session_combat.h"

#include <cstdint>
#include <span>

int32_t session_battle_scale_damage(int32_t damage_value, int32_t multiplier, uint16_t elements,
                                    int32_t element_modifier, int32_t holy_rate) {
    return session_combat().damage.scale_damage(
        bof3::BattleScaleDamageInput{damage_value, multiplier, elements, element_modifier, holy_rate});
}

int32_t session_battle_base_damage(int32_t power, int32_t defense, int skip_reduction, int32_t random_low) {
    return session_combat().damage.base_damage(
        bof3::BattleBaseDamageInput{power, defense, skip_reduction != 0, random_low});
}

int32_t session_battle_party_base_damage(int32_t power, int32_t defense, unsigned party_defense, int skip_reduction,
                                         int32_t attacker_level, const unsigned char* band_divisors,
                                         unsigned band_divisor_count, int32_t random_style, int32_t random_low) {
    const std::span<const std::uint8_t> divisors(reinterpret_cast<const std::uint8_t*>(band_divisors),
                                                 band_divisor_count);
    return session_combat().damage.party_base_damage(bof3::BattlePartyBaseDamageInput{
        power, defense, party_defense, skip_reduction != 0, attacker_level, divisors, random_style, random_low});
}

int session_battle_party_hit_lands(int32_t threshold, int32_t percent_roll) {
    return session_combat().damage.party_hit_lands(bof3::BattleHitInput{threshold, percent_roll});
}

int session_battle_enemy_hit_lands(int32_t threshold, int32_t percent_roll) {
    return session_combat().damage.enemy_hit_lands(bof3::BattleHitInput{threshold, percent_roll});
}

int session_battle_evade_roll(unsigned roll) {
    return session_combat().damage.evade_roll(roll);
}

int32_t session_battle_family_damage(int32_t damage, int demon_weapon, int demon_target, int dragon_weapon,
                                     int dragon_target) {
    return session_combat().damage.family_damage(bof3::BattleFamilyDamageInput{
        damage, demon_weapon != 0, demon_target != 0, dragon_weapon != 0, dragon_target != 0});
}

int session_battle_status_blocks_hit(unsigned status) {
    return session_combat().damage.status_blocks_hit(static_cast<std::uint16_t>(status));
}

int32_t session_battle_status_blocked_damage(int32_t damage, unsigned status) {
    return session_combat().damage.status_blocked_damage(
        bof3::BattleStatusDamageInput{damage, static_cast<std::uint16_t>(status)});
}

int32_t session_battle_status_minimum_damage(int32_t damage, unsigned status) {
    return session_combat().damage.status_minimum_damage(
        bof3::BattleStatusDamageInput{damage, static_cast<std::uint16_t>(status)});
}

int32_t session_battle_spread_damage(int32_t damage, int32_t percent) {
    return session_combat().damage.spread_damage(bof3::BattleSpreadInput{damage, percent});
}

int32_t session_battle_critical_damage(int32_t damage, int32_t bonus) {
    return session_combat().damage.critical_damage(bof3::BattleCriticalInput{damage, bonus});
}

int32_t session_battle_formation_damage(int32_t damage) {
    return session_combat().damage.formation_damage(damage);
}

int32_t session_battle_poison_reduction(int32_t damage) {
    return session_combat().damage.poison_reduction(damage);
}

int32_t session_battle_immune_damage(int32_t damage, int immune) {
    return session_combat().damage.immune_damage(bof3::BattleImmuneInput{damage, immune != 0});
}

int32_t session_battle_critical_minimum_damage(int32_t damage, int critical) {
    return session_combat().damage.critical_minimum_damage(bof3::BattleMinimumDamageInput{damage, critical != 0});
}
