#include "scripting/formula_bridge.hpp"

namespace bof3::scripting {
using namespace core::literals;

f64 EvaluateRule(const sim::RulePipelineRegistry* rules, core::StrID pipeline, f64 base_value,
                 Span<const std::pair<core::StrID, f64>>, entt::entity, entt::entity) {
    (void)rules;
    (void)pipeline;
    return base_value;
}

f64 EvaluateFieldMoveSpeed(const sim::RulePipelineRegistry* rules, f64 base_speed, entt::entity leader) {
    return EvaluateRule(rules, "field.move_speed"_id, base_speed, {}, leader, entt::null);
}

f64 EvaluateFieldEncounterRate(const sim::RulePipelineRegistry* rules, f64 base_chance, entt::entity leader) {
    return EvaluateRule(rules, "field.encounter_rate"_id, base_chance, {}, leader, entt::null);
}

} // namespace bof3::scripting
