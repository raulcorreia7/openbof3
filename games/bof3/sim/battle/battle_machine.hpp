#pragma once

// Pure headless C++23 Battle Turn Machine.
// Drives formations, turn-order queues, EX turns, typed Query/Execute actions,
// counters/reprisals, Examine & Skill Learning, Dragon Accession + AP drain +
// revert, status ticks, data-driven Boss AI/reaction scripts, Spell Pipelines,
// and Victory/Defeat/Escape transitions.
// Zero GPU, zero audio device, zero filesystem, zero decomp headers.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/battle/battle_types.hpp>
#include <bof3/sim/battle/boss_ai_runner.hpp>
#include <bof3/sim/battle/spell_pipeline.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/luau_host.hpp>

#include <span>
#include <vector>

namespace bof3::sim_battle {

struct BattleStartConfig {
    u32 encounter_id = 0u;
    u32 area_id = 0u;
    bool scripted = false;
    u8 surprise = 0u;
    PartyFormation formation = PartyFormation::Normal;
    bool has_midas_stone = false;
    u32 rng_seed = 1u;
    std::vector<Combatant> party{};
    std::vector<Combatant> enemies{};
    std::vector<u8> initial_learned_bits{};
};

class BattleMachine {
public:
    explicit BattleMachine(sim_rules::RuleLimits limits = sim_rules::RuleLimits::UnlockedModern(),
                           const data::PrototypeCatalog* catalog = nullptr,
                           sim::RulePipelineRegistry* rule_registry = nullptr, sim::EventBus* event_bus = nullptr,
                           sim::LuauHost* luau = nullptr) noexcept;

    void SetLimits(sim_rules::RuleLimits limits) noexcept;
    void SetCatalog(const data::PrototypeCatalog* catalog) noexcept;
    void SetRuleRegistry(sim::RulePipelineRegistry* registry) noexcept;
    void SetEventBus(sim::EventBus* event_bus) noexcept;
    void SetLuauHost(sim::LuauHost* luau) noexcept;

    [[nodiscard]] const BattleState& State() const noexcept { return m_state; }
    [[nodiscard]] BattleState& MutableState() noexcept { return m_state; }
    [[nodiscard]] const sim_rules::RuleLimits& Limits() const noexcept { return m_rules.Limits(); }
    [[nodiscard]] SpellPipelineRunner& Spells() noexcept { return m_spells; }
    [[nodiscard]] const SpellPipelineRunner& Spells() const noexcept { return m_spells; }
    [[nodiscard]] BossAiRunner& BossAi() noexcept { return m_boss_ai; }
    [[nodiscard]] const BossAiRunner& BossAi() const noexcept { return m_boss_ai; }

    // Initializes a battle, applies formation stat modifiers, and emits BattleStartedEvent.
    void StartBattle(BattleStartConfig config);

    // Applies retail Battle_ApplyFormationStats once at encounter start.
    void ApplyFormationStats();

    // Evaluates EX turn qualifications for both sides (exact Battle_FlagPreemptiveTurns).
    [[nodiscard]] ExTurnMode EvaluateExTurns();

    // Builds sorted turn order using ComputeTurnSpeed + SortTurnOrder.
    [[nodiscard]] std::vector<u32> BuildTurnOrder(Span<const BattleAction> queued_party_actions = {});

    // Read-only validation: inspects all preconditions without mutating BattleState.
    [[nodiscard]] ActionValidation Query(const BattleAction& action) const noexcept;

    // Executes one typed BattleAction strictly after Query() succeeds.
    [[nodiscard]] BattleTurnResult Execute(const BattleAction& action);

    // Chooses and executes one enemy/boss turn via data-driven BossAiRunner.
    [[nodiscard]] BattleTurnResult ExecuteEnemyTurn(u32 enemy_slot);

    // Runs one complete round: turn setup, round reactions, turn-order execution,
    // EX-turn follow-up when qualified, and round-end status/regen/dragon upkeep ticks.
    [[nodiscard]] std::vector<BattleTurnResult> RunFullRound(Span<const BattleAction> party_actions);

    // Runs the exact retail round-end phase: countdowns, berserk penalty, egg hatch,
    // sleep/confusion recovery, poison, turn regen, and dragon AP drain/auto-revert.
    [[nodiscard]] RoundEndSummary RunRoundEnd();

    // Direct test/oracle helpers matching compiled bof3-decomp checks.
    [[nodiscard]] bool CanPartyReprisal(u32 defender_slot, u32 attacker_slot, BattleCommandType incoming_cmd,
                                        u32 incoming_ability_id, bool already_reprisal);
    [[nodiscard]] bool CanEnemyReprisal(u32 defender_slot, u32 attacker_slot, BattleCommandType incoming_cmd,
                                        u32 incoming_ability_id, bool already_reprisal);
    [[nodiscard]] Opt<u32> TryLearnSkillFromAction(u32 actor_slot, u32 ability_id, const TargetSpec& target);
    void RevertDragonForm(Combatant& actor, bool out_of_ap);

private:
    void CheckBattleOutcome();
    void FinishBattle(BattleOutcome outcome);
    [[nodiscard]] bool RollPartyEscape();
    void HandleEnemyDefeat(Combatant& enemy);
    void RollEnemyDrops(Combatant& enemy);
    void ResetRoundTransients() noexcept;

    [[nodiscard]] BattleAction ApplyConfusionOrBerserkRetarget(const BattleAction& action, const Combatant& actor);
    [[nodiscard]] TargetSpec ChooseForcedTarget(const Combatant& actor, TargetSpec fallback);
    void ExecuteCommand(Combatant& actor, const BattleAction& action, BattleTurnResult& result);
    void ExecuteAttack(Combatant& actor, const BattleAction& action, BattleTurnResult& result);
    void ExecuteAbility(Combatant& actor, const BattleAction& action, BattleTurnResult& result);
    void ApplySpellReactions(const Combatant& actor, u16 element_mask, BattleTurnResult& result);
    void TryReprisal(Combatant& counterattacker, Combatant& initiator, BattleTurnResult& result);
    [[nodiscard]] bool ResolveLethalStrike(Combatant& target);
    enum class StrikeKind : u8 { Normal, Critical, Reprisal };
    [[nodiscard]] TargetHitRecord ExecutePhysicalStrike(Combatant& attacker, Combatant& target, StrikeKind kind);
    [[nodiscard]] bool TryExecuteEscape(Combatant& actor);
    [[nodiscard]] bool ExecuteDragonAccession(Combatant& actor, Span<const u8> genes, BattleTurnResult& out);
    void CancelTurnSlot(u32 slot) noexcept;

    void TickCountdowns(RoundEndSummary& summary);
    void RecoverStatus(CombatantSide side, u16 status, u32& count);
    void ApplyRoundHP(Combatant& member, i64 hp);
    void ApplyPoison(RoundEndSummary& summary);
    void ApplyRegeneration(RoundEndSummary& summary);
    void ApplyDragonUpkeep(RoundEndSummary& summary);

    BattleState m_state{};
    sim_rules::RuleEngine m_rules{};
    const data::PrototypeCatalog* m_catalog = nullptr;
    sim::EventBus* m_event_bus = nullptr;
    sim::LuauHost* m_luau = nullptr;
    SpellPipelineRunner m_spells{};
    BossAiRunner m_boss_ai{};
};

} // namespace bof3::sim_battle
