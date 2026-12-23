#include "turn_scheduler.hpp"

#include <bof3/combat_formulas.hpp>

#include "scripting/formula_bridge.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace bof3 {
namespace {

constexpr u32 kOriginalAgiNoiseSpan = 15u;
constexpr i32 kOriginalAgiNoiseBias = 7;
constexpr u32 kModernAgiNoiseSpan = 8u;
constexpr i32 kModernAgiNoiseBias = 4;
constexpr i64 kMaxRetailLevel = 99;
constexpr i64 kMaxRetailAgility = 65535;
constexpr i64 kLuckyExTurnNum = 9;
constexpr i64 kLuckyExTurnDen = 10;

// Retail turn priority multipliers by level bracket (matching battle_turn_order.c).
constexpr auto kPartyLevelThresholds = std::to_array<u8>({10u, 20u, 30u, 45u, 65u, 99u});
constexpr auto kPartyPriorityMultipliers = std::to_array<u16>({100u, 150u, 200u, 250u, 300u, 350u});

[[nodiscard]] i8 RollEnemyAgilityNoise(sim::DeterministicRng& rng, sim::RngMode mode) noexcept {
    if (mode == sim::RngMode::Original) {
        return static_cast<i8>(static_cast<i32>(rng.Range(0u, kOriginalAgiNoiseSpan)) - kOriginalAgiNoiseBias);
    }
    return static_cast<i8>(static_cast<i32>(rng.Range(0u, kModernAgiNoiseSpan)) - kModernAgiNoiseBias);
}

} // namespace

void TurnScheduler::Reset(bool preemptive, bool ambush) noexcept {
    m_queue.clear();
    m_cursor = 0u;
    m_round_number = 0u;
    m_phase = RoundPhase::Intro;
    m_preemptive_pending = preemptive;
    m_ambush_pending = ambush && !preemptive;
}

u8 TurnScheduler::CommandToRetailType(ActionKind kind) noexcept {
    if (kind == ActionKind::Ability || kind == ActionKind::Dragon) return TurnOrder::kCommandAbility;
    if (kind == ActionKind::Item) return TurnOrder::kCommandItem;
    return 0u;
}

u16 TurnScheduler::PriorityMultiplier(i64 level) noexcept {
    const auto clamped = static_cast<u8>(std::clamp<i64>(level, 1, kMaxRetailLevel));
    for (usize i = 0u; i < kPartyLevelThresholds.size(); ++i) {
        if (clamped < kPartyLevelThresholds[i]) return kPartyPriorityMultipliers[i];
    }
    return kPartyPriorityMultipliers.back();
}

void TurnScheduler::ComputeOpponentAgiBounds(Span<const RoundCombatantInput> combatants, bool target_allies,
                                             i64& out_avg, i64& out_max) noexcept {
    i64 sum = 0;
    i64 count = 0;
    i64 max_agi = 0;
    for (const auto& c : combatants) {
        if (c.is_ally != target_allies || !c.alive || c.escaped) continue;
        sum += c.agility;
        max_agi = std::max(max_agi, c.agility);
        ++count;
    }
    out_avg = count > 0 ? (sum / count) : 0;
    out_max = max_agi;
}

bool TurnScheduler::QualifiesForExTurn(i64 actor_agility, i64 avg_opponent_agility, i64 max_opponent_agility,
                                       sim::RngMode rng_mode) noexcept {
    if (avg_opponent_agility <= 0) return false;
    const auto clamped_actor = static_cast<i32>(std::min<i64>(actor_agility, std::numeric_limits<i32>::max()));
    const auto clamped_avg = static_cast<i32>(std::min<i64>(avg_opponent_agility, std::numeric_limits<i32>::max()));
    const auto clamped_max = static_cast<i32>(std::min<i64>(max_opponent_agility, std::numeric_limits<i32>::max()));
    if (rng_mode == sim::RngMode::Lucky) {
        const i64 softened_avg = (avg_opponent_agility * kLuckyExTurnNum) / kLuckyExTurnDen;
        return actor_agility >= 2 * softened_avg && actor_agility >= max_opponent_agility;
    }
    return IsAgilityHighForExTurn(clamped_actor, clamped_avg, clamped_max);
}

bool TurnScheduler::ShouldIncludeCombatant(const RoundCombatantInput& c, bool preemptive_only,
                                           bool ambush_only) const noexcept {
    const TurnOrder::Side side = c.is_ally ? TurnOrder::Side::Party : TurnOrder::Side::Enemy;
    if (!m_rules.able(side, c.alive && !c.escaped, c.status_mask)) return false;
    if (preemptive_only && !c.is_ally) return false;
    if (ambush_only && c.is_ally) return false;
    return true;
}

i64 TurnScheduler::ComputeBaseInitiative(const RoundCombatantInput& c, const TurnOrderOptions& opts,
                                         sim::DeterministicRng& rng, const sim::RulePipelineRegistry* rules) const {
    i64 initiative = 0;
    if (c.is_ally) {
        const TurnOrder::PartyInput pi{
            .agility = static_cast<u16>(std::clamp<i64>(c.agility, 0, kMaxRetailAgility)),
            .multiplier = PriorityMultiplier(c.level),
            .command_type = CommandToRetailType(c.command_kind),
            .ability_type = c.ability_type,
        };
        initiative = static_cast<i64>(m_rules.party_speed(pi)) + std::max<i64>(0, c.agility - kMaxRetailAgility);
    } else {
        initiative = c.agility + static_cast<i64>(RollEnemyAgilityNoise(rng, opts.rng_mode));
    }
    const auto speed_params = std::to_array<std::pair<StrView, f64>>({
        {"agility", static_cast<f64>(c.agility)},
        {"level", static_cast<f64>(c.level)},
        {"is_ally", c.is_ally ? 1.0 : 0.0},
        {"command_kind", static_cast<f64>(std::to_underlying(c.command_kind))},
    });
    return static_cast<i64>(
        std::llround(scripting::EvaluateBattleTurnSpeed(rules, static_cast<f64>(initiative), c.entity, speed_params)));
}

void TurnScheduler::TryAppendExTurn(const RoundCombatantInput& c, i64 initiative, i64 enemy_avg_agi, i64 enemy_max_agi,
                                    const TurnOrderOptions& opts, const sim::RulePipelineRegistry* rules,
                                    std::vector<ScheduledTurn>& candidates, std::vector<TurnOrder::Rank>& ranks) {
    if (!opts.ex_turn_enabled || !c.is_ally) return;
    const bool base_ex = QualifiesForExTurn(c.agility, enemy_avg_agi, enemy_max_agi, opts.rng_mode);
    const auto ex_params = std::to_array<std::pair<StrView, f64>>({
        {"agility", static_cast<f64>(c.agility)},
        {"avg_opponent_agility", static_cast<f64>(enemy_avg_agi)},
        {"max_opponent_agility", static_cast<f64>(enemy_max_agi)},
        {"level", static_cast<f64>(c.level)},
    });
    const f64 ex_score = scripting::EvaluateBattleExTurn(rules, base_ex ? 1.0 : 0.0, c.entity, ex_params);
    if (ex_score < scripting::kExTurnThreshold) return;

    const usize ex_idx = candidates.size();
    candidates.push_back(ScheduledTurn{
        .actor = c.entity,
        .is_ally = true,
        .extra_turn = true,
        .initiative = initiative - 1,
    });
    ranks.push_back(TurnOrder::Rank{.value = initiative - 1, .index = ex_idx});
}

void TurnScheduler::BuildRoundOrder(Span<const RoundCombatantInput> combatants, const TurnOrderOptions& opts,
                                    sim::DeterministicRng& rng, const sim::RulePipelineRegistry* rules) {
    m_queue.clear();
    m_cursor = 0u;
    ++m_round_number;

    const bool preemptive_only = m_preemptive_pending || opts.preemptive;
    const bool ambush_only = !preemptive_only && (m_ambush_pending || opts.ambush);
    m_preemptive_pending = false;
    m_ambush_pending = false;

    i64 enemy_avg_agi = 0;
    i64 enemy_max_agi = 0;
    ComputeOpponentAgiBounds(combatants, false, enemy_avg_agi, enemy_max_agi);

    std::vector<TurnOrder::Rank> ranks{};
    std::vector<ScheduledTurn> candidates{};
    ranks.reserve(combatants.size() * 2u);
    candidates.reserve(combatants.size() * 2u);

    for (const auto& c : combatants) {
        if (!ShouldIncludeCombatant(c, preemptive_only, ambush_only)) continue;
        const i64 initiative = ComputeBaseInitiative(c, opts, rng, rules);
        const usize idx = candidates.size();
        candidates.push_back(ScheduledTurn{
            .actor = c.entity,
            .is_ally = c.is_ally,
            .extra_turn = false,
            .initiative = initiative,
        });
        ranks.push_back(TurnOrder::Rank{.value = initiative, .index = idx});
        if (!preemptive_only && !ambush_only) {
            TryAppendExTurn(c, initiative, enemy_avg_agi, enemy_max_agi, opts, rules, candidates, ranks);
        }
    }

    if (opts.use_fast_sort) {
        TurnOrder::InitiativeOrder(ranks);
    } else {
        m_rules.sort_ranks(ranks);
    }

    m_queue.reserve(ranks.size());
    for (const TurnOrder::Rank& r : ranks) m_queue.push_back(candidates[r.index]);
    m_phase = m_queue.empty() ? RoundPhase::RoundEnd : RoundPhase::ExecuteTurn;
}

Opt<ScheduledTurn> TurnScheduler::PopNextTurn(sim::EventBus* bus) noexcept {
    if (m_cursor >= m_queue.size()) {
        m_phase = RoundPhase::RoundEnd;
        return std::nullopt;
    }
    const ScheduledTurn next = m_queue[m_cursor++];
    m_phase = RoundPhase::ExecuteTurn;
    if (bus != nullptr) {
        bus->Emit<TurnStarted>(TurnStarted{.actor = next.actor, .extra_turn = next.extra_turn});
    }
    return next;
}

} // namespace bof3
