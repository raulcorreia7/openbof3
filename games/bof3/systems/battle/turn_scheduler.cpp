#include "turn_scheduler.hpp"

#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace bof3::battle {
namespace {

constexpr u64 kOriginalJitterSpan = 15u;
constexpr i32 kOriginalJitterBias = 7;
constexpr u64 kModernJitterSpan = 8u;
constexpr i32 kModernJitterBias = 4;
constexpr i64 kMaxRetailLevel = 99;
// The speed callback returns i16. Keep large agility separate from its command bonus.
constexpr i64 kMaxCallbackAgility = std::numeric_limits<i16>::max() - TurnOrder::kAbilityPriorityHigh * 4;
constexpr i64 kLuckyExTurnNum = 9;
constexpr i64 kLuckyExTurnDen = 10;

// Turn priority multipliers by party level bracket.
constexpr auto kPartyLevelThresholds = std::to_array<u8>({10u, 20u, 30u, 45u, 65u, 99u});
constexpr auto kPartyPriorityMultipliers = std::to_array<u16>({100u, 150u, 200u, 250u, 300u, 350u});

} // namespace

void TurnScheduler::Reset(bool preemptive, bool ambush) noexcept {
    m_queue.clear();
    m_ex_queue.clear();
    m_cursor = 0u;
    m_ex_cursor = 0u;
    m_round_number = 0u;
    m_preemptive_round = false;
    m_prepared = false;
    m_phase = RoundPhase::Intro;
    m_preemptive_pending = preemptive;
    m_ambush_pending = ambush && !preemptive;
}

i8 TurnScheduler::RollAgilityJitter(sim::DeterministicRng& rng, sim::RngMode mode) noexcept {
    if (mode == sim::RngMode::Original) {
        // Range(0, 15) is inclusive [0, 15] -> subtract 7 -> [-7, +8].
        return ::core::SaturateCast<i8>(rng.RangeI32(0, static_cast<i32>(kOriginalJitterSpan)) - kOriginalJitterBias);
    }
    return ::core::SaturateCast<i8>(rng.RangeI32(0, static_cast<i32>(kModernJitterSpan)) - kModernJitterBias);
}

u8 TurnScheduler::CommandToRetailType(ActionKind kind) noexcept {
    if (kind == ActionKind::Ability || kind == ActionKind::Dragon) return TurnOrder::kCommandAbility;
    if (kind == ActionKind::Item) return TurnOrder::kCommandItem;
    return 0u;
}

u16 TurnScheduler::PriorityMultiplier(i64 level) noexcept {
    const u8 clamped = ::core::ClampTo<u8>(level, i64{1}, kMaxRetailLevel);
    for (usize i = 0u; i < kPartyLevelThresholds.size(); ++i) {
        if (clamped < kPartyLevelThresholds[i]) return kPartyPriorityMultipliers[i];
    }
    return kPartyPriorityMultipliers.back();
}

void TurnScheduler::ComputeOpponentAgiBounds(Span<const RoundCombatantInput> combatants, bool target_allies,
                                             i64& out_sum, i64& out_count, i64& out_max) noexcept {
    i64 sum = 0;
    i64 count = 0;
    i64 max_agi = 0;
    for (const auto& c : combatants) {
        if (c.is_ally != target_allies || !c.alive || c.escaped) continue;
        sum = SaturatingAdd(sum, std::max<i64>(0, c.agility));
        max_agi = std::max(max_agi, c.agility);
        ++count;
    }
    out_sum = sum;
    out_count = count;
    out_max = max_agi;
}

bool TurnScheduler::QualifiesForExTurn(i64 actor_agility, i64 avg_opponent_agility, i64 max_opponent_agility,
                                       sim::RngMode rng_mode) noexcept {
    if (avg_opponent_agility <= 0 || actor_agility < max_opponent_agility || actor_agility < 0) return false;
    const i64 threshold = rng_mode == sim::RngMode::Lucky
                              ? avg_opponent_agility / kLuckyExTurnDen * kLuckyExTurnNum +
                                    avg_opponent_agility % kLuckyExTurnDen * kLuckyExTurnNum / kLuckyExTurnDen
                              : avg_opponent_agility;
    return actor_agility / 2 >= threshold;
}

bool TurnScheduler::QualifiesForExTurnExact(i64 actor_agility, i64 opponent_agility_sum, i64 opponent_count,
                                            i64 max_opponent_agility, sim::RngMode rng_mode) noexcept {
    if (opponent_count <= 0 || opponent_agility_sum <= 0) return false;
    if (actor_agility < max_opponent_agility || actor_agility < 0) return false;
    // Compare against ceil(2 * sum / count) without multiplying the actor's agility.
    const u64 twice = 2u * static_cast<u64>(opponent_agility_sum);
    const auto count = static_cast<u64>(opponent_count);
    if (rng_mode != sim::RngMode::Lucky)
        return static_cast<u64>(actor_agility) >= twice / count + (twice % count != 0u);
    const u64 quotient = twice / count;
    const u64 base = quotient / kLuckyExTurnDen * kLuckyExTurnNum;
    const u64 fraction = quotient % kLuckyExTurnDen * kLuckyExTurnNum;
    const u64 whole = base + fraction / kLuckyExTurnDen;
    const auto agility = static_cast<u64>(actor_agility);
    if (agility < whole) return false;
    if (agility - whole >= 2u) return true;
    const u64 available = (agility - whole) * kLuckyExTurnDen;
    if (available < fraction % kLuckyExTurnDen) return false;
    const u64 room = available - fraction % kLuckyExTurnDen;
    return twice % count <= count / kLuckyExTurnNum * room + (count % kLuckyExTurnNum) * room / kLuckyExTurnNum;
}

bool TurnScheduler::ShouldIncludeCombatant(const RoundCombatantInput& c, bool preemptive_only,
                                           bool ambush_only) const noexcept {
    const TurnOrder::Side side = c.is_ally ? TurnOrder::Side::Party : TurnOrder::Side::Enemy;
    if (!m_formulas.turns.able(side, c.alive && !c.escaped, c.status_mask)) return false;
    if (preemptive_only && !c.is_ally) return false;
    if (ambush_only && c.is_ally) return false;
    return true;
}

i64 TurnScheduler::ComputeBaseInitiative(const RoundCombatantInput& c, const TurnOrderOptions& opts,
                                         sim::DeterministicRng& rng) const noexcept {
    i64 initiative = 0;
    if (c.is_ally) {
        const TurnOrder::PartyInput pi{
            .agility = ::core::ClampTo<u16>(c.agility, i64{0}, kMaxCallbackAgility),
            .multiplier = PriorityMultiplier(c.level),
            .command_type = CommandToRetailType(c.command_kind),
            .ability_type = c.ability_type,
        };
        initiative = SaturatingAdd(m_formulas.turns.party_speed(pi), std::max<i64>(0, c.agility) - pi.agility);
    } else {
        initiative = SaturatingAdd(std::max<i64>(0, c.agility), RollAgilityJitter(rng, opts.rng_mode));
    }
    if (const auto active = bof3::core::CurrentActiveRules(); active.rules != nullptr) {
        const std::array<std::pair<::core::StrView, ::core::f64>, 2u> params{{
            {"agility", static_cast<::core::f64>(c.agility)},
            {"level", static_cast<::core::f64>(c.level)},
        }};
        const auto ruled =
            bof3::core::EvaluateLuauRule(active.rules, ::core::StrID{"battle.turn_speed"},
                                         static_cast<::core::f64>(initiative), c.is_ally ? "party" : "enemy", params);
        if (!ruled.cancelled) {
            initiative = static_cast<i64>(std::llround(ruled.value));
        }
    }
    return initiative;
}

bool TurnScheduler::CheckExTurnQualified(const RoundCombatantInput& c, i64 opp_agi_sum, i64 opp_count, i64 opp_max_agi,
                                         const TurnOrderOptions& opts) const noexcept {
    if (!opts.ex_turn_enabled) return false;
    // Retail Battle_FlagPreemptiveTurns never increments local_hits for enemies, silently dropping enemy EX-turns.
    if (!c.is_ally && !opts.fix_enemy_ex_turns) return false;
    bool qualified = false;
    const i64 opp_avg = opp_count > 0 ? (opp_agi_sum / opp_count) : 0;
    if (opts.fix_agility_ex_turn_tie) {
        qualified = QualifiesForExTurnExact(c.agility, opp_agi_sum, opp_count, opp_max_agi, opts.rng_mode);
    } else if (opts.rng_mode == sim::RngMode::Lucky) {
        qualified = QualifiesForExTurn(c.agility, opp_avg, opp_max_agi, opts.rng_mode);
    } else if (opp_count > 0 && opp_agi_sum > 0 && m_formulas.extra_turn != nullptr &&
               m_formulas.extra_turn != IsAgilityHighForExTurn) {
        const i32 clamped_actor = ::core::SaturateCast<i32>(c.agility);
        const i32 clamped_avg = ::core::SaturateCast<i32>(opp_avg);
        const i32 clamped_max = ::core::SaturateCast<i32>(opp_max_agi);
        qualified = m_formulas.extra_turn(clamped_actor, clamped_avg, clamped_max);
    } else {
        qualified = QualifiesForExTurn(c.agility, opp_avg, opp_max_agi, opts.rng_mode);
    }
    if (const auto active = bof3::core::CurrentActiveRules(); active.rules != nullptr) {
        const std::array<std::pair<::core::StrView, ::core::f64>, 3u> params{{
            {"agility", static_cast<::core::f64>(c.agility)},
            {"opp_avg", static_cast<::core::f64>(opp_avg)},
            {"opp_max", static_cast<::core::f64>(opp_max_agi)},
        }};
        const auto ruled = bof3::core::EvaluateLuauRule(active.rules, ::core::StrID{"battle.ex_turn"},
                                                        qualified ? 1.0 : 0.0, c.is_ally ? "party" : "enemy", params);
        qualified = !ruled.cancelled && ruled.value >= 0.5;
    }
    return qualified;
}

void TurnScheduler::TryAppendExTurn(const RoundCombatantInput& c, i64 initiative, i64 opp_agi_sum, i64 opp_count,
                                    i64 opp_max_agi, const TurnOrderOptions& opts,
                                    std::vector<ScheduledTurn>& candidates, std::vector<TurnOrder::Rank>& ranks) const {
    if (!CheckExTurnQualified(c, opp_agi_sum, opp_count, opp_max_agi, opts)) return;

    const usize ex_idx = candidates.size();
    candidates.push_back(ScheduledTurn{
        .actor = c.actor,
        .is_ally = c.is_ally,
        .extra_turn = true,
        .initiative = initiative - 1,
    });
    ranks.push_back(TurnOrder::Rank{.value = initiative - 1, .index = ex_idx});
}

void TurnScheduler::BuildRoundOrder(Span<const RoundCombatantInput> combatants, const TurnOrderOptions& opts,
                                    sim::DeterministicRng& rng) {
    m_queue.clear();
    m_ex_queue.clear();
    m_cursor = 0u;
    m_ex_cursor = 0u;
    ++m_round_number;
    m_prepared = false;
    m_preemptive_round = m_preemptive_pending || opts.preemptive;

    const bool preemptive_only = m_preemptive_pending || opts.preemptive;
    const bool ambush_only = !preemptive_only && (m_ambush_pending || opts.ambush);
    m_preemptive_pending = false;
    m_ambush_pending = false;

    i64 enemy_agi_sum = 0;
    i64 enemy_count = 0;
    i64 enemy_max_agi = 0;
    ComputeOpponentAgiBounds(combatants, false, enemy_agi_sum, enemy_count, enemy_max_agi);

    i64 ally_agi_sum = 0;
    i64 ally_count = 0;
    i64 ally_max_agi = 0;
    ComputeOpponentAgiBounds(combatants, true, ally_agi_sum, ally_count, ally_max_agi);

    std::vector<TurnOrder::Rank> ranks{};
    std::vector<ScheduledTurn> candidates{};
    std::vector<TurnOrder::Rank> ex_ranks{};
    std::vector<ScheduledTurn> ex_candidates{};
    ranks.reserve(combatants.size() * 2u);
    candidates.reserve(combatants.size() * 2u);

    for (const auto& c : combatants) {
        if (!ShouldIncludeCombatant(c, preemptive_only, ambush_only)) continue;
        const i64 initiative = ComputeBaseInitiative(c, opts, rng);
        const usize idx = candidates.size();
        candidates.push_back(ScheduledTurn{
            .actor = c.actor,
            .is_ally = c.is_ally,
            .extra_turn = false,
            .initiative = initiative,
        });
        ranks.push_back(TurnOrder::Rank{.value = initiative, .index = idx});
        if (!preemptive_only && !ambush_only) {
            const i64 opp_sum = c.is_ally ? enemy_agi_sum : ally_agi_sum;
            const i64 opp_cnt = c.is_ally ? enemy_count : ally_count;
            const i64 opp_max = c.is_ally ? enemy_max_agi : ally_max_agi;
            if (opts.separate_ex_round) {
                TryAppendExTurn(c, initiative, opp_sum, opp_cnt, opp_max, opts, ex_candidates, ex_ranks);
            } else {
                TryAppendExTurn(c, initiative, opp_sum, opp_cnt, opp_max, opts, candidates, ranks);
            }
        }
    }

    if (opts.use_fast_sort) {
        TurnOrder::InitiativeOrder(ranks);
        TurnOrder::InitiativeOrder(ex_ranks);
    } else {
        m_formulas.turns.sort_ranks(ranks);
        m_formulas.turns.sort_ranks(ex_ranks);
    }

    m_queue.reserve(ranks.size());
    for (const TurnOrder::Rank& r : ranks) m_queue.push_back(candidates[r.index]);
    m_ex_queue.reserve(ex_ranks.size());
    for (const TurnOrder::Rank& r : ex_ranks) m_ex_queue.push_back(ex_candidates[r.index]);
    m_phase = (m_queue.empty() && m_ex_queue.empty()) ? RoundPhase::RoundEnd : RoundPhase::ExecuteTurn;
}

void TurnScheduler::Prioritize(BattlerId actor) noexcept {
    auto remaining = MutSpan{m_queue}.subspan(m_cursor);
    auto it = std::ranges::find(remaining, actor, &ScheduledTurn::actor);
    if (it != remaining.end()) std::rotate(remaining.begin(), it, it + 1);
}

Opt<ScheduledTurn> TurnScheduler::PopNextExTurn(sim::EventBus* bus) noexcept {
    if (m_ex_cursor >= m_ex_queue.size()) {
        return std::nullopt;
    }
    m_prepared = false;
    const ScheduledTurn next = m_ex_queue[m_ex_cursor++];
    m_phase = RoundPhase::ExecuteTurn;
    if (bus != nullptr) {
        try {
            bus->Emit<TurnStarted>(TurnStarted{.actor = next.actor, .extra_turn = true});
        } catch (...) {
            return next;
        }
    }
    return next;
}

Opt<ScheduledTurn> TurnScheduler::PopNextTurn(sim::EventBus* bus) noexcept {
    if (m_cursor >= m_queue.size()) {
        m_phase = RoundPhase::RoundEnd;
        return std::nullopt;
    }
    m_prepared = false;
    const ScheduledTurn next = m_queue[m_cursor++];
    m_phase = RoundPhase::ExecuteTurn;
    if (bus != nullptr) {
        try {
            bus->Emit<TurnStarted>(TurnStarted{.actor = next.actor, .extra_turn = next.extra_turn});
        } catch (...) {
            return next;
        }
    }
    return next;
}

} // namespace bof3::battle
