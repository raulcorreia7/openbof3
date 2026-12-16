#include <bof3/combat_formulas.hpp>
#include <bof3/compat/battle.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <limits>

#ifdef COMPAT_NATIVE_BATTLE
  #include "scripted.hpp"
  #include "session_combat.h"

extern "C" EncounterChanges compat_battle_dispatch(void* owner, EncounterEvent input) {
    bof3::CombatBindings controls{};
    controls.battle = static_cast<bof3::ScriptedBattle*>(owner);
    return bof3::transition::dispatch_battle(controls, input);
}

const bof3::CombatFormulas& session_combat() {
    static const bof3::CombatFormulas rules{};
    return rules;
}

extern "C" {
int compat_check_vitals(void);
int compat_check_field_health(void);
int compat_check_combat(void);
int compat_check_effects(void);
int compat_check_scripted(void* owner);
int compat_check_entry(void);
std::uint8_t compat_party_ex_turn(std::uint16_t agl, std::uint16_t avg_opp, std::uint16_t max_opp);
std::uint8_t compat_enemy_ex_turn(std::uint16_t agl, std::uint16_t avg_opp, std::uint16_t max_opp);
std::uint8_t compat_escape_chance(std::int32_t diff, std::uint8_t attempt, std::uint8_t low_hp);
std::uint32_t compat_party_defense(const std::uint16_t* defs, std::uint8_t count, std::uint16_t target_def);
std::int32_t compat_poison_damage(std::uint16_t hp, std::uint8_t is_enemy);
}
#endif

bool check_battle_formulas() {
    using namespace bof3::compat;

    constexpr auto upper = std::numeric_limits<std::int64_t>::max();
    constexpr auto lower = std::numeric_limits<std::int64_t>::min();
    using Vitals = bof3::Vitals;
    static_assert(Vitals::adjust({Vitals::Gauge::Health, Vitals::Action::Gain, upper - 1, upper, 5}).value == upper);
    static_assert(Vitals::adjust({Vitals::Gauge::Ability, Vitals::Action::Gain, 7, upper, lower}).value == 0);
    static_assert(Vitals::advance(Vitals::Ailment::Poison, 1000000, false).remaining == 999999);
    static_assert(!Vitals::advance(Vitals::Ailment::Confusion, 0, false).expired);
    static_assert(Vitals::clear_bits(1ULL << 45, 1ULL << 44) == 1ULL << 45);
    static_assert(bof3::battle_party_defense(upper, 1, upper) == upper);
    static_assert(bof3::battle_party_defense(lower, 1, lower) == lower);
    static_assert(bof3::battle_party_defense(-9, 2, -3) == -3);
    static_assert(bof3::battle_party_defense(lower, 1, upper) == 0);
    static_assert(bof3::battle_party_defense(10, 3, 4) == 3);

    // EX turn threshold: agility >= 2 * avg_opp AND agility >= max_opp.
    if (!is_agility_high_for_ex_turn(32, 15, 20)) return false;
    if (is_agility_high_for_ex_turn(29, 15, 20)) return false;
    if (is_agility_high_for_ex_turn(32, 15, 33)) return false;

    // Escape chance buckets, attempt 2 bonus, low HP bonus, and 0x40 cap.
    if (escape_chance(-48, 1, false) != 0x1cu) return false;
    if (escape_chance(-40, 1, false) != 0x20u) return false;
    if (escape_chance(0, 1, false) != 0x28u) return false;
    if (escape_chance(0, 2, false) != 0x30u) return false;
    if (escape_chance(0, 2, true) != 0x38u) return false;
    if (escape_chance(80, 2, true) != 0x40u) return false;

    // Party defense and poison rounding.
    constexpr std::array<std::int64_t, 3> defs{10, 20, 30};
    if (calc_party_defense(defs, 10) != 15) return false;
    if (poison_damage(15) != 2 || poison_damage(14) != 1 || poison_damage(9999) != 1000) return false;

#ifdef COMPAT_NATIVE_BATTLE
    bof3::ScriptedBattle battle;
    if (!compat_check_entry()) return false;
    if (!compat_check_scripted(&battle)) {
        std::fputs("Scripted battle mismatch\n", stderr);
        return false;
    }
    for (std::uint16_t avg = 0; avg <= 40; avg += 5) {
        for (std::uint16_t mx = avg; mx <= 60; mx += 7) {
            for (std::uint16_t agl = 0; agl <= 90; agl += 3) {
                const bool expected = is_agility_high_for_ex_turn(agl, avg, mx);
                if (expected != (compat_party_ex_turn(agl, avg, mx) != 0) ||
                    expected != (compat_enemy_ex_turn(agl, avg, mx) != 0)) {
                    std::fprintf(stderr, "EX turn mismatch agl=%u avg=%u max=%u\n", agl, avg, mx);
                    return false;
                }
            }
        }
    }
    for (std::int32_t diff = -80; diff <= 120; ++diff) {
        for (std::uint8_t attempt = 1; attempt <= 3; ++attempt) {
            for (std::uint8_t low_hp = 0; low_hp <= 1; ++low_hp) {
                const auto portable = escape_chance(diff, attempt, low_hp != 0);
                const auto native = compat_escape_chance(diff, attempt, low_hp);
                if (portable != native) {
                    std::fprintf(stderr, "Escape chance mismatch diff=%d attempt=%u low_hp=%u: %u vs %u\n", diff,
                                 attempt, low_hp, portable, native);
                    return false;
                }
            }
        }
    }
    for (std::uint16_t d0 : {std::uint16_t{0}, std::uint16_t{7}, std::uint16_t{35}, std::uint16_t{200}}) {
        for (std::uint16_t d1 : {std::uint16_t{1}, std::uint16_t{19}, std::uint16_t{88}}) {
            for (std::uint16_t d2 : {std::uint16_t{4}, std::uint16_t{50}, std::uint16_t{120}}) {
                const std::array<std::uint16_t, 3> u16_defs{d0, d1, d2};
                const std::array<std::int64_t, 3> i64_defs{d0, d1, d2};
                for (std::uint8_t count = 1; count <= 3; ++count) {
                    const auto portable = calc_party_defense(std::span{i64_defs}.first(count), d0);
                    const auto native = compat_party_defense(u16_defs.data(), count, d0);
                    if (portable != static_cast<std::int64_t>(native)) {
                        std::fprintf(stderr, "Party defense mismatch count=%u (%u,%u,%u)\n", count, d0, d1, d2);
                        return false;
                    }
                }
            }
        }
    }
    for (std::uint16_t hp = 0; hp <= 9999; hp += 13) {
        const auto portable = poison_damage(hp);
        if (portable != compat_poison_damage(hp, 0) || portable != compat_poison_damage(hp, 1)) {
            std::fprintf(stderr, "Poison damage mismatch hp=%u\n", hp);
            return false;
        }
    }
    if (!compat_check_vitals() || !compat_check_field_health()) return false;
    // World timing is independent of the adapter's byte counters.
    bof3::CombatFormulas alternate{};
    alternate.effects.hold.tick = 1000;
    using Action = bof3::BattleEffects::Action;
    if (alternate.effects.hold.sample(1000) != Action::Advance || alternate.effects.hold.sample(120) != Action::Wait ||
        session_combat().effects.hold.sample(120) != Action::Advance)
        return false;
    if (!compat_check_combat() || !compat_check_effects()) return false;
    std::puts("Matched native Battle_IsPartyAgilityHigh, Battle_IsEnemyAgilityHigh, Battle_CalcEscapeChance, "
              "Battle_CalcPartyDefense, and Battle_SetPoisonDamage");
#endif
    return true;
}
