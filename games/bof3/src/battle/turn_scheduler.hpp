#pragma once

// Pure round-based command-commit turn scheduler (NO ATB gauge!).
// Orders committed actions by retail agility + ability/item priority and awards EX-Turns.

#include <bof3/components.hpp>
#include <bof3/events.hpp>
#include <bof3/turn_order.hpp>
#include <bof3/types.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>

#include <entt/entity/entity.hpp>
#include <span>
#include <vector>

namespace sim {
class RulePipelineRegistry;
}

namespace bof3 {

inline constexpr i64 kDefaultCombatantAgility = 10;

enum class RoundPhase : u8 {
    Intro = 0,
    CommandCommit,
    OrderTurns,
    ExecuteTurn,
    RoundEnd,
    Finished,
};

struct RoundCombatantInput {
    entt::entity entity = entt::null;
    bool is_ally = true;
    bool alive = true;
    bool escaped = false;
    u16 status_mask = 0u;
    i64 level = 1;
    i64 agility = kDefaultCombatantAgility;
    ActionKind command_kind = ActionKind::Attack;
    u8 ability_type = 0u;
};

struct ScheduledTurn {
    entt::entity actor = entt::null;
    bool is_ally = true;
    bool extra_turn = false;
    i64 initiative = 0;
};

struct TurnOrderOptions {
    bool preemptive = false;
    bool ambush = false;
    bool ex_turn_enabled = true;
    bool use_fast_sort = true;
    sim::RngMode rng_mode = sim::RngMode::Original;
};

class TurnScheduler {
public:
    TurnScheduler() = default;

    void Reset(bool preemptive = false, bool ambush = false) noexcept;

    // Builds the round's ordered turn queue (agility + priority + optional EX-Turns; zero ATB).
    void BuildRoundOrder(Span<const RoundCombatantInput> combatants, const TurnOrderOptions& opts,
                         sim::DeterministicRng& rng, const sim::RulePipelineRegistry* rules = nullptr);

    // Pops the next turn and emits TurnStarted on `bus`. Returns nullopt when the round ends.
    [[nodiscard]] Opt<ScheduledTurn> PopNextTurn(sim::EventBus* bus = nullptr) noexcept;

    [[nodiscard]] RoundPhase Phase() const noexcept { return m_phase; }
    void SetPhase(RoundPhase phase) noexcept { m_phase = phase; }
    [[nodiscard]] u32 RoundNumber() const noexcept { return m_round_number; }
    [[nodiscard]] bool PreemptiveRound() const noexcept { return m_preemptive_pending; }
    [[nodiscard]] bool AmbushRound() const noexcept { return m_ambush_pending; }
    [[nodiscard]] Span<const ScheduledTurn> Queue() const noexcept { return m_queue; }
    [[nodiscard]] usize Remaining() const noexcept {
        return m_cursor < m_queue.size() ? (m_queue.size() - m_cursor) : 0u;
    }

    // Retail EX-Turn test: agility >= 2 * avg_opponent_agility && agility >= max_opponent_agility.
    [[nodiscard]] static bool QualifiesForExTurn(i64 actor_agility, i64 avg_opponent_agility, i64 max_opponent_agility,
                                                 sim::RngMode rng_mode) noexcept;

private:
    static u8 CommandToRetailType(ActionKind kind) noexcept;
    static u16 PriorityMultiplier(i64 level) noexcept;
    static void ComputeOpponentAgiBounds(Span<const RoundCombatantInput> combatants, bool target_allies, i64& out_avg,
                                         i64& out_max) noexcept;
    [[nodiscard]] i64 ComputeBaseInitiative(const RoundCombatantInput& c, const TurnOrderOptions& opts,
                                            sim::DeterministicRng& rng, const sim::RulePipelineRegistry* rules) const;
    static void TryAppendExTurn(const RoundCombatantInput& c, i64 initiative, i64 enemy_avg_agi, i64 enemy_max_agi,
                                const TurnOrderOptions& opts, const sim::RulePipelineRegistry* rules,
                                std::vector<ScheduledTurn>& candidates, std::vector<TurnOrder::Rank>& ranks);
    [[nodiscard]] bool ShouldIncludeCombatant(const RoundCombatantInput& c, bool preemptive_only,
                                              bool ambush_only) const noexcept;

    TurnOrder m_rules{};
    std::vector<ScheduledTurn> m_queue{};
    usize m_cursor = 0u;
    u32 m_round_number = 0u;
    RoundPhase m_phase = RoundPhase::Intro;
    bool m_preemptive_pending = false;
    bool m_ambush_pending = false;
};

} // namespace bof3
