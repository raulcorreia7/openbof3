#include <bof3/battle_damage.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/types.hpp>

#include "session_battle_damage.h"
#include "session_combat.h"

#include <limits>
#include <span>

using bof3::i32;
using bof3::u16;
using bof3::u8;

i32 session_battle_scale_damage(i32 damage_value, i32 multiplier, u16 elements, i32 element_modifier, i32 holy_rate) {
    return session_combat().damage.scale_damage(
        bof3::BattleScaleDamageInput{damage_value, multiplier, elements, element_modifier, holy_rate});
}

i32 session_battle_final_damage(i32 damage, bof3::i32 player_attacker) {
    if (!player_attacker || damage == 0) return damage;
    const auto& modifier = session_combat().normal_damage_modifier;
    if (!modifier.active()) return damage;

    const i32 modified = modifier.modulate(damage);
    constexpr i32 low = std::numeric_limits<bof3::i16>::min();
    constexpr i32 high = std::numeric_limits<bof3::i16>::max();
    if (modified < low) return low;
    if (modified > high) return high;
    return modified;
}

i32 session_battle_base_damage(i32 power, i32 defense, bof3::i32 skip_reduction, i32 random_low) {
    return session_combat().damage.base_damage(
        bof3::BattleBaseDamageInput{power, defense, skip_reduction != 0, random_low});
}

i32 session_battle_party_base_damage(i32 power, i32 defense, bof3::u32 party_defense, bof3::i32 skip_reduction,
                                     i32 attacker_level, const bof3::u8* band_divisors, bof3::u32 band_divisor_count,
                                     i32 random_style, i32 random_low) {
    const std::span<const u8> divisors(reinterpret_cast<const u8*>(band_divisors), band_divisor_count);
    return session_combat().damage.party_base_damage(bof3::BattlePartyBaseDamageInput{
        power, defense, party_defense, skip_reduction != 0, attacker_level, divisors, random_style, random_low});
}

bof3::i32 session_battle_party_hit_lands(i32 threshold, i32 percent_roll) {
    return session_combat().damage.party_hit_lands(bof3::BattleHitInput{threshold, percent_roll});
}

bof3::i32 session_battle_enemy_hit_lands(i32 threshold, i32 percent_roll) {
    return session_combat().damage.enemy_hit_lands(bof3::BattleHitInput{threshold, percent_roll});
}

bof3::i32 session_battle_evade_roll(bof3::u32 roll) {
    return session_combat().damage.evade_roll(roll);
}

i32 session_battle_family_damage(i32 damage, bof3::i32 demon_weapon, bof3::i32 demon_target, bof3::i32 dragon_weapon,
                                 bof3::i32 dragon_target) {
    return session_combat().damage.family_damage(bof3::BattleFamilyDamageInput{
        damage, demon_weapon != 0, demon_target != 0, dragon_weapon != 0, dragon_target != 0});
}

bof3::i32 session_battle_status_blocks_hit(bof3::u32 status) {
    return session_combat().damage.status_blocks_hit(static_cast<u16>(status));
}

i32 session_battle_status_blocked_damage(i32 damage, bof3::u32 status) {
    return session_combat().damage.status_blocked_damage(
        bof3::BattleStatusDamageInput{damage, static_cast<u16>(status)});
}

i32 session_battle_status_minimum_damage(i32 damage, bof3::u32 status) {
    return session_combat().damage.status_minimum_damage(
        bof3::BattleStatusDamageInput{damage, static_cast<u16>(status)});
}

i32 session_battle_spread_damage(i32 damage, i32 percent) {
    return session_combat().damage.spread_damage(bof3::BattleSpreadInput{damage, percent});
}

i32 session_battle_critical_damage(i32 damage, i32 bonus) {
    return session_combat().damage.critical_damage(bof3::BattleCriticalInput{damage, bonus});
}

i32 session_battle_formation_damage(i32 damage) {
    return session_combat().damage.formation_damage(damage);
}

i32 session_battle_poison_reduction(i32 damage) {
    return session_combat().damage.poison_reduction(damage);
}

i32 session_battle_immune_damage(i32 damage, bof3::i32 immune) {
    return session_combat().damage.immune_damage(bof3::BattleImmuneInput{damage, immune != 0});
}

i32 session_battle_critical_minimum_damage(i32 damage, bof3::i32 critical) {
    return session_combat().damage.critical_minimum_damage(bof3::BattleMinimumDamageInput{damage, critical != 0});
}
