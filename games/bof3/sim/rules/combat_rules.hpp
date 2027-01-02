#pragma once

// Pure stateless C++23 combat rules governed by RuleLimits (Classic1to1 exact
// integer parity with bof3-decomp vs UnlockedModern 64-bit uncapped arithmetic).
// Headless: zero GPU, zero audio, zero filesystem, zero decomp headers.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <span>
#include <vector>

namespace bof3::sim_rules {

using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Span;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

enum class RuleMode : u8 {
    Classic1to1 = 0u,
    UnlockedModern = 1u,
};

struct RuleLimits {
    RuleMode mode = RuleMode::UnlockedModern;
    bool fix_enemy_focus_stack = false;
    bool fix_enemy_chip_band = false;
    i64 max_damage = 0; // 0 = uncapped 64-bit saturating
    i64 max_hp = 0;     // 0 = uncapped
    i64 max_ap = 0;     // 0 = uncapped
    i64 max_stat = 0;   // 0 = uncapped
    i64 max_exp = 0;    // 0 = uncapped
    i64 max_zenny = 0;  // 0 = uncapped
    i64 max_level = 0;  // 0 = uncapped

    [[nodiscard]] constexpr bool IsClassic() const noexcept { return mode == RuleMode::Classic1to1; }

    [[nodiscard]] static constexpr RuleLimits Classic1to1() noexcept {
        constexpr i64 kThreeDigitMax = 1000 - 1;
        constexpr i64 kFourDigitMax = 10000 - 1;
        constexpr i64 kSevenDigitMax = 10'000'000 - 1;
        return RuleLimits{
            .mode = RuleMode::Classic1to1,
            .fix_enemy_focus_stack = false,
            .fix_enemy_chip_band = false,
            .max_damage = kFourDigitMax,
            .max_hp = kThreeDigitMax,
            .max_ap = kThreeDigitMax,
            .max_stat = kThreeDigitMax,
            .max_exp = kSevenDigitMax,
            .max_zenny = kSevenDigitMax,
            .max_level = 99,
        };
    }

    [[nodiscard]] static constexpr RuleLimits UnlockedModern() noexcept {
        return RuleLimits{
            .mode = RuleMode::UnlockedModern,
            .fix_enemy_focus_stack = true,
            .fix_enemy_chip_band = true,
        };
    }
};

// Deterministic PS1-compatible LCG stream (identical to PsyQ rand()/srand()).
struct DeterministicRng {
    u32 state = 1u;

    constexpr void Seed(u32 seed) noexcept { state = seed; }

    [[nodiscard]] constexpr i32 NextRand() noexcept {
        state = state * 1103515245u + 12345u;
        return static_cast<i32>((state >> 16u) & 0x7FFFu);
    }

    [[nodiscard]] constexpr i32 Mask(i32 mask) noexcept { return NextRand() & mask; }
    [[nodiscard]] constexpr i32 Mod(i32 divisor) noexcept { return divisor > 0 ? (NextRand() % divisor) : 0; }
    [[nodiscard]] constexpr i32 Percent() noexcept { return Mod(100); }
};

// Canonical element bitmasks matching retail battle resistance slots.
inline constexpr u16 kElemFire = 1u << 0u;
inline constexpr u16 kElemFrost = 1u << 1u;
inline constexpr u16 kElemElectric = 1u << 2u;
inline constexpr u16 kElemEarth = 1u << 3u;
inline constexpr u16 kElemWind = 1u << 4u;
inline constexpr u16 kElemHoly = 1u << 5u;
inline constexpr u16 kElemPsionic = 1u << 6u;
inline constexpr u16 kElemStatus = 1u << 7u;
inline constexpr u16 kElemDeath = 1u << 8u;
inline constexpr u16 kElemFiveMask = kElemFire | kElemFrost | kElemElectric | kElemEarth | kElemWind;
inline constexpr u16 kElemAllMask = (1u << 9u) - 1u;

// Canonical status bitmasks.
inline constexpr u16 kStatusRegenHalf = 1u << 0u;
inline constexpr u16 kStatusParalyzed = 1u << 2u;
inline constexpr u16 kStatusBlind = 1u << 3u;
inline constexpr u16 kStatusSilenced = 1u << 4u;
inline constexpr u16 kStatusConfused = 1u << 5u;
inline constexpr u16 kStatusSleeping = 1u << 6u;
inline constexpr u16 kStatusPoisoned = 1u << 7u;
inline constexpr u16 kStatusPetrified = 1u << 8u;
inline constexpr u16 kStatusEgg = 1u << 11u;
inline constexpr u16 kStatusLowHp = 1u << 13u;
inline constexpr u16 kStatusKo = 1u << 14u;

struct ItemTarget {
    i64 hp, ap, max_hp, max_ap;
    u16 status;
};
struct ItemRecovery {
    i64 hp{}, ap{};
    u16 cured{};
    [[nodiscard]] constexpr bool Effective() const noexcept { return hp > 0 || ap > 0 || cured != 0u; }
};
[[nodiscard]] constexpr ItemRecovery ResolveRecovery(u32 item, ItemTarget target) noexcept {
    enum : u8 {
        Apple = 1,
        Bread,
        Herb,
        Vitamin,
        Multivitamin,
        Vitamins,
        WisdomSeed,
        WisdomFruit,
        CrocTear,
        Antidote,
        EyeDrops,
        Mochi,
        Panacea,
        Ammonia,
        Tears
    };
    constexpr i64 kSmallRecovery = 20;
    constexpr i64 kHerbRecovery = 40;
    constexpr i64 kLargeRecovery = 100;
    constexpr u16 kAilments = kStatusParalyzed | kStatusBlind | kStatusSilenced | kStatusConfused | kStatusSleeping |
                              kStatusPoisoned | kStatusPetrified;
    if (target.hp <= 0 || (target.status & kStatusKo)) {
        if (item == Ammonia) return {.hp = 1, .cured = kStatusKo};
        if (item == Tears)
            return {.hp = target.max_hp, .cured = static_cast<u16>(target.status & (kAilments | kStatusKo))};
        return {};
    }
    const auto hp = std::max<i64>(0, target.max_hp - target.hp);
    const auto ap = std::max<i64>(0, target.max_ap - target.ap);
    switch (item) {
    case Apple:
    case Bread:
        return {.hp = std::min<i64>(kSmallRecovery, hp)};
    case Herb:
        return {.hp = std::min<i64>(kHerbRecovery, hp)};
    case Vitamin:
    case Vitamins:
        return {.hp = std::min<i64>(kLargeRecovery, hp)};
    case Multivitamin:
        return {.hp = hp};
    case WisdomSeed:
        return {.ap = std::min<i64>(kSmallRecovery, ap)};
    case WisdomFruit:
        return {.ap = std::min<i64>(kLargeRecovery, ap)};
    case Antidote:
        return {.cured = static_cast<u16>(target.status & kStatusPoisoned)};
    case EyeDrops:
        return {.cured = static_cast<u16>(target.status & kStatusBlind)};
    case Mochi:
        return {.cured = static_cast<u16>(target.status & kStatusPetrified)};
    case Panacea:
        return {.cured = static_cast<u16>(target.status & kAilments)};
    case Tears:
        return {.hp = hp, .cured = static_cast<u16>(target.status & kAilments)};
    default:
        return {};
    }
}

inline constexpr usize kResistanceSlotCount = 9u;
inline constexpr usize kResistanceRankCount = 8u;

inline constexpr std::array<i32, 8u> kPhysicalDamageMultipliers{{218, 230, 243, 256, 269, 282, 294, 307}};
inline constexpr std::array<i16, 8u> kHolyDamageResistanceRates{{300, 200, 200, 150, 125, 100, 50, 0}};
inline constexpr std::array<i16, 8u> kElementDamageRates{{300, 200, 100, 75, 50, 25, 0, -100}};
inline constexpr std::array<i16, 8u> kMagicDamageVariance{{85, 90, 95, 100, 105, 110, 115, 120}};
inline constexpr std::array<i16, 8u> kElementHitRates{{-1, 150, 100, 75, 50, 25, 0, 0}};
inline constexpr std::array<i16, 8u> kHolyHitRates{{-1, 200, 100, 50, 25, 0, 0, 0}};
inline constexpr std::array<i16, 8u> kHealRates{{-300, -200, -100, 0, 50, 100, 200, 400}};
inline constexpr std::array<u8, 8u> kGuardSpreadPercents{{50u, 50u, 50u, 50u, 60u, 60u, 60u, 70u}};
inline constexpr std::array<u8, 9u> kEnemyChipBandDivisors{{10u, 11u, 12u, 13u, 14u, 15u, 16u, 18u, 20u}};
inline constexpr std::array<u16, 6u> kTurnPriorityMultipliers{{100u, 125u, 150u, 200u, 250u, 0u}};
inline constexpr std::array<std::array<u8, 6u>, 2u> kLevelThresholds{{
    {{16u, 36u, 64u, 99u, 99u, 99u}},
    {{8u, 16u, 32u, 48u, 99u, 99u}},
}};
inline constexpr std::array<std::array<i8, 16u>, 4u> kEnemyAgilityRolls{{
    {{4, 2, 2, 2, 0, 0, 0, 0, 0, 0, -1, -1, -1, -2, -2, -4}},
    {{6, 3, 3, 3, 0, 0, 0, 0, 0, 0, -2, -2, -2, -3, -3, -6}},
    {{8, 4, 4, 4, 0, 0, 0, 0, 0, 0, -3, -3, -3, -4, -4, -8}},
    {{10, 5, 5, 5, 0, 0, 0, 0, 0, 0, -4, -4, -4, -5, -5, -10}},
}};
inline constexpr std::array<u8, 4u> kStatusRecoveryChances{{25u, 50u, 75u, 0u}};
inline constexpr std::array<u8, 8u> kStatusRecoveryPenalties{{200u, 150u, 100u, 75u, 50u, 25u, 0u, 0u}};

struct PhysicalDamageRequest {
    bool attacker_is_player = true;
    bool target_is_player = false;
    i64 attacker_power = 0;
    i64 attacker_level = 1;
    i64 attacker_accuracy = 100;
    u16 attacker_status = 0u;
    bool attacker_power_boost = false;
    u8 attacker_focus_counter = 0u;
    bool attacker_always_hits = false;
    bool demon_slayer_bonus = false;
    bool dragon_slayer_bonus = false;

    i64 target_defense = 0;
    i64 target_evasion = 0;
    u16 target_status = 0u;
    bool target_defending = false;
    bool target_immune = false;
    bool target_enemy_evade_flag = false;
    std::array<u8, kResistanceSlotCount> target_resistances{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u};
    Span<const i64> party_defenses{};

    u16 element_mask = 0u;
    u8 party_formation = 0u;
    bool is_critical = false;
};

struct PhysicalDamageResult {
    i64 damage = 0;
    bool hit_landed = true;
    u16 cured_statuses = 0u;
};

struct MagicDamageRequest {
    i64 caster_intelligence = 0;
    i64 target_intelligence = 0;
    i64 base_power = 0;
    u16 element_mask = 0u;
    bool use_special_element_table = false;
    bool target_is_player = false;
    u8 party_formation = 0u;
    bool target_damage_halved = false;
    bool target_immune = false;
    std::array<u8, kResistanceSlotCount> target_resistances{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u};
};

struct BreathDamageRequest {
    i64 caster_hp = 0;
    i64 divisor = 1;
    u16 element_mask = 0u;
    bool target_immune = false;
    std::array<u8, kResistanceSlotCount> target_resistances{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u};
};

struct HealRequest {
    i64 caster_intelligence = 0;
    i64 ability_power = 0;
    u8 target_holy_resistance = 5u;
};

struct StatusInflictionRequest {
    i64 caster_intelligence = 0;
    i64 target_intelligence = 0;
    u16 element_mask = kElemStatus;
    std::array<u8, kResistanceSlotCount> target_resistances{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u};
};

struct BattlerBaseStats {
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    i64 reprisal_chance = 0;
    i64 critical_chance = 0;
    i64 evasion = 0;
    i64 accuracy = 0;
    std::array<u8, kResistanceSlotCount> resistances{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u};
};

struct StatRescaleRequest {
    bool is_player = true;
    BattlerBaseStats base{};
    std::array<i8, 8u> stat_multipliers{};
    bool dragon_form_queued = false;
    bool charging = false;
    bool selection_bonus = false;
    bool is_dragon_form = false;
    u8 dragon_form_id = 0u;
    bool zero_holy_resist = false;
    bool zero_fire_resist = false;
};

struct ExTurnThresholds {
    i64 average = 0;
    i64 maximum = 0;
};

struct TurnSpeedEntry {
    u32 slot = 0u;
    bool is_player = true;
    i64 agility = 0;
    i64 level = 1;
    u8 command_type = 0u;
    u8 ability_type = 0u;
};

struct TurnOrderRank {
    i64 speed = 0;
    u32 slot = 0u;
};

struct StatusTickInput {
    bool dragon_form_queued = false;
    bool has_egg = false;
    bool charging = false;
    u8 charge_counter = 0u;
    u8 status_counter = 0u;
    bool is_player = true;
};

struct StatusTickResult {
    u8 charge_counter = 0u;
    u8 status_counter = 0u;
    bool charge_expired = false;
    bool egg_hatched = false;
};

struct TurnRegenInput {
    bool is_player = true;
    i64 current_hp = 1;
    i64 max_hp = 1;
    u8 party_formation = 0u;
    bool is_peco = false;
    bool is_healing_dragon_form = false;
    bool has_beast_spear = false;
    bool has_life_armor = false;
    u32 regen_accessory_count = 0u;
    u16 status = 0u;
};

// --- Scaling & Resistance helpers ---
[[nodiscard]] i64 ScaleStatValue(i64 stat, i64 percent, const RuleLimits& limits) noexcept;
[[nodiscard]] i64 ScalePercentValue(i64 base, i64 percent, const RuleLimits& limits) noexcept;
[[nodiscard]] i64 ScaleRateValue(i64 base, i64 percent) noexcept;
[[nodiscard]] i8 ClampStatMultiplierDelta(i8 current, i16 delta) noexcept;
[[nodiscard]] i16 SumElementDamageMultiplier(const std::array<u8, kResistanceSlotCount>& resistances,
                                             u16 element_mask) noexcept;
[[nodiscard]] i16 GetSpecialElementDamageRate(const std::array<u8, kResistanceSlotCount>& resistances,
                                              u16 element_mask) noexcept;
[[nodiscard]] i16 GetElementHitRate(const std::array<u8, kResistanceSlotCount>& resistances, u16 element_mask) noexcept;
[[nodiscard]] i16 GetHolyHitRate(const std::array<u8, kResistanceSlotCount>& resistances, u16 rule_mask) noexcept;

// --- Core combat formulas ---
[[nodiscard]] i64 ComputePartyDefense(Span<const i64> party_defenses, i64 target_defense,
                                      const RuleLimits& limits) noexcept;
[[nodiscard]] i64 ScalePhysicalDamage(i64 base_damage, i32 mult_roll, u16 element_mask,
                                      const std::array<u8, kResistanceSlotCount>& target_resistances,
                                      const RuleLimits& limits) noexcept;
[[nodiscard]] PhysicalDamageResult ComputePhysicalDamage(const PhysicalDamageRequest& req, DeterministicRng& rng,
                                                         const RuleLimits& limits) noexcept;
[[nodiscard]] i64 ComputeMagicDamage(const MagicDamageRequest& req, DeterministicRng& rng,
                                     const RuleLimits& limits) noexcept;
[[nodiscard]] i64 ComputeBreathDamage(const BreathDamageRequest& req, DeterministicRng& rng,
                                      const RuleLimits& limits) noexcept;
[[nodiscard]] i64 ComputeHealDelta(const HealRequest& req, const RuleLimits& limits) noexcept;

// --- Hit / Crit / Reprisal / Status / Buffs / Initiative ---
[[nodiscard]] bool RollCriticalHit(i64 critical_chance, DeterministicRng& rng) noexcept;
[[nodiscard]] bool RollReprisal(i64 reprisal_chance, bool forced_reprisal, DeterministicRng& rng) noexcept;
[[nodiscard]] bool RollStatusResisted(const StatusInflictionRequest& req, DeterministicRng& rng) noexcept;
[[nodiscard]] BattlerBaseStats RescaleBattlerStats(const StatRescaleRequest& req, const RuleLimits& limits) noexcept;

[[nodiscard]] ExTurnThresholds ComputeExTurnThresholds(Span<const i64> opponent_agilities,
                                                       const RuleLimits& limits) noexcept;
[[nodiscard]] bool QualifiesForExTurn(i64 agility, ExTurnThresholds thresholds, const RuleLimits& limits) noexcept;
[[nodiscard]] u8 FindLevelThreshold(i64 level, bool is_player) noexcept;
[[nodiscard]] i64 ComputeTurnSpeed(const TurnSpeedEntry& entry, DeterministicRng& rng,
                                   const RuleLimits& limits) noexcept;
void SortTurnOrder(std::span<TurnOrderRank> ranks, const RuleLimits& limits) noexcept;

[[nodiscard]] i64 ComputePoisonDamage(i64 current_hp) noexcept;
[[nodiscard]] bool RollStatusRecovery(u8 turn_counter, u8 status_resistance, DeterministicRng& rng) noexcept;
[[nodiscard]] StatusTickResult TickStatusCounters(const StatusTickInput& input) noexcept;
[[nodiscard]] i64 ComputeTurnRegenHpDelta(const TurnRegenInput& input) noexcept;
[[nodiscard]] u8 ComputeEscapeChance(i64 agility_diff, u8 attempt, bool party_low_hp) noexcept;

} // namespace bof3::sim_rules
