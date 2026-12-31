#include <bof3/sim/rules/rule_engine.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::sim_rules {
namespace {

using ::core::literals::operator""_id;

[[nodiscard]] i64 RoundFinite(f64 v, i64 fallback) noexcept {
    return std::isfinite(v) ? static_cast<i64>(std::llround(v)) : fallback;
}

} // namespace

RuleEngine::RuleEngine(sim::RulePipelineRegistry* registry, RuleLimits limits, FrameArena* arena) noexcept
    : m_registry(registry), m_limits(limits), m_arena(arena) {}

i64 RuleEngine::ApplyRulePipeline(StrID pipeline, i64 base_value, StrView tag,
                                  Span<const std::pair<StrView, f64>> params) const {
    if (m_registry == nullptr || pipeline.empty()) return base_value;

    if (m_arena != nullptr) {
        if (auto* arena_pipe = m_registry->find<bof3::core::ArenaRuleContext>(pipeline);
            arena_pipe != nullptr && arena_pipe->size() > 0u && !arena_pipe->Dispatching()) {
            std::array<bof3::core::ArenaRuleParam, 16u> arena_params{};
            const usize count = std::min(params.size(), arena_params.size());
            for (usize i = 0u; i < count; ++i) {
                arena_params[i] = bof3::core::ArenaRuleParam{
                    .key = StrID{params[i].first},
                    .value = params[i].second,
                };
            }
            const auto res =
                bof3::core::EvaluateArenaRule(*m_registry, *m_arena, pipeline, static_cast<f64>(base_value), StrID{tag},
                                              Span<const bof3::core::ArenaRuleParam>{arena_params.data(), count});
            if (res.cancelled) return base_value;
            return RoundFinite(res.value, base_value);
        }
    }

    const auto res = bof3::core::EvaluateLuauRule(m_registry, pipeline, static_cast<f64>(base_value), tag, params);
    if (res.cancelled) return base_value;
    return RoundFinite(res.value, base_value);
}

PhysicalDamageResult RuleEngine::EvaluatePhysicalDamage(const PhysicalDamageRequest& req, DeterministicRng& rng) const {
    PhysicalDamageResult res = ComputePhysicalDamage(req, rng, m_limits);
    if (!res.hit_landed || m_registry == nullptr) return res;
    const std::array<std::pair<StrView, f64>, 3u> params{{
        {"attacker_power", static_cast<f64>(req.attacker_power)},
        {"target_defense", static_cast<f64>(req.target_defense)},
        {"element", static_cast<f64>(req.element_mask)},
    }};
    res.damage = ApplyRulePipeline("battle.damage"_id, res.damage, "physical", params);
    if (m_limits.IsClassic()) {
        const i64 cap = m_limits.max_damage > 0 ? m_limits.max_damage : RuleLimits::Classic1to1().max_damage;
        res.damage = std::clamp<i64>(res.damage, -cap, cap);
    }
    return res;
}

i64 RuleEngine::EvaluateMagicDamage(const MagicDamageRequest& req, DeterministicRng& rng) const {
    i64 dmg = ComputeMagicDamage(req, rng, m_limits);
    if (m_registry == nullptr) return dmg;
    const std::array<std::pair<StrView, f64>, 3u> params{{
        {"caster_int", static_cast<f64>(req.caster_intelligence)},
        {"target_int", static_cast<f64>(req.target_intelligence)},
        {"element", static_cast<f64>(req.element_mask)},
    }};
    return ApplyRulePipeline("battle.damage"_id, dmg, "magic", params);
}

i64 RuleEngine::EvaluateBreathDamage(const BreathDamageRequest& req, DeterministicRng& rng) const {
    i64 dmg = ComputeBreathDamage(req, rng, m_limits);
    if (m_registry == nullptr) return dmg;
    const std::array<std::pair<StrView, f64>, 2u> params{{
        {"caster_hp", static_cast<f64>(req.caster_hp)},
        {"element", static_cast<f64>(req.element_mask)},
    }};
    return ApplyRulePipeline("battle.damage"_id, dmg, "breath", params);
}

i64 RuleEngine::EvaluateHealDelta(const HealRequest& req) const {
    const i64 delta = ComputeHealDelta(req, m_limits);
    if (m_registry == nullptr) return delta;
    const std::array<std::pair<StrView, f64>, 2u> params{{
        {"caster_int", static_cast<f64>(req.caster_intelligence)},
        {"ability_power", static_cast<f64>(req.ability_power)},
    }};
    return ApplyRulePipeline("battle.damage"_id, delta, "heal", params);
}

i64 RuleEngine::EvaluateTurnSpeed(const TurnSpeedEntry& entry, DeterministicRng& rng) const {
    const i64 speed = ComputeTurnSpeed(entry, rng, m_limits);
    if (m_registry == nullptr) return speed;
    const std::array<std::pair<StrView, f64>, 2u> params{{
        {"agility", static_cast<f64>(entry.agility)},
        {"level", static_cast<f64>(entry.level)},
    }};
    return ApplyRulePipeline("battle.turn_speed"_id, speed, entry.is_player ? "party" : "enemy", params);
}

bool RuleEngine::EvaluateExTurn(i64 agility, ExTurnThresholds thresholds) const {
    const bool qualifies = QualifiesForExTurn(agility, thresholds, m_limits);
    if (m_registry == nullptr) return qualifies;
    const std::array<std::pair<StrView, f64>, 3u> params{{
        {"agility", static_cast<f64>(agility)},
        {"avg", static_cast<f64>(thresholds.average)},
        {"max", static_cast<f64>(thresholds.maximum)},
    }};
    return ApplyRulePipeline("battle.ex_turn"_id, qualifies ? 1 : 0, "ex_turn", params) != 0;
}

u8 RuleEngine::EvaluateEscapeChance(i64 agility_diff, u8 attempt, bool party_low_hp) const {
    const u8 chance = ComputeEscapeChance(agility_diff, attempt, party_low_hp);
    if (m_registry == nullptr) return chance;
    const std::array<std::pair<StrView, f64>, 2u> params{{
        {"agi_diff", static_cast<f64>(agility_diff)},
        {"attempt", static_cast<f64>(attempt)},
    }};
    return static_cast<u8>(std::clamp<i64>(ApplyRulePipeline("battle.escape"_id, chance, "escape", params), 0, 64));
}

i64 RuleEngine::EvaluateExpShare(i64 total_exp, u32 eligible_recipients) const {
    const i64 share = ComputeExpShare(total_exp, eligible_recipients);
    if (m_registry == nullptr) return share;
    const std::array<std::pair<StrView, f64>, 1u> params{{
        {"recipients", static_cast<f64>(eligible_recipients)},
    }};
    return std::max<i64>(0, ApplyRulePipeline("battle.exp"_id, share, "exp", params));
}

i64 RuleEngine::EvaluateBattleZenny(i64 base_zenny, bool has_midas_stone) const {
    const i64 zenny = ComputeBattleZenny(base_zenny, has_midas_stone);
    if (m_registry == nullptr) return zenny;
    const std::array<std::pair<StrView, f64>, 1u> params{{
        {"midas_stone", has_midas_stone ? 1.0 : 0.0},
    }};
    return std::max<i64>(0, ApplyRulePipeline("battle.zenny"_id, zenny, "zenny", params));
}

LevelUpOutcome RuleEngine::EvaluateLevelUps(const CharacterProgressionState& state,
                                            Span<const LevelGrowthEntry> growth_table) const {
    if (m_registry == nullptr) return ApplyCharacterLevelUps(state, growth_table, m_limits);
    CharacterProgressionState mod_state = state;
    const auto adjust_mod = [&](StrView stat_tag, i64 base_mod) -> i64 {
        const std::array<std::pair<StrView, f64>, 1u> params{{
            {"level", static_cast<f64>(state.level)},
        }};
        return ApplyRulePipeline("master.stat_delta"_id, base_mod, stat_tag, params);
    };
    mod_state.master_mods.hp = adjust_mod("hp", state.master_mods.hp);
    mod_state.master_mods.ap = adjust_mod("ap", state.master_mods.ap);
    mod_state.master_mods.power = adjust_mod("pwr", state.master_mods.power);
    mod_state.master_mods.defense = adjust_mod("def", state.master_mods.defense);
    mod_state.master_mods.agility = adjust_mod("agl", state.master_mods.agility);
    mod_state.master_mods.intelligence = adjust_mod("int", state.master_mods.intelligence);
    return ApplyCharacterLevelUps(mod_state, growth_table, m_limits);
}

i64 RuleEngine::EvaluateDragonApUpkeep(i64 total_gene_ap_cost, u8 dragon_form_id) const {
    const i64 upkeep = ComputeDragonApUpkeep(total_gene_ap_cost);
    if (m_registry == nullptr) return upkeep;
    const std::array<std::pair<StrView, f64>, 1u> params{{
        {"form", static_cast<f64>(dragon_form_id)},
    }};
    return std::max<i64>(0, ApplyRulePipeline("dragon.ap_drain"_id, upkeep, "dragon", params));
}

i64 RuleEngine::EvaluateShopBuyPrice(i64 base_price, u32 discount_percent, u32 item_category, u32 item_id) const {
    const i64 price = ComputeShopBuyPrice(base_price, discount_percent, m_limits);
    if (m_registry == nullptr) return price;
    const std::array<std::pair<StrView, f64>, 2u> params{{
        {"category", static_cast<f64>(item_category)},
        {"item_id", static_cast<f64>(item_id)},
    }};
    return std::max<i64>(1, ApplyRulePipeline("shop.buy_price"_id, price, "buy", params));
}

i64 RuleEngine::EvaluateShopSellPrice(i64 base_price, u32 item_category, u32 item_id, bool is_antique_shop) const {
    const i64 price = ComputeShopSellPrice(base_price, item_category, item_id, is_antique_shop, m_limits);
    if (m_registry == nullptr) return price;
    const std::array<std::pair<StrView, f64>, 2u> params{{
        {"category", static_cast<f64>(item_category)},
        {"item_id", static_cast<f64>(item_id)},
    }};
    return std::max<i64>(0, ApplyRulePipeline("shop.sell_price"_id, price, "sell", params));
}

} // namespace bof3::sim_rules
