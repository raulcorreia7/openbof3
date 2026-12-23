#include "scripting/formula_bridge.hpp"

#include <engine/sim/luau_host.hpp>

#include <array>
#include <cmath>

namespace bof3::scripting {
using namespace core::literals;

namespace {

[[nodiscard]] sim::RulePipeline<sim::LuauRuleContext>* LookupActivePipeline(const sim::RulePipelineRegistry* rules,
                                                                            core::StrID pipeline) noexcept {
    if (rules == nullptr || pipeline.empty()) return nullptr;
    // RulePipelineRegistry::find and RulePipeline::Execute lack const overloads in engine/sim.
    auto* mutable_rules = const_cast<sim::RulePipelineRegistry*>(rules);
    auto* pipe = mutable_rules->find<sim::LuauRuleContext>(pipeline);
    if (pipe == nullptr || pipe->size() == 0u || pipe->Dispatching()) return nullptr;
    return pipe;
}

void InsertEntityParam(sim::LuauRuleContext& ctx, StrView key, entt::entity entity) {
    if (entity != entt::null) {
        ctx.params.insert_or_assign(Str{key}, static_cast<f64>(entt::to_integral(entity)));
    }
}

[[nodiscard]] f64 ExecutePipeline(sim::RulePipeline<sim::LuauRuleContext>& pipe, sim::LuauRuleContext& ctx,
                                  f64 base_value) {
    (void)pipe.Execute(ctx);
    return std::isfinite(ctx.value) ? ctx.value : base_value;
}

} // namespace

f64 EvaluateRule(const sim::RulePipelineRegistry* rules, core::StrID pipeline, f64 base_value,
                 Span<const std::pair<core::StrID, f64>> vars, entt::entity source, entt::entity target) {
    auto* pipe = LookupActivePipeline(rules, pipeline);
    if (pipe == nullptr) return base_value;

    sim::LuauRuleContext ctx{};
    ctx.value = base_value;
    const usize extra_entities = (source != entt::null ? 1u : 0u) + (target != entt::null ? 1u : 0u);
    if (!vars.empty() || extra_entities > 0u) {
        ctx.params.reserve(vars.size() + extra_entities);
    }
    const auto& interner = core::GlobalInterner();
    for (const auto& [key, val] : vars) {
        if (!std::isfinite(val)) continue;
        const StrView name = interner.Resolve(key).View();
        if (!name.empty()) {
            ctx.params.insert_or_assign(Str{name}, val);
        }
    }
    InsertEntityParam(ctx, "source", source);
    InsertEntityParam(ctx, "target", target);
    return ExecutePipeline(*pipe, ctx, base_value);
}

f64 EvaluateRuleNamed(const sim::RulePipelineRegistry* rules, core::StrID pipeline, f64 base_value, StrView tag,
                      Span<const std::pair<StrView, f64>> params, entt::entity source, entt::entity target) {
    auto* pipe = LookupActivePipeline(rules, pipeline);
    if (pipe == nullptr) return base_value;

    sim::LuauRuleContext ctx{};
    ctx.value = base_value;
    if (!tag.empty()) ctx.tag.assign(tag);
    const usize extra_entities = (source != entt::null ? 1u : 0u) + (target != entt::null ? 1u : 0u);
    if (!params.empty() || extra_entities > 0u) {
        ctx.params.reserve(params.size() + extra_entities);
    }
    for (const auto& [key, val] : params) {
        if (!key.empty() && std::isfinite(val)) {
            ctx.params.insert_or_assign(Str{key}, val);
        }
    }
    InsertEntityParam(ctx, "source", source);
    InsertEntityParam(ctx, "target", target);
    return ExecutePipeline(*pipe, ctx, base_value);
}

f64 EvaluateBattleDamage(const sim::RulePipelineRegistry* rules, f64 base_damage, entt::entity attacker,
                         entt::entity defender, StrView tag, Span<const std::pair<StrView, f64>> params) {
    return EvaluateRuleNamed(rules, "battle.damage"_id, base_damage, tag, params, attacker, defender);
}

f64 EvaluateBattleHit(const sim::RulePipelineRegistry* rules, f64 base_hit_pct, entt::entity attacker,
                      entt::entity defender, Span<const std::pair<StrView, f64>> params) {
    return EvaluateRuleNamed(rules, "battle.hit"_id, base_hit_pct, {}, params, attacker, defender);
}

f64 EvaluateBattleCrit(const sim::RulePipelineRegistry* rules, f64 base_crit_pct, entt::entity attacker,
                       entt::entity defender, StrView tag, Span<const std::pair<StrView, f64>> params) {
    return EvaluateRuleNamed(rules, "battle.crit"_id, base_crit_pct, tag, params, attacker, defender);
}

f64 EvaluateBattleTurnSpeed(const sim::RulePipelineRegistry* rules, f64 base_speed, entt::entity actor,
                            Span<const std::pair<StrView, f64>> params) {
    return EvaluateRuleNamed(rules, "battle.turn_speed"_id, base_speed, {}, params, actor, entt::null);
}

f64 EvaluateBattleExTurn(const sim::RulePipelineRegistry* rules, f64 base_flag, entt::entity actor,
                         Span<const std::pair<StrView, f64>> params) {
    return EvaluateRuleNamed(rules, "battle.ex_turn"_id, base_flag, {}, params, actor, entt::null);
}

f64 EvaluateBattleEscape(const sim::RulePipelineRegistry* rules, f64 base_chance,
                         Span<const std::pair<StrView, f64>> params) {
    return EvaluateRuleNamed(rules, "battle.escape"_id, base_chance, {}, params);
}

f64 EvaluateBattleExp(const sim::RulePipelineRegistry* rules, f64 base_exp, entt::entity recipient,
                      Span<const std::pair<StrView, f64>> params) {
    return EvaluateRuleNamed(rules, "battle.exp"_id, base_exp, {}, params, recipient, entt::null);
}

f64 EvaluateBattleZenny(const sim::RulePipelineRegistry* rules, f64 base_zenny,
                        Span<const std::pair<StrView, f64>> params) {
    return EvaluateRuleNamed(rules, "battle.zenny"_id, base_zenny, {}, params);
}

f64 EvaluateCharacterStat(const sim::RulePipelineRegistry* rules, f64 base_gain, entt::entity member, StrView stat_name,
                          Span<const std::pair<StrView, f64>> params) {
    return EvaluateRuleNamed(rules, "character.stat"_id, base_gain, stat_name, params, member, entt::null);
}

f64 EvaluateDragonApDrain(const sim::RulePipelineRegistry* rules, f64 base_cost, entt::entity actor,
                          Span<const std::pair<StrView, f64>> params) {
    return EvaluateRuleNamed(rules, "dragon.ap_drain"_id, base_cost, {}, params, actor, entt::null);
}

f64 EvaluateFieldMoveSpeed(const sim::RulePipelineRegistry* rules, f64 base_speed, entt::entity leader) {
    return EvaluateRuleNamed(rules, "field.move_speed"_id, base_speed, {}, {}, leader, entt::null);
}

f64 EvaluateFieldEncounterRate(const sim::RulePipelineRegistry* rules, f64 base_chance, entt::entity leader) {
    return EvaluateRuleNamed(rules, "field.encounter_rate"_id, base_chance, {}, {}, leader, entt::null);
}

f64 EvaluateShopBuyPrice(const sim::RulePipelineRegistry* rules, f64 base_price, u32 item_id, u32 store_index) {
    if (LookupActivePipeline(rules, "shop.buy_price"_id) == nullptr) return base_price;
    const std::array<std::pair<StrView, f64>, 2u> params{{
        {"item_id", static_cast<f64>(item_id)},
        {"store_index", static_cast<f64>(store_index)},
    }};
    return EvaluateRuleNamed(rules, "shop.buy_price"_id, base_price, {}, params);
}

f64 EvaluateShopSellPrice(const sim::RulePipelineRegistry* rules, f64 base_price, u32 item_id, u32 store_index,
                          bool antique_buyer) {
    if (LookupActivePipeline(rules, "shop.sell_price"_id) == nullptr) return base_price;
    const std::array<std::pair<StrView, f64>, 3u> params{{
        {"item_id", static_cast<f64>(item_id)},
        {"store_index", static_cast<f64>(store_index)},
        {"antique_buyer", antique_buyer ? 1.0 : 0.0},
    }};
    return EvaluateRuleNamed(rules, "shop.sell_price"_id, base_price, {}, params);
}

f64 EvaluateFishingTension(const sim::RulePipelineRegistry* rules, f64 base_tension_rate, u32 fish_id,
                           f64 current_tension, bool fast_reel) {
    if (LookupActivePipeline(rules, "fishing.tension"_id) == nullptr) return base_tension_rate;
    const std::array<std::pair<StrView, f64>, 3u> params{{
        {"fish_id", static_cast<f64>(fish_id)},
        {"tension", current_tension},
        {"fast_reel", fast_reel ? 1.0 : 0.0},
    }};
    return EvaluateRuleNamed(rules, "fishing.tension"_id, base_tension_rate, {}, params);
}

f64 EvaluateFairyGrowth(const sim::RulePipelineRegistry* rules, f64 base_growth, StrView metric, u32 culture,
                        usize roster_size) {
    if (LookupActivePipeline(rules, "fairy.growth"_id) == nullptr) return base_growth;
    const std::array<std::pair<StrView, f64>, 2u> params{{
        {"culture", static_cast<f64>(culture)},
        {"roster_size", static_cast<f64>(roster_size)},
    }};
    return EvaluateRuleNamed(rules, "fairy.growth"_id, base_growth, metric, params);
}

} // namespace bof3::scripting
