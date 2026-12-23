#pragma once

// Zero-allocation bridge from native BOF3 gameplay formulas into sim::RulePipelineRegistry.

#include <bof3/types.hpp>
#include <engine/sim/rule_pipeline.hpp>

#include <entt/entity/entity.hpp>
#include <utility>

namespace bof3::scripting {

using namespace core;

[[nodiscard]] f64 EvaluateRule(const sim::RulePipelineRegistry* rules, core::StrID pipeline, f64 base_value,
                               Span<const std::pair<core::StrID, f64>> vars = {}, entt::entity source = entt::null,
                               entt::entity target = entt::null);

[[nodiscard]] f64 EvaluateFieldMoveSpeed(const sim::RulePipelineRegistry* rules, f64 base_speed,
                                         entt::entity leader = entt::null);
[[nodiscard]] f64 EvaluateFieldEncounterRate(const sim::RulePipelineRegistry* rules, f64 base_chance,
                                             entt::entity leader = entt::null);

} // namespace bof3::scripting
