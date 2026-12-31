#pragma once

// Integrates stateless combat, economy, and progression rules with
// bof3::core::RulePipelines so Luau mods can override or chain any rule live
// (while Classic1to1 with empty pipelines yields 1:1 bof3-decomp results).

#include <bof3/sim/rules/combat_rules.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/sim/rule_pipeline.hpp>

#include <span>
#include <utility>

namespace bof3::sim_rules {

using ::core::f64;
using ::core::FrameArena;
using ::core::StrID;
using ::core::StrView;

class RuleEngine {
public:
    explicit RuleEngine(sim::RulePipelineRegistry* registry = nullptr, RuleLimits limits = RuleLimits::UnlockedModern(),
                        FrameArena* arena = nullptr) noexcept;

    void SetRegistry(sim::RulePipelineRegistry* registry) noexcept { m_registry = registry; }
    void SetLimits(RuleLimits limits) noexcept { m_limits = limits; }
    void SetArena(FrameArena* arena) noexcept { m_arena = arena; }

    [[nodiscard]] sim::RulePipelineRegistry* Registry() const noexcept { return m_registry; }
    [[nodiscard]] const RuleLimits& Limits() const noexcept { return m_limits; }

    // Evaluates a named pipeline against a base scalar value (falls back cleanly when empty/null).
    [[nodiscard]] i64 ApplyRulePipeline(StrID pipeline, i64 base_value, StrView tag = {},
                                        Span<const std::pair<StrView, f64>> params = {}) const;

    // --- Pipeline-integrated combat rules ---
    [[nodiscard]] PhysicalDamageResult EvaluatePhysicalDamage(const PhysicalDamageRequest& req,
                                                              DeterministicRng& rng) const;
    [[nodiscard]] i64 EvaluateMagicDamage(const MagicDamageRequest& req, DeterministicRng& rng) const;
    [[nodiscard]] i64 EvaluateBreathDamage(const BreathDamageRequest& req, DeterministicRng& rng) const;
    [[nodiscard]] i64 EvaluateHealDelta(const HealRequest& req) const;
    [[nodiscard]] i64 EvaluateTurnSpeed(const TurnSpeedEntry& entry, DeterministicRng& rng) const;
    [[nodiscard]] bool EvaluateExTurn(i64 agility, ExTurnThresholds thresholds) const;
    [[nodiscard]] u8 EvaluateEscapeChance(i64 agility_diff, u8 attempt, bool party_low_hp) const;

    // --- Pipeline-integrated progression & economy rules ---
    [[nodiscard]] i64 EvaluateExpShare(i64 total_exp, u32 eligible_recipients) const;
    [[nodiscard]] i64 EvaluateBattleZenny(i64 base_zenny, bool has_midas_stone) const;
    [[nodiscard]] LevelUpOutcome EvaluateLevelUps(const CharacterProgressionState& state,
                                                  Span<const LevelGrowthEntry> growth_table) const;
    [[nodiscard]] i64 EvaluateDragonApUpkeep(i64 total_gene_ap_cost, u8 dragon_form_id = 0u) const;
    [[nodiscard]] i64 EvaluateShopBuyPrice(i64 base_price, u32 discount_percent, u32 item_category = 0u,
                                           u32 item_id = 0u) const;
    [[nodiscard]] i64 EvaluateShopSellPrice(i64 base_price, u32 item_category, u32 item_id, bool is_antique_shop) const;

private:
    sim::RulePipelineRegistry* m_registry = nullptr;
    RuleLimits m_limits = RuleLimits::UnlockedModern();
    FrameArena* m_arena = nullptr;
};

} // namespace bof3::sim_rules
