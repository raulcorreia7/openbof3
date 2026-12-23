#pragma once

// Zero-allocation bridge from native BOF3 gameplay formulas into sim::RulePipelineRegistry.

#include <bof3/types.hpp>
#include <engine/sim/rule_pipeline.hpp>

#include <entt/entity/entity.hpp>
#include <utility>

namespace bof3::scripting {

using namespace core;

inline constexpr f64 kExTurnThreshold = 0.5;

[[nodiscard]] f64 EvaluateRule(const sim::RulePipelineRegistry* rules, core::StrID pipeline, f64 base_value,
                               Span<const std::pair<core::StrID, f64>> vars = {}, entt::entity source = entt::null,
                               entt::entity target = entt::null);

[[nodiscard]] f64 EvaluateRuleNamed(const sim::RulePipelineRegistry* rules, core::StrID pipeline, f64 base_value,
                                    StrView tag = {}, Span<const std::pair<StrView, f64>> params = {},
                                    entt::entity source = entt::null, entt::entity target = entt::null);

[[nodiscard]] f64 EvaluateBattleDamage(const sim::RulePipelineRegistry* rules, f64 base_damage,
                                       entt::entity attacker = entt::null, entt::entity defender = entt::null,
                                       StrView tag = {}, Span<const std::pair<StrView, f64>> params = {});

[[nodiscard]] f64 EvaluateBattleHit(const sim::RulePipelineRegistry* rules, f64 base_hit_pct,
                                    entt::entity attacker = entt::null, entt::entity defender = entt::null,
                                    Span<const std::pair<StrView, f64>> params = {});

[[nodiscard]] f64 EvaluateBattleCrit(const sim::RulePipelineRegistry* rules, f64 base_crit_pct,
                                     entt::entity attacker = entt::null, entt::entity defender = entt::null,
                                     StrView tag = {}, Span<const std::pair<StrView, f64>> params = {});

[[nodiscard]] f64 EvaluateBattleTurnSpeed(const sim::RulePipelineRegistry* rules, f64 base_speed,
                                          entt::entity actor = entt::null,
                                          Span<const std::pair<StrView, f64>> params = {});

[[nodiscard]] f64 EvaluateBattleExTurn(const sim::RulePipelineRegistry* rules, f64 base_flag,
                                       entt::entity actor = entt::null,
                                       Span<const std::pair<StrView, f64>> params = {});

[[nodiscard]] f64 EvaluateBattleEscape(const sim::RulePipelineRegistry* rules, f64 base_chance,
                                       Span<const std::pair<StrView, f64>> params = {});

[[nodiscard]] f64 EvaluateBattleExp(const sim::RulePipelineRegistry* rules, f64 base_exp,
                                    entt::entity recipient = entt::null,
                                    Span<const std::pair<StrView, f64>> params = {});

[[nodiscard]] f64 EvaluateBattleZenny(const sim::RulePipelineRegistry* rules, f64 base_zenny,
                                      Span<const std::pair<StrView, f64>> params = {});

[[nodiscard]] f64 EvaluateCharacterStat(const sim::RulePipelineRegistry* rules, f64 base_gain,
                                        entt::entity member = entt::null, StrView stat_name = {},
                                        Span<const std::pair<StrView, f64>> params = {});

[[nodiscard]] f64 EvaluateDragonApDrain(const sim::RulePipelineRegistry* rules, f64 base_cost,
                                        entt::entity actor = entt::null,
                                        Span<const std::pair<StrView, f64>> params = {});

[[nodiscard]] f64 EvaluateFieldMoveSpeed(const sim::RulePipelineRegistry* rules, f64 base_speed,
                                         entt::entity leader = entt::null);

[[nodiscard]] f64 EvaluateFieldEncounterRate(const sim::RulePipelineRegistry* rules, f64 base_chance,
                                             entt::entity leader = entt::null);

[[nodiscard]] f64 EvaluateShopBuyPrice(const sim::RulePipelineRegistry* rules, f64 base_price, u32 item_id = 0u,
                                       u32 store_index = 0u);

[[nodiscard]] f64 EvaluateShopSellPrice(const sim::RulePipelineRegistry* rules, f64 base_price, u32 item_id = 0u,
                                        u32 store_index = 0u, bool antique_buyer = false);

[[nodiscard]] f64 EvaluateFishingTension(const sim::RulePipelineRegistry* rules, f64 base_tension_rate,
                                         u32 fish_id = 0u, f64 current_tension = 0.0, bool fast_reel = false);

[[nodiscard]] f64 EvaluateFairyGrowth(const sim::RulePipelineRegistry* rules, f64 base_growth, StrView metric = {},
                                      u32 culture = 0u, usize roster_size = 0u);

} // namespace bof3::scripting
