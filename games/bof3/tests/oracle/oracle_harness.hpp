#pragma once

// Executable Differential Oracle Harness driving real compiled bof3-decomp
// (e95391534d) functions and tables directly in-process against bof3::sim_rules.
// Supports both synthetic zero-disc unit oracle checks (always run in ctest)
// and optional real-disc differential verification when BOF3_DISC is set.

#include <bof3/sim/rules/combat_rules.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <memory>
#include <span>
#include <vector>

namespace bof3::oracle {

using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

struct FieldMismatch {
    Str context{};
    Str field{};
    Str expected{};
    Str actual{};
};

// Structured differential mismatch accumulator.
class GameStateDiff {
public:
    void ExpectEqualI64(StrView context, StrView field, i64 expected, i64 actual);
    void ExpectEqualBool(StrView context, StrView field, bool expected, bool actual);
    void ExpectEqualStr(StrView context, StrView field, StrView expected, StrView actual);

    [[nodiscard]] bool HasDivergence() const noexcept { return !m_mismatches.empty(); }
    [[nodiscard]] usize DivergenceCount() const noexcept { return m_mismatches.size(); }
    [[nodiscard]] u64 AssertionCount() const noexcept { return m_assertions; }
    [[nodiscard]] Span<const FieldMismatch> Mismatches() const noexcept { return m_mismatches; }
    [[nodiscard]] Str FormatSummary(usize max_entries = 16u) const;

private:
    static constexpr usize kMaxStoredMismatches = 64u;
    std::vector<FieldMismatch> m_mismatches{};
    u64 m_assertions = 0u;
};

struct OracleTurnOrderOutput {
    std::vector<u8> order{};
    std::vector<i16> speeds{};
};

struct OracleExTurnOutput {
    u8 party_flag = 0u;
    std::array<bool, 3u> party_preemptive{};
    std::array<bool, 8u> enemy_preemptive{};
};

struct OracleTableView {
    Span<const i32> physical_damage_multipliers{};
    Span<const i16> holy_resistance_rates{};
    Span<const u16> battle_damage_rates{};
    Span<const i16> element_hit_rates{};
    Span<const i16> element_damage_rates{};
    Span<const i16> holy_hit_rates{};
    Span<const i16> heal_rates{};
    Span<const i16> damage_variance{};
    Span<const u8> guard_spread_percents{};
    Span<const u16> turn_priority_multipliers{};
    Span<const u8> level_thresholds{};
    Span<const u8> gene_ap_costs{};
};

// Headless in-process oracle executing compiled bof3-decomp (e95391534d) code
// under strict --vanilla (0-LSB retail) mode.
class DecompOracle {
public:
    DecompOracle();
    ~DecompOracle();
    DecompOracle(const DecompOracle&) = delete;
    DecompOracle& operator=(const DecompOracle&) = delete;

    // Resets PSX arenas, guest RAM, and bof3-decomp static state cleanly.
    void ResetState();
    static void SeedRng(u32 seed) noexcept;

    [[nodiscard]] static OracleTableView ReadCompiledTables() noexcept;
    [[nodiscard]] static std::array<u8, 3u> ReadCompiledDragonRecipe(usize row) noexcept;
    [[nodiscard]] static std::array<i8, 14u> ReadCompiledGeneAffinities(usize gene) noexcept;
    [[nodiscard]] static std::array<u8, 5u> ReadCompiledSpecialFormMults(usize slot) noexcept;
    [[nodiscard]] static std::array<u8, 9u> ReadCompiledSpecialFormResistances(usize slot) noexcept;

    // --- Direct in-process calls into real bof3-decomp combat functions ---
    [[nodiscard]] static sim_rules::PhysicalDamageResult
    RunBattleCalcDamage(const sim_rules::PhysicalDamageRequest& req, u32 rng_seed);
    [[nodiscard]] static i16 RunBattleRollActionDamage(const sim_rules::MagicDamageRequest& req, u32 rng_seed);
    [[nodiscard]] static i16 RunBattleSumElementDamage(const std::array<u8, 9u>& resistances, u16 element_mask,
                                                       bool target_is_player);
    [[nodiscard]] static i16 RunBattleRollHpDamage(const sim_rules::BreathDamageRequest& req, u32 rng_seed);
    [[nodiscard]] static i32 RunBattleCalcHeal(const sim_rules::HealRequest& req, bool target_is_player);
    [[nodiscard]] static i16 RunBattleScaleStat(i32 stat, i32 percent);
    [[nodiscard]] static i16 RunBattleScaleByPercent(i32 base, i32 percent);
    [[nodiscard]] static i16 RunBattleScaleRate(i32 base, i32 percent);
    [[nodiscard]] static sim_rules::BattlerBaseStats RunBattleRescaleStats(const sim_rules::StatRescaleRequest& req);
    [[nodiscard]] static OracleExTurnOutput RunBattleFlagPreemptiveTurns(Span<const u16> party_agilities,
                                                                         Span<const u16> enemy_agilities);
    [[nodiscard]] static OracleTurnOrderOutput RunBattleBuildTurnOrder(Span<const sim_rules::TurnSpeedEntry> entries,
                                                                       u32 rng_seed);
    [[nodiscard]] static i16 RunBattleSetPoisonDamage(u16 hp, bool is_player);
    [[nodiscard]] static bool RunBattleRollStatusRecovery(u8 counter, u8 status_res, bool is_player, u32 rng_seed);
    [[nodiscard]] static bool RunBattleRollStatusHit(const sim_rules::StatusInflictionRequest& req,
                                                     bool target_is_player, u32 rng_seed);
    [[nodiscard]] static bool RunBattleRollElementHit(const sim_rules::StatusInflictionRequest& req,
                                                      bool target_is_player, u32 rng_seed);

    // --- Direct in-process calls into real bof3-decomp progression/shop/dragon functions ---
    [[nodiscard]] static std::array<u32, 3u> RunBattleGivePartyExp(const std::array<u32, 3u>& initial_exp,
                                                                   const std::array<bool, 3u>& eligible, i32 exp_gain);
    [[nodiscard]] static sim_rules::CharacterProgressionState
    RunCharApplyLevelUps(const sim_rules::CharacterProgressionState& state,
                         Span<const sim_rules::LevelGrowthEntry> growth_table);
    [[nodiscard]] static sim_rules::ZennyUpdateResult RunPartyAddZenny(u32 initial_zenny, i32 amount);
    [[nodiscard]] static sim_rules::ZennyUpdateResult RunPartySpendZenny(u32 initial_zenny, u32 amount);
    [[nodiscard]] static i32 RunShopApplyPercent(i32 value, i32 percent);
    [[nodiscard]] static u32 RunShopGetSellPrice(u8 category, i32 item_id, u16 base_price, bool antique_shop);
    [[nodiscard]] static sim_rules::DragonSpliceResult
    RunBattleEnterDragonForm(const sim_rules::DragonSpliceRequest& req, u32 rng_seed);

private:
    std::vector<u8> m_psx_arenas{};
    std::vector<u8> m_psx_scratchpad{};
};

} // namespace bof3::oracle
