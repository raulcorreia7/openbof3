#pragma once

// Retail 1:1 BOF3 turn order scheduler (namespace bof3::battle).
// Defaults to Original PS1 LCG RNG with [-7, +8] enemy agility jitter,
// retail party priority multipliers, EX turn qualification, and preemptive/ambush rules.

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/battle/turn_order.hpp>
#include <bof3/systems/core/components.hpp>
#include <engine/sim/entity_store.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>

#include <vector>

namespace bof3::battle {

using ::core::i64;
using ::core::i8;
using ::core::Opt;
using ::core::Span;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
enum class RoundPhase : u8 {
    Intro = 0,
    CommandSelect = 1,
    OrderTurns = 2,
    ExecuteTurn = 3,
    RoundEnd = 4,
    Victory = 5,
    Defeat = 6,
    Escaped = 7,
};

struct RoundCombatantInput {
    sim::Entity entity = sim::kNullEntity;
    bool is_ally = true;
    bool alive = true;
    bool escaped = false;
    u16 status_mask = 0u;
    i64 level = 1;
    i64 agility = 10;
    ActionKind command_kind = ActionKind::Attack;
    u8 ability_type = 0u;
};

struct TurnOrderOptions {
    sim::RngMode rng_mode = sim::RngMode::Original;
    bool ex_turn_enabled = true;
    bool preemptive = false;
    bool ambush = false;
    bool use_fast_sort = false;
    bool fix_agility_ex_turn_tie = false;
};

struct ScheduledTurn {
    sim::Entity actor = sim::kNullEntity;
    bool is_ally = true;
    bool extra_turn = false;
    i64 initiative = 0;
};

class TurnScheduler {
public:
    TurnScheduler() = default;

    void Reset(bool preemptive = false, bool ambush = false) noexcept;

    void BuildRoundOrder(Span<const RoundCombatantInput> combatants, const TurnOrderOptions& opts,
                         sim::DeterministicRng& rng);

    [[nodiscard]] Opt<ScheduledTurn> PopNextTurn(sim::EventBus* bus = nullptr) noexcept;
    [[nodiscard]] bool HasRemainingTurns() const noexcept { return m_cursor < m_queue.size(); }
    [[nodiscard]] Span<const ScheduledTurn> Queue() const noexcept { return m_queue; }
    [[nodiscard]] usize Cursor() const noexcept { return m_cursor; }
    [[nodiscard]] u32 RoundNumber() const noexcept { return m_round_number; }
    [[nodiscard]] RoundPhase Phase() const noexcept { return m_phase; }
    void SetPhase(RoundPhase phase) noexcept { m_phase = phase; }

    [[nodiscard]] static i8 RollAgilityJitter(sim::DeterministicRng& rng,
                                              sim::RngMode mode = sim::RngMode::Original) noexcept;
    [[nodiscard]] static u16 PriorityMultiplier(i64 level) noexcept;
    [[nodiscard]] static u8 CommandToRetailType(ActionKind kind) noexcept;
    [[nodiscard]] static bool QualifiesForExTurn(i64 actor_agility, i64 avg_opponent_agility, i64 max_opponent_agility,
                                                 sim::RngMode rng_mode = sim::RngMode::Original) noexcept;
    [[nodiscard]] static bool QualifiesForExTurnExact(i64 actor_agility, i64 opponent_agility_sum, i64 opponent_count,
                                                      i64 max_opponent_agility,
                                                      sim::RngMode rng_mode = sim::RngMode::Original) noexcept;

private:
    static void ComputeOpponentAgiBounds(Span<const RoundCombatantInput> combatants, bool target_allies, i64& out_sum,
                                         i64& out_count, i64& out_max) noexcept;
    [[nodiscard]] bool ShouldIncludeCombatant(const RoundCombatantInput& c, bool preemptive_only,
                                              bool ambush_only) const noexcept;
    [[nodiscard]] i64 ComputeBaseInitiative(const RoundCombatantInput& c, const TurnOrderOptions& opts,
                                            sim::DeterministicRng& rng) const noexcept;
    static void TryAppendExTurn(const RoundCombatantInput& c, i64 initiative, i64 enemy_agi_sum, i64 enemy_count,
                                i64 enemy_max_agi, const TurnOrderOptions& opts, std::vector<ScheduledTurn>& candidates,
                                std::vector<TurnOrder::Rank>& ranks);

    TurnOrder m_rules{};
    std::vector<ScheduledTurn> m_queue{};
    usize m_cursor = 0u;
    u32 m_round_number = 0u;
    RoundPhase m_phase = RoundPhase::Intro;
    bool m_preemptive_pending = false;
    bool m_ambush_pending = false;
};

} // namespace bof3::battle
