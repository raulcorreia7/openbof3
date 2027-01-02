#include <bof3/sim/battle/battle_machine.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <limits>

namespace bof3::sim_battle {
namespace {

using ::core::literals::operator""_id;

constexpr usize kClassicPartySize = 3u;
constexpr usize kClassicEnemyCount = 8u;
constexpr usize kClassicSkillListLimit = 10u;
constexpr usize kClassicDropListLimit = 15u;
constexpr u8 kDragonFormHealingId = 0x12u;
constexpr u32 kCancelledTurn = std::numeric_limits<u32>::max();
constexpr i64 kPercent = 100;
constexpr u8 kEnemyAmbush = 2u;
constexpr u8 kPartyInitiative = 1u;

[[nodiscard]] i64 AddStatClamped(i64 value, i64 delta, const sim_rules::RuleLimits& limits) noexcept {
    const i64 next = std::max<i64>(0, value + delta);
    if (limits.max_stat > 0) return std::min(next, limits.max_stat);
    return limits.IsClassic() ? std::min(next, sim_rules::RuleLimits::Classic1to1().max_stat) : next;
}

void ApplyMagicFormation(i64& intelligence, usize position, const sim_rules::RuleLimits& limits) noexcept {
    if (position < 2u) {
        intelligence = AddStatClamped(intelligence, -(intelligence >> 2), limits);
    } else if (position == 2u) {
        intelligence = AddStatClamped(intelligence, intelligence >> 1, limits);
    }
}

[[nodiscard]] ExTurnMode ResolveExTurnMode(bool party, bool enemy) noexcept {
    if (party && enemy) return ExTurnMode::Both;
    if (party) return ExTurnMode::Party;
    if (enemy) return ExTurnMode::Enemy;
    return ExTurnMode::None;
}

[[nodiscard]] bool IsActionLocked(const BattleState& state, const Combatant& c) noexcept {
    if (state.action_lock != 0u && !c.suppression_exempt) return true;
    return c.IsBlocked();
}

void RefreshLowHpFlag(Combatant& c) noexcept {
    if (c.IsAlive() && c.hp < (c.max_hp >> 2)) {
        c.status |= sim_rules::kStatusLowHp;
    } else {
        c.status &= static_cast<u16>(~sim_rules::kStatusLowHp);
    }
}

} // namespace

BattleMachine::BattleMachine(sim_rules::RuleLimits limits, const data::PrototypeCatalog* catalog,
                             sim::RulePipelineRegistry* rule_registry, sim::EventBus* event_bus,
                             sim::LuauHost* luau) noexcept
    : m_rules(rule_registry, limits), m_catalog(catalog), m_event_bus(event_bus), m_luau(luau),
      m_spells(catalog, &m_rules, event_bus, luau), m_boss_ai(catalog, &m_rules, event_bus, luau) {}

void BattleMachine::SetLimits(sim_rules::RuleLimits limits) noexcept {
    m_rules.SetLimits(limits);
}

void BattleMachine::SetCatalog(const data::PrototypeCatalog* catalog) noexcept {
    m_catalog = catalog;
    m_spells.SetCatalog(catalog);
    m_boss_ai.SetCatalog(catalog);
}

void BattleMachine::SetRuleRegistry(sim::RulePipelineRegistry* registry) noexcept {
    m_rules.SetRegistry(registry);
}

void BattleMachine::SetEventBus(sim::EventBus* event_bus) noexcept {
    m_event_bus = event_bus;
    m_spells.SetEventBus(event_bus);
    m_boss_ai.SetEventBus(event_bus);
}

void BattleMachine::SetLuauHost(sim::LuauHost* luau) noexcept {
    m_luau = luau;
    m_spells.SetLuauHost(luau);
    m_boss_ai.SetLuauHost(luau);
}

void BattleMachine::StartBattle(BattleStartConfig config) {
    m_state = BattleState{};
    m_state.encounter_id = config.encounter_id;
    m_state.area_id = config.area_id;
    m_state.scripted = config.scripted || config.encounter_id != 0u;
    m_state.surprise = config.surprise;
    m_state.formation = config.formation;
    m_state.has_midas_stone = config.has_midas_stone;
    m_state.phase = BattlePhase::CommandSelect;
    m_state.outcome = BattleOutcome::InProgress;
    m_state.round = 1u;
    m_state.learned_ability_bits = std::move(config.initial_learned_bits);
    m_state.rng.Seed(config.rng_seed);

    const bool classic = m_rules.Limits().IsClassic();
    const usize party_count = classic ? std::min(kClassicPartySize, config.party.size()) : config.party.size();
    const usize enemy_count = classic ? std::min(kClassicEnemyCount, config.enemies.size()) : config.enemies.size();
    m_state.combatants.reserve(party_count + enemy_count);
    const auto add_side = [&](::core::MutSpan<Combatant> members, CombatantSide side, u32 slot) {
        for (auto& member : members) {
            member.side = side;
            member.slot = slot++;
            member.active = true;
            member.escaped = false;
            member.base = member.stats;
            member.stat_multipliers.fill(0);
            RefreshLowHpFlag(member);
            m_state.combatants.push_back(std::move(member));
        }
    };
    add_side(::core::MutSpan<Combatant>(config.party).first(party_count), CombatantSide::Party, 0u);
    const auto first_enemy = static_cast<u32>(classic ? kClassicPartySize : party_count);
    add_side(::core::MutSpan<Combatant>(config.enemies).first(enemy_count), CombatantSide::Enemy, first_enemy);
    m_state.initial_enemy_count = static_cast<u32>(enemy_count);

    m_state.RefreshLivingCounts();
    ApplyFormationStats();

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<BattleStartedEvent>(BattleStartedEvent{
            .encounter_id = m_state.encounter_id,
            .party_count = m_state.living_party_count,
            .enemy_count = m_state.living_enemy_count,
            .scripted = m_state.scripted,
        });
    }
    if (m_luau == nullptr) return;
    const std::array<std::pair<StrView, sim::LuauScalar>, 3u> fields{{
        {"encounter_id", static_cast<f64>(m_state.encounter_id)},
        {"party_count", static_cast<f64>(m_state.living_party_count)},
        {"enemy_count", static_cast<f64>(m_state.living_enemy_count)},
    }};
    m_luau->DispatchEvent("battle.start"_id, fields);
}

void BattleMachine::ApplyFormationStats() {
    if (m_state.formation_applied) return;
    m_state.formation_applied = true;

    const auto& limits = m_rules.Limits();
    i64 leader_agility = 0;
    usize position = 0u;
    for (auto& member : m_state.combatants) {
        if (!member.IsPlayer() || !member.active) continue;
        auto& base = member.base;
        if (position == 0u) leader_agility = base.agility;
        switch (m_state.formation) {
        case PartyFormation::Attack:
            if (position == 0u) {
                base.power = AddStatClamped(base.power, base.power >> 1, limits);
                base.defense = AddStatClamped(base.defense, -(base.defense >> 2), limits);
                base.reprisal_chance = std::clamp<i64>(base.reprisal_chance * 2, 0, kPercent);
            }
            break;
        case PartyFormation::Defense:
            if (!member.IsBlocked()) base.agility = AddStatClamped(base.agility, -(base.agility >> 2), limits);
            break;
        case PartyFormation::Chain:
            if (!member.IsBlocked()) {
                base.agility = leader_agility;
                base.defense = AddStatClamped(base.defense, -(base.defense >> 1), limits);
            }
            break;
        case PartyFormation::Magic:
            ApplyMagicFormation(base.intelligence, position, limits);
            break;
        case PartyFormation::Normal:
        case PartyFormation::Refuge:
            break;
        }
        member.stats = base;
        ++position;
    }
}

ExTurnMode BattleMachine::EvaluateExTurns() {
    ::core::SmallVector<i64, internal::kInlineSideSize> party_agilities;
    ::core::SmallVector<i64, internal::kInlineSideSize> enemy_agilities;
    for (const auto& member : m_state.combatants) {
        if (member.IsBlocked()) continue;
        auto& agilities = member.IsPlayer() ? party_agilities : enemy_agilities;
        agilities.push_back(member.stats.agility);
    }
    const auto enemy_threshold = sim_rules::ComputeExTurnThresholds(enemy_agilities, m_rules.Limits());
    const auto party_threshold = sim_rules::ComputeExTurnThresholds(party_agilities, m_rules.Limits());

    bool party_ex = false;
    bool enemy_ex = false;
    std::vector<u32> ex_slots;
    for (auto& member : m_state.combatants) {
        member.preemptive_turn = false;
        if (member.IsBlocked()) continue;
        const auto threshold = member.IsPlayer() ? enemy_threshold : party_threshold;
        if (!m_rules.EvaluateExTurn(member.stats.agility, threshold)) continue;

        member.preemptive_turn = true;
        if (member.IsPlayer()) {
            party_ex = true;
        } else {
            enemy_ex = true;
        }
        if (m_event_bus != nullptr) ex_slots.push_back(member.slot);
    }

    // The event records qualifiers before an ambush suppresses the party's turns.
    if (m_state.surprise == kEnemyAmbush) {
        party_ex = false;
        for (auto& member : m_state.combatants) {
            if (member.IsPlayer()) member.preemptive_turn = false;
        }
    }

    const auto mode = ResolveExTurnMode(party_ex, enemy_ex);
    m_state.ex_turn_mode = mode;

    if (mode != ExTurnMode::None && m_event_bus != nullptr) {
        m_event_bus->Trigger<ExTurnGrantedEvent>(ExTurnGrantedEvent{
            .round = m_state.round,
            .mode = mode,
            .slots = std::move(ex_slots),
        });
    }
    return mode;
}

namespace {

// Preserve the first command for duplicate slots. Sparse modded IDs never size the index.
class PartyCommands {
public:
    explicit PartyCommands(Span<const BattleAction> actions) : m_actions(actions) {
        m_by_slot.resize(std::max(actions.size(), internal::kInlineSideSize));
        for (const auto& action : actions) {
            if (action.actor_slot >= m_by_slot.size()) {
                m_highest_sparse_slot = std::max(m_highest_sparse_slot, action.actor_slot);
            } else if (m_by_slot[action.actor_slot] == nullptr) {
                m_by_slot[action.actor_slot] = &action;
            }
        }
    }

    [[nodiscard]] const BattleAction* Find(u32 slot) const noexcept {
        if (slot < m_by_slot.size()) return m_by_slot[slot];
        if (slot > m_highest_sparse_slot) return nullptr;
        const auto found = std::ranges::find(m_actions, slot, &BattleAction::actor_slot);
        return found == m_actions.end() ? nullptr : &*found;
    }

private:
    Span<const BattleAction> m_actions;
    u32 m_highest_sparse_slot = 0u;
    ::core::SmallVector<const BattleAction*, internal::kInlineSideSize> m_by_slot;
};

[[nodiscard]] sim_rules::TurnSpeedEntry BuildTurnSpeedEntry(const Combatant& member, const PartyCommands& queued,
                                                            const SpellPipelineRunner& spells) {
    sim_rules::TurnSpeedEntry entry{
        .slot = member.slot,
        .is_player = member.IsPlayer(),
        .agility = member.stats.agility,
        .level = member.level,
    };
    if (!member.IsPlayer()) return entry;
    const auto* action = queued.Find(member.slot);
    if (action == nullptr) return entry;
    entry.command_type = static_cast<u8>(action->command);
    if (action->command == BattleCommandType::Ability) {
        if (const auto spec = spells.ResolveSpec(action->ability_id)) {
            entry.ability_type = static_cast<u8>(spec->ability_type & internal::kAbilityTypeMask);
        }
    }
    return entry;
}

} // namespace

std::vector<u32> BattleMachine::BuildTurnOrder(Span<const BattleAction> queued_party_actions) {
    ::core::SmallVector<sim_rules::TurnOrderRank, 2u * internal::kInlineSideSize> ranks;
    ranks.reserve(m_state.combatants.size());
    const PartyCommands queued{queued_party_actions};

    for (const auto& c : m_state.combatants) {
        if (c.IsBlocked()) continue;
        const auto entry = BuildTurnSpeedEntry(c, queued, m_spells);
        const i64 speed = m_rules.EvaluateTurnSpeed(entry, m_state.rng);
        ranks.push_back(sim_rules::TurnOrderRank{.speed = speed, .slot = c.slot});
    }

    sim_rules::SortTurnOrder(ranks, m_rules.Limits());
    m_state.turn_order.clear();
    m_state.turn_order.reserve(ranks.size());
    for (const auto& r : ranks) m_state.turn_order.push_back(r.slot);
    m_state.turn_cursor = 0u;

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<TurnOrderBuiltEvent>(TurnOrderBuiltEvent{
            .round = m_state.round,
            .order = m_state.turn_order,
        });
    }
    return m_state.turn_order;
}

namespace {

[[nodiscard]] ActionValidation Reject(ActionRejectReason reason, Str detail) {
    return {.allowed = false, .reason = reason, .detail = std::move(detail)};
}

[[nodiscard]] ActionValidation ValidateAccession(const BattleAction& action, const Combatant& actor) noexcept {
    if (actor.IsDragonForm()) return Reject(ActionRejectReason::AlreadyInDragonForm, "already in dragon form");

    const auto& genes = action.dragon_genes;
    // The ability route reports missing genes as an AP error, unlike the dedicated command.
    if (action.command == BattleCommandType::Ability) {
        if (genes.empty() || actor.ap < sim_rules::ComputeDragonGeneApCost(genes)) {
            return Reject(ActionRejectReason::InsufficientAp, "invalid genes or AP");
        }
        return {.allowed = true};
    }

    constexpr usize kMaxGenes = 3u;
    if (genes.empty() || genes.size() > kMaxGenes) {
        return Reject(ActionRejectReason::InvalidDragonGenes, "need 1 to 3 dragon genes");
    }
    for (const u8 gene : genes) {
        if (gene >= sim_rules::kDragonGeneCount)
            return Reject(ActionRejectReason::InvalidDragonGenes, "gene id out of range");
    }
    if (actor.ap < sim_rules::ComputeDragonGeneApCost(genes)) {
        return Reject(ActionRejectReason::InsufficientAp, "not enough AP for accession");
    }
    return {.allowed = true};
}

[[nodiscard]] ActionValidation ValidateAbility(const BattleAction& action, const Combatant& actor,
                                               const SpellPipelineRunner& spells) noexcept {
    if (action.ability_id == kAbilityAccessionId) return ValidateAccession(action, actor);
    const auto spec = spells.ResolveSpec(action.ability_id);
    if (!spec) return Reject(ActionRejectReason::AbilityNotFound, "ability spec not found");
    if ((actor.status & sim_rules::kStatusSilenced) != 0u && spec->silenceable) {
        return Reject(ActionRejectReason::Silenced, "silenced caster");
    }
    if (actor.ap < spells.ComputeEffectiveApCost(*spec, actor)) {
        return Reject(ActionRejectReason::InsufficientAp, "insufficient AP");
    }
    return {.allowed = true};
}

sim_rules::ItemRecovery ItemEffect(const Combatant& target, u32 item) {
    return sim_rules::ResolveRecovery(item, {target.hp, target.ap, target.max_hp, target.max_ap, target.status});
}

[[nodiscard]] ActionValidation ValidateTarget(const BattleAction& action, const BattleState& state) noexcept {
    if (action.command == BattleCommandType::Examine) {
        const auto* target = state.FindCombatant(action.target.slot);
        if (target == nullptr || target->IsPlayer() || target->IsBlocked()) {
            return Reject(ActionRejectReason::InvalidTargetSlot, "invalid examine target");
        }
    } else if (action.command == BattleCommandType::Attack && action.target.scope == TargetScope::Single) {
        const auto* target = state.FindCombatant(action.target.slot);
        if (target == nullptr || !target->active)
            return Reject(ActionRejectReason::InvalidTargetSlot, "invalid attack target");
    }
    return {.allowed = true};
}

[[nodiscard]] ActionValidation ValidateCommand(const BattleAction& action, const Combatant& actor,
                                               const BattleState& state, const SpellPipelineRunner& spells) noexcept {
    switch (action.command) {
    case BattleCommandType::None:
        return Reject(ActionRejectReason::InvalidCommand, "command is none");
    case BattleCommandType::DragonAccession:
        return ValidateAccession(action, actor);
    case BattleCommandType::DragonRevert:
        if (!actor.IsDragonForm()) return Reject(ActionRejectReason::NotInDragonForm, "actor is not in dragon form");
        break;
    case BattleCommandType::Escape:
        if (actor.IsPlayer() && state.scripted) {
            return Reject(ActionRejectReason::EscapeBlockedInScriptedBattle, "cannot escape scripted boss battle");
        }
        break;
    case BattleCommandType::Ability:
        return ValidateAbility(action, actor, spells);
    case BattleCommandType::Examine:
    case BattleCommandType::Attack:
        return ValidateTarget(action, state);
    case BattleCommandType::Item: {
        const auto* recipient = state.FindCombatant(action.target.slot);
        if (!recipient || !recipient->active || recipient->escaped || recipient->side != actor.side)
            return Reject(ActionRejectReason::InvalidTargetSlot, "invalid item target");
        if (action.item_category != 0 || !ItemEffect(*recipient, action.item_id).Effective())
            return Reject(ActionRejectReason::InvalidCommand, "item has no effect");
        break;
    }
    case BattleCommandType::Defend:
        break;
    }
    return {.allowed = true};
}

[[nodiscard]] bool RollAllyTarget(const Combatant& actor, sim_rules::DeterministicRng& rng) noexcept {
    constexpr u8 kChargeLimit = 5u;
    constexpr i32 kChargeRollRange = 20;
    constexpr i32 kConfusionMask = 7;
    constexpr i32 kConfusionThreshold = 3;
    if (actor.dragon_form_queued) return rng.Mod(kChargeRollRange) < std::min(actor.charge_counter, kChargeLimit);
    return rng.Mask(kConfusionMask) >= kConfusionThreshold;
}

[[nodiscard]] u32 ChooseSlot(Span<const u32> slots, sim_rules::DeterministicRng& rng) noexcept {
    return slots[static_cast<usize>(rng.Mod(static_cast<i32>(slots.size())))];
}

} // namespace

ActionValidation BattleMachine::Query(const BattleAction& action) const noexcept {
    if (m_state.phase == BattlePhase::Uninitialized || m_state.phase == BattlePhase::Finished ||
        m_state.outcome != BattleOutcome::InProgress) {
        return Reject(ActionRejectReason::BattleNotActive, "battle is not active");
    }
    const auto* actor = m_state.FindCombatant(action.actor_slot);
    if (actor == nullptr) return Reject(ActionRejectReason::InvalidActorSlot, "unknown actor slot");
    if (!actor->CanAct()) return Reject(ActionRejectReason::ActorIncapacitated, "actor cannot act");
    if (actor->IsDragonForm() &&
        (action.command == BattleCommandType::Item || action.command == BattleCommandType::Examine)) {
        return Reject(ActionRejectReason::DragonFormRestricted, "item and examine commands are blocked in dragon form");
    }
    return ValidateCommand(action, *actor, m_state, m_spells);
}

BattleAction BattleMachine::ApplyConfusionOrBerserkRetarget(const BattleAction& action, const Combatant& actor) {
    if (!actor.IsPlayer()) return action;
    const bool forced_attack = (actor.status & sim_rules::kStatusConfused) != 0u || actor.charging ||
                               actor.berserk_kaiser || actor.dragon_form_queued;
    if (!forced_attack) return action;

    BattleAction out = action;
    out.command = BattleCommandType::Attack;
    if (m_state.influence_active) {
        const auto* target = m_state.FindCombatant(m_state.influence_target_slot);
        if (target != nullptr && target->IsAlive() && target->slot != actor.slot) {
            out.target = TargetSpec::SingleSlot(target->slot);
            return out;
        }
    }
    out.target = ChooseForcedTarget(actor, action.target);
    return out;
}

TargetSpec BattleMachine::ChooseForcedTarget(const Combatant& actor, TargetSpec fallback) {
    ::core::SmallVector<u32, internal::kInlineSideSize> allies;
    ::core::SmallVector<u32, internal::kInlineSideSize> enemies;
    for (const auto& member : m_state.combatants) {
        if (member.IsBlocked()) continue;
        if (!member.IsPlayer()) {
            enemies.push_back(member.slot);
        } else if (member.slot != actor.slot) {
            allies.push_back(member.slot);
        }
    }
    // Consume the side roll even if no ally can be targeted.
    if (RollAllyTarget(actor, m_state.rng) && !allies.empty())
        return TargetSpec::SingleSlot(ChooseSlot(allies, m_state.rng));
    if (enemies.empty()) return fallback;
    return TargetSpec::SingleSlot(ChooseSlot(enemies, m_state.rng));
}

TargetHitRecord BattleMachine::ExecutePhysicalStrike(Combatant& attacker, Combatant& target, StrikeKind kind) {
    const auto defenses =
        !attacker.IsPlayer() && target.IsPlayer() ? internal::CollectPartyDefenses(m_state) : internal::PartyDefenses{};
    auto req = internal::BuildPhysicalAttack(attacker, target, m_state.formation, defenses);
    req.is_critical =
        kind == StrikeKind::Critical ||
        (kind == StrikeKind::Normal && sim_rules::RollCriticalHit(attacker.stats.critical_chance, m_state.rng));
    const auto phys = m_rules.EvaluatePhysicalDamage(req, m_state.rng);

    TargetHitRecord hit{
        .target_slot = target.slot,
        .hp_delta = phys.damage,
        .hit_landed = phys.hit_landed,
        .critical = req.is_critical,
        .cured_statuses = phys.cured_statuses,
    };
    if (phys.cured_statuses != 0u) {
        target.status &= static_cast<u16>(~phys.cured_statuses);
    }
    if (phys.hit_landed) {
        target.hp = std::clamp<i64>(target.hp - phys.damage, 0, std::max<i64>(1, target.max_hp));
        if (target.hp == 0) hit.defeated = ResolveLethalStrike(target);
        RefreshLowHpFlag(target);
    }

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<DamageAppliedEvent>(DamageAppliedEvent{
            .attacker_slot = attacker.slot,
            .target_slot = target.slot,
            .hp_delta = hit.hp_delta,
            .ap_delta = 0,
            .critical = hit.critical,
            .defeated = hit.defeated,
        });
    }
    return hit;
}

bool BattleMachine::ResolveLethalStrike(Combatant& target) {
    if (target.IsPlayer() && target.IsDragonForm()) {
        RevertDragonForm(target, false);
        target.hp = 1;
    } else if (target.IsPlayer() && target.soul_gem_available) {
        target.soul_gem_available = false;
        target.hp = target.max_hp;
    } else {
        target.status |= sim_rules::kStatusKo;
        if (target.IsPlayer())
            CancelTurnSlot(target.slot);
        else
            HandleEnemyDefeat(target);
        return true;
    }
    target.status &= static_cast<u16>(~sim_rules::kStatusKo);
    return false;
}

namespace {

struct ReprisalAttempt {
    u32 defender_slot;
    u32 attacker_slot;
    BattleCommandType command;
    u32 ability_id;
    bool already_reprisal;
};

[[nodiscard]] bool CanReprise(BattleState& state, CombatantSide side, const ReprisalAttempt& attempt) {
    if (attempt.already_reprisal) return false;
    const auto* defender = state.FindCombatant(attempt.defender_slot);
    const auto* attacker = state.FindCombatant(attempt.attacker_slot);
    const bool party_defender = side == CombatantSide::Party;
    if (defender == nullptr || attacker == nullptr || defender->IsPlayer() != party_defender ||
        attacker->IsPlayer() == party_defender)
        return false;
    constexpr u16 kBlockMask =
        sim_rules::kStatusParalyzed | sim_rules::kStatusConfused | sim_rules::kStatusSleeping | sim_rules::kStatusKo;
    if ((defender->status & kBlockMask) != 0u) return false;
    if (defender->IsPlayer()) {
        if (defender->examining || (defender->status & sim_rules::kStatusEgg) != 0u) return false;
    } else if ((defender->event_flags & kEnemyFlagReprisal) == 0u) {
        return false;
    }
    if (attempt.command == BattleCommandType::Ability && attempt.ability_id == kAbilityTimedBlowId) return false;
    if (state.action_lock != 0u && !defender->suppression_exempt) return false;
    return sim_rules::RollReprisal(defender->stats.reprisal_chance, defender->forced_reprisal, state.rng);
}

struct SkillObservation {
    u32 actor_slot;
    u32 ability_id;
    const SpellSpec& spec;
    bool classic;

    [[nodiscard]] bool Roll(BattleState& state, const Combatant& member) const noexcept {
        if (!member.IsPlayer() || member.IsBlocked() || !member.examining || member.examine_target_slot != actor_slot)
            return false;
        if (classic && member.learned_skills.size() >= kClassicSkillListLimit) return false;
        // Failed attempts on unlearnable abilities still advance the battle RNG.
        if (!spec.learnable) return state.rng.Mod(2) == 0;
        if (state.HasLearnedAbility(ability_id)) return false;
        constexpr u8 kDifficultyShift = 4u;
        constexpr u8 kDifficultyMask = 0x07u;
        const auto difficulty = static_cast<usize>((spec.ability_type >> kDifficultyShift) & kDifficultyMask);
        const auto& odds = member.character_id == kCharacterIdPeco ? kLearnOddsPeco : kLearnOddsStandard;
        return state.rng.Mod(odds[difficulty]) == 0;
    }

    [[nodiscard]] Combatant* ChooseLearner(BattleState& state, const TargetSpec& target) const {
        if (target.scope == TargetScope::Single) {
            auto* direct = state.FindCombatant(target.slot);
            if (direct != nullptr && Roll(state, *direct)) return direct;
        }
        // The direct target gets a second chance when rolling the whole party.
        ::core::SmallVector<u32, internal::kInlineSideSize> candidates;
        for (const auto& member : state.combatants) {
            if (Roll(state, member)) candidates.push_back(member.slot);
        }
        if (candidates.empty()) return nullptr;
        return state.FindCombatant(ChooseSlot(candidates, state.rng));
    }
};

} // namespace

bool BattleMachine::CanPartyReprisal(u32 defender_slot, u32 attacker_slot, BattleCommandType incoming_cmd,
                                     u32 incoming_ability_id, bool already_reprisal) {
    return CanReprise(m_state, CombatantSide::Party,
                      {defender_slot, attacker_slot, incoming_cmd, incoming_ability_id, already_reprisal});
}

bool BattleMachine::CanEnemyReprisal(u32 defender_slot, u32 attacker_slot, BattleCommandType incoming_cmd,
                                     u32 incoming_ability_id, bool already_reprisal) {
    return CanReprise(m_state, CombatantSide::Enemy,
                      {defender_slot, attacker_slot, incoming_cmd, incoming_ability_id, already_reprisal});
}

Opt<u32> BattleMachine::TryLearnSkillFromAction(u32 actor_slot, u32 ability_id, const TargetSpec& target) {
    const auto spec = m_spells.ResolveSpec(ability_id);
    if (!spec) return std::nullopt;
    const SkillObservation observation{actor_slot, ability_id, *spec, m_rules.Limits().IsClassic()};
    auto* learner = observation.ChooseLearner(m_state, target);
    if (learner == nullptr || !spec->learnable) return std::nullopt;

    if (!std::ranges::contains(learner->learned_skills, ability_id)) learner->learned_skills.push_back(ability_id);
    if (!std::ranges::contains(learner->known_abilities, ability_id)) learner->known_abilities.push_back(ability_id);
    m_state.MarkLearnedAbility(ability_id);
    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<SkillLearnedEvent>(SkillLearnedEvent{
            .learner_slot = learner->slot,
            .source_slot = actor_slot,
            .ability_id = ability_id,
        });
    }
    if (m_luau == nullptr) return learner->slot;
    const std::array<std::pair<StrView, sim::LuauScalar>, 3u> fields{{
        {"learner_slot", static_cast<f64>(learner->slot)},
        {"source_slot", static_cast<f64>(actor_slot)},
        {"ability_id", static_cast<f64>(ability_id)},
    }};
    m_luau->DispatchEvent("battle.skill_learned"_id, fields);
    return learner->slot;
}

namespace {

void EnterDragonForm(Combatant& actor, sim_rules::DragonSpliceResult& splice, const sim_rules::RuleEngine& rules) {
    actor.dragon = DragonFormBackup{
        .active = true,
        .form_id = splice.form_id,
        .palette_id = splice.palette_id,
        .initial_ap_cost = splice.initial_ap_cost,
        .per_round_ap_upkeep = rules.EvaluateDragonApUpkeep(splice.initial_ap_cost, splice.form_id),
        .saved_max_hp = actor.max_hp,
        .saved_max_ap = actor.max_ap,
        .saved_base = actor.base,
        .saved_abilities = std::move(actor.known_abilities),
    };
    actor.dragon_form_new = true;
    actor.berserk_kaiser = splice.berserk_kaiser;
    actor.controlled_kaiser = splice.controlled_kaiser;

    const i64 hp_ratio_num = std::max<i64>(1, actor.hp);
    const i64 prev_max_hp = std::max<i64>(1, actor.max_hp);
    actor.max_hp = std::max<i64>(1, splice.max_hp);
    actor.hp = std::clamp<i64>((hp_ratio_num * actor.max_hp) / prev_max_hp, 1, actor.max_hp);
    actor.base.power = splice.power;
    actor.base.defense = splice.defense;
    actor.base.agility = splice.agility;
    actor.base.intelligence = splice.intelligence;
    actor.base.resistances = splice.resistances;
    actor.known_abilities = std::move(splice.abilities);
    internal::RescaleCombatantStats(actor, rules.Limits());
}

} // namespace

bool BattleMachine::ExecuteDragonAccession(Combatant& actor, Span<const u8> genes, BattleTurnResult& out) {
    ::core::SmallVector<u8, internal::kInlineSideSize> ally_ids;
    for (const auto& c : m_state.combatants) {
        if (c.IsPlayer() && !c.IsBlocked() && c.slot != actor.slot) {
            ally_ids.push_back(c.character_id);
        }
    }
    const sim_rules::DragonSpliceRequest req{
        .genes = genes,
        .base_max_hp = actor.max_hp,
        .base_power = actor.base.power,
        .base_defense = actor.base.defense,
        .base_agility = actor.base.agility,
        .base_intelligence = actor.base.intelligence,
        .fatigue = actor.fatigue,
        .ally_character_ids = ally_ids,
        .living_party_count = m_state.living_party_count,
    };
    auto splice = sim_rules::ResolveDragonSplice(req, m_state.rng, m_rules.Limits());
    if (actor.ap < splice.initial_ap_cost) return false;

    actor.ap -= splice.initial_ap_cost;
    out.ap_spent = splice.initial_ap_cost;

    EnterDragonForm(actor, splice, m_rules);

    out.dragon_transformed = true;
    out.dragon_form_id = splice.form_id;

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<DragonTransformedEvent>(DragonTransformedEvent{
            .actor_slot = actor.slot,
            .form_id = splice.form_id,
            .palette_id = splice.palette_id,
            .initial_ap_cost = splice.initial_ap_cost,
        });
    }
    if (m_luau == nullptr) return true;
    const std::array<std::pair<StrView, sim::LuauScalar>, 3u> fields{{
        {"actor_slot", static_cast<f64>(actor.slot)},
        {"form_id", static_cast<f64>(splice.form_id)},
        {"ap_cost", static_cast<f64>(splice.initial_ap_cost)},
    }};
    m_luau->DispatchEvent("battle.dragon_form"_id, fields);
    return true;
}

void BattleMachine::RevertDragonForm(Combatant& actor, bool out_of_ap) {
    if (!actor.dragon.active) return;
    const u8 old_form = actor.dragon.form_id;
    actor.max_hp = std::max<i64>(1, actor.dragon.saved_max_hp);
    actor.max_ap = actor.dragon.saved_max_ap;
    actor.hp = std::min(actor.hp, actor.max_hp);
    actor.ap = std::min(actor.ap, actor.max_ap);
    actor.base = actor.dragon.saved_base;
    actor.known_abilities = std::move(actor.dragon.saved_abilities);
    actor.dragon = DragonFormBackup{};
    actor.dragon_form_new = false;
    actor.berserk_kaiser = false;
    actor.controlled_kaiser = false;
    internal::RescaleCombatantStats(actor, m_rules.Limits());

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<DragonRevertedEvent>(DragonRevertedEvent{
            .actor_slot = actor.slot,
            .form_id = old_form,
            .out_of_ap = out_of_ap,
        });
    }
}

bool BattleMachine::TryExecuteEscape(Combatant& actor) {
    if (!actor.IsPlayer()) {
        actor.escaped = true;
        CancelTurnSlot(actor.slot);
        m_state.RefreshLivingCounts();
        CheckBattleOutcome();
        return true;
    }

    ++m_state.escape_attempts;
    if (m_state.scripted) return false;
    constexpr u8 kGuaranteedEscapeAttempt = 3u;
    if (m_state.escape_attempts < kGuaranteedEscapeAttempt && !RollPartyEscape()) return false;
    FinishBattle(BattleOutcome::Escaped);
    return true;
}

bool BattleMachine::RollPartyEscape() {
    i64 party_agi_sum = 0;
    u32 party_cnt = 0u;
    i64 enemy_agi_sum = 0;
    u32 enemy_cnt = 0u;
    bool party_low_hp = false;
    for (const auto& c : m_state.combatants) {
        if (c.IsBlocked()) continue;
        if (c.IsPlayer()) {
            party_agi_sum += c.stats.agility;
            ++party_cnt;
            if ((c.status & sim_rules::kStatusLowHp) != 0u) party_low_hp = true;
        } else {
            enemy_agi_sum += c.stats.agility;
            ++enemy_cnt;
        }
    }
    const i64 party_avg = party_cnt > 0u ? (party_agi_sum / static_cast<i64>(party_cnt)) : 0;
    const i64 enemy_avg = enemy_cnt > 0u ? (enemy_agi_sum / static_cast<i64>(enemy_cnt)) : 0;
    const u8 chance = m_rules.EvaluateEscapeChance(party_avg - enemy_avg, m_state.escape_attempts, party_low_hp);
    constexpr i32 kEscapeMask = 0x3F;
    return chance >= static_cast<u8>(m_state.rng.Mask(kEscapeMask)) || m_state.surprise == kPartyInitiative;
}

void BattleMachine::RollEnemyDrops(Combatant& enemy) {
    constexpr i32 kDropRollMask = 0xFF;
    const bool classic = m_rules.Limits().IsClassic();
    for (auto& slot : enemy.drops) {
        if (slot.item_id == 0u || slot.rate == 0u) continue;
        const u8 chance = kEnemyDropChances[std::min<usize>(slot.rate, kEnemyDropChances.size() - 1u)];
        if (chance < static_cast<u8>(m_state.rng.Mask(kDropRollMask))) continue;

        bool merged = false;
        for (auto& existing : m_state.drops) {
            if (existing.item_id == slot.item_id && existing.category == slot.category) {
                ++existing.count;
                merged = true;
                break;
            }
        }
        if (!merged && (!classic || m_state.drops.size() < kClassicDropListLimit)) {
            m_state.drops.push_back(DroppedItem{.item_id = slot.item_id, .category = slot.category, .count = 1u});
        }
        slot.item_id = 0u;
    }
}

void BattleMachine::HandleEnemyDefeat(Combatant& enemy) {
    enemy.status |= sim_rules::kStatusKo;
    m_state.reward_exp += enemy.reward_exp;
    m_state.reward_zenny += m_rules.EvaluateBattleZenny(enemy.reward_zenny, m_state.has_midas_stone);
    enemy.reward_zenny = 0;
    CancelTurnSlot(enemy.slot);
    RollEnemyDrops(enemy);
    if (m_state.influence_active && m_state.influence_battler_slot == enemy.slot) {
        m_state.influence_active = false;
    }
}

void BattleMachine::CancelTurnSlot(u32 slot) noexcept {
    for (usize i = m_state.turn_cursor; i < m_state.turn_order.size(); ++i) {
        if (m_state.turn_order[i] == slot) {
            m_state.turn_order[i] = kCancelledTurn;
        }
    }
}

void BattleMachine::CheckBattleOutcome() {
    m_state.RefreshLivingCounts();
    if (m_state.outcome != BattleOutcome::InProgress) return;
    if (m_state.living_enemy_count == 0u)
        FinishBattle(BattleOutcome::Victory);
    else if (m_state.living_party_count == 0u)
        FinishBattle(BattleOutcome::Defeat);
}

void BattleMachine::FinishBattle(BattleOutcome outcome) {
    m_state.outcome = outcome;
    m_state.phase = BattlePhase::Finished;
    if (m_event_bus != nullptr) {
        const BattleEndedEvent event{
            .encounter_id = m_state.encounter_id,
            .outcome = outcome,
            .reward_exp = m_state.reward_exp,
            .reward_zenny = m_state.reward_zenny,
        };
        m_event_bus->Trigger<BattleEndedEvent>(event);
    }
    if (m_luau == nullptr) return;
    const std::array<std::pair<StrView, sim::LuauScalar>, 4u> fields{{
        {"encounter_id", static_cast<f64>(m_state.encounter_id)},
        {"outcome", static_cast<f64>(static_cast<u8>(m_state.outcome))},
        {"reward_exp", static_cast<f64>(m_state.reward_exp)},
        {"reward_zenny", static_cast<f64>(m_state.reward_zenny)},
    }};
    m_luau->DispatchEvent("battle.ended"_id, fields);
}

namespace {

void ConsumeBoosts(Combatant& actor, u32 ability_id) noexcept {
    if (ability_id != kAbilityFocusId) {
        actor.power_boost = false;
        actor.focus_counter = 0u;
    }
    if (ability_id != kAbilityMeditationId) {
        actor.meditation = false;
        actor.meditation_counter = 0u;
    }
}

[[nodiscard]] Combatant* ChooseAttackTarget(BattleState& state, const Combatant& attacker, u32 target_slot) noexcept {
    auto* target = state.FindCombatant(target_slot);
    if (target != nullptr && target->IsAlive()) return target;
    for (auto& member : state.combatants) {
        if (member.IsPlayer() != attacker.IsPlayer() && member.IsAlive()) return &member;
    }
    return nullptr;
}

TargetHitRecord RecoverTarget(Combatant& target, u32 item) {
    const auto effect = ItemEffect(target, item);
    target.hp += effect.hp;
    target.ap += effect.ap;
    target.status &= static_cast<u16>(~effect.cured);
    RefreshLowHpFlag(target);
    return {.target_slot = target.slot, .hp_delta = -effect.hp, .ap_delta = -effect.ap, .cured_statuses = effect.cured};
}

} // namespace

void BattleMachine::TryReprisal(Combatant& counterattacker, Combatant& initiator, BattleTurnResult& result) {
    if (!counterattacker.IsAlive() || !initiator.IsAlive()) return;
    const bool reprisal =
        counterattacker.IsPlayer()
            ? CanPartyReprisal(counterattacker.slot, initiator.slot, result.command, result.resolved_ability_id, false)
            : CanEnemyReprisal(counterattacker.slot, initiator.slot, result.command, result.resolved_ability_id, false);
    if (!reprisal) return;

    const auto counter = ExecutePhysicalStrike(counterattacker, initiator, StrikeKind::Reprisal);
    result.reprisal_triggered = true;
    result.reprisal_actor_slot = counterattacker.slot;
    result.reprisal_damage = counter.hp_delta;
    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<ReprisalTriggeredEvent>(ReprisalTriggeredEvent{
            .defender_slot = counterattacker.slot,
            .attacker_slot = initiator.slot,
            .damage = counter.hp_delta,
        });
    }
}

void BattleMachine::ExecuteAttack(Combatant& actor, const BattleAction& action, BattleTurnResult& result) {
    auto* target = ChooseAttackTarget(m_state, actor, action.target.slot);
    if (target == nullptr) return;

    const auto kind = action.force_critical ? StrikeKind::Critical : StrikeKind::Normal;
    const auto hit = ExecutePhysicalStrike(actor, *target, kind);
    result.hits.push_back(hit);
    if (!target->IsPlayer()) {
        result.reactions_triggered += m_boss_ai.EvaluateHitReactions(m_state, target->slot,
                                                                     HitEventContext{
                                                                         .action_type = BattleCommandType::Attack,
                                                                         .attacker_slot = actor.slot,
                                                                         .element_mask = actor.weapon_elements,
                                                                         .hp_change = hit.hp_delta,
                                                                     });
    }
    TryReprisal(*target, actor, result);
}

void BattleMachine::ApplySpellReactions(const Combatant& actor, u16 element_mask, BattleTurnResult& result) {
    for (const auto& hit : result.hits) {
        auto* target = m_state.FindCombatant(hit.target_slot);
        if (target == nullptr) continue;
        if (hit.defeated) {
            if (target->IsPlayer())
                CancelTurnSlot(target->slot);
            else
                HandleEnemyDefeat(*target);
        }
        if (target->IsPlayer()) continue;
        result.reactions_triggered += m_boss_ai.EvaluateHitReactions(m_state, target->slot,
                                                                     HitEventContext{
                                                                         .action_type = BattleCommandType::Ability,
                                                                         .attacker_slot = actor.slot,
                                                                         .ability_id = result.resolved_ability_id,
                                                                         .element_mask = element_mask,
                                                                         .hp_change = hit.hp_delta,
                                                                     });
    }
}

void BattleMachine::ExecuteAbility(Combatant& actor, const BattleAction& action, BattleTurnResult& result) {
    if (action.ability_id == kAbilityAccessionId) {
        (void)ExecuteDragonAccession(actor, action.dragon_genes, result);
        return;
    }
    auto spell = m_spells.Execute(m_state, actor.slot, action.ability_id, action.target);
    result.resolved_ability_id = spell.resolved_ability_id;
    result.ap_spent = spell.ap_spent;
    result.hits = std::move(spell.hits);
    if (spell.dragon_reverted) {
        RevertDragonForm(actor, false);
        result.dragon_reverted = true;
    }

    const auto spec = m_spells.ResolveSpec(result.resolved_ability_id);
    ApplySpellReactions(actor, spec ? spec->element_mask : u16{0u}, result);

    // Reactions can defeat either participant before a counterattack or skill roll.
    if (spec && spec->physical_pose && (spec->targeting_flags & kAbilityTargetAll) == 0u && result.hits.size() == 1u) {
        if (auto* target = m_state.FindCombatant(result.hits.front().target_slot)) {
            TryReprisal(*target, actor, result);
        }
    }
    if (actor.IsPlayer() || !spell.succeeded) return;
    if (const auto learner = TryLearnSkillFromAction(actor.slot, result.resolved_ability_id, action.target)) {
        result.skill_learned = true;
        result.learner_slot = *learner;
        result.learned_ability_id = result.resolved_ability_id;
    }
}

void BattleMachine::ExecuteCommand(Combatant& actor, const BattleAction& action, BattleTurnResult& result) {
    switch (action.command) {
    case BattleCommandType::Defend:
        actor.defending = true;
        break;
    case BattleCommandType::Examine:
        actor.examining = true;
        actor.examine_target_slot = action.target.slot;
        if (auto* target = m_state.FindCombatant(action.target.slot)) target->identified = true;
        break;
    case BattleCommandType::Escape:
        result.escaped = TryExecuteEscape(actor);
        break;
    case BattleCommandType::DragonAccession:
        (void)ExecuteDragonAccession(actor, action.dragon_genes, result);
        break;
    case BattleCommandType::DragonRevert:
        RevertDragonForm(actor, false);
        result.dragon_reverted = true;
        break;
    case BattleCommandType::Attack:
        ExecuteAttack(actor, action, result);
        break;
    case BattleCommandType::Ability:
        ExecuteAbility(actor, action, result);
        break;
    case BattleCommandType::Item:
        result.hits.push_back(RecoverTarget(*m_state.FindCombatant(action.target.slot), action.item_id));
        break;
    case BattleCommandType::None:
    default:
        return;
    }
    ConsumeBoosts(actor, result.resolved_ability_id);
}

BattleTurnResult BattleMachine::Execute(const BattleAction& raw_action) {
    BattleTurnResult result{};
    result.validation = Query(raw_action);
    if (!result.validation.allowed) {
        result.outcome = m_state.outcome;
        return result;
    }

    auto& actor = *m_state.FindCombatant(raw_action.actor_slot);
    const auto action = ApplyConfusionOrBerserkRetarget(raw_action, actor);
    result.actor_slot = action.actor_slot;
    result.command = action.command;
    result.executed = true;
    ExecuteCommand(actor, action, result);
    CheckBattleOutcome();
    result.outcome = m_state.outcome;

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<ActionExecutedEvent>(ActionExecutedEvent{
            .actor_slot = result.actor_slot,
            .command = result.command,
            .ability_id = result.resolved_ability_id,
            .hit_count = static_cast<u32>(result.hits.size()),
        });
    }
    return result;
}

BattleTurnResult BattleMachine::ExecuteEnemyTurn(u32 enemy_slot) {
    const auto decision = m_boss_ai.ChooseEnemyAction(m_state, enemy_slot);
    if (decision.action.command == BattleCommandType::None) {
        return BattleTurnResult{.executed = false, .actor_slot = enemy_slot, .outcome = m_state.outcome};
    }
    return Execute(decision.action);
}

void BattleMachine::ResetRoundTransients() noexcept {
    for (auto& c : m_state.combatants) {
        c.defending = false;
        c.examining = false;
    }
}

void BattleMachine::TickCountdowns(RoundEndSummary& summary) {
    for (auto& c : m_state.combatants) {
        if (IsActionLocked(m_state, c)) continue;
        const auto ticked = sim_rules::TickStatusCounters(sim_rules::StatusTickInput{
            .dragon_form_queued = c.dragon_form_queued,
            .has_egg = (c.status & sim_rules::kStatusEgg) != 0u,
            .charging = c.charging,
            .charge_counter = c.charge_counter,
            .status_counter = c.status_counter,
            .is_player = c.IsPlayer(),
        });
        c.charge_counter = ticked.charge_counter;
        c.status_counter = ticked.status_counter;

        if (ticked.charge_expired) {
            c.charge_counter = 0u;
            c.charging = false;
            c.hp = 0;
            c.status |= sim_rules::kStatusKo;
            if (!c.IsPlayer()) HandleEnemyDefeat(c);
            ++summary.berserk_penalties;
        }

        if (ticked.egg_hatched) {
            c.status_counter = 0u;
            c.hp = c.max_hp;
            c.ap = c.max_ap;
            constexpr u16 kHatchClearMask = 0x08FFu;
            c.status &= static_cast<u16>(~kHatchClearMask);
            ++summary.eggs_hatched;
        }
    }

    if (m_state.action_lock == 0u) return;
    --m_state.action_lock;
    if (m_state.action_lock != 0u) return;
    for (auto& member : m_state.combatants) {
        if (!member.IsBlocked()) member.suppression_exempt = false;
    }
}

void BattleMachine::RecoverStatus(CombatantSide side, u16 status, u32& count) {
    constexpr usize kStatusResistance = 7u;
    const bool party = side == CombatantSide::Party;
    for (auto& member : m_state.combatants) {
        if (member.IsPlayer() != party || IsActionLocked(m_state, member) || (member.status & status) == 0u) continue;
        if (!sim_rules::RollStatusRecovery(member.recovery_counter, member.stats.resistances[kStatusResistance],
                                           m_state.rng)) {
            ++member.recovery_counter;
            continue;
        }
        member.recovery_counter = 0u;
        member.status &= static_cast<u16>(~status);
        ++count;
        if (m_event_bus != nullptr) {
            m_event_bus->Trigger<StatusTickedEvent>(
                StatusTickedEvent{.slot = member.slot, .status_mask = status, .recovered = true});
        }
    }
}

void BattleMachine::ApplyRoundHP(Combatant& member, i64 hp) {
    member.hp = std::max<i64>(0, hp);
    if (member.hp == 0) {
        member.status |= sim_rules::kStatusKo;
        if (!member.IsPlayer()) HandleEnemyDefeat(member);
    }
    RefreshLowHpFlag(member);
}

void BattleMachine::ApplyPoison(RoundEndSummary& summary) {
    for (auto& member : m_state.combatants) {
        if (IsActionLocked(m_state, member) || (member.status & sim_rules::kStatusPoisoned) == 0u) continue;
        const i64 damage = sim_rules::ComputePoisonDamage(member.hp);
        ApplyRoundHP(member, member.hp - damage);
        ++summary.poison_ticks;
        if (m_event_bus != nullptr) {
            m_event_bus->Trigger<StatusTickedEvent>(
                StatusTickedEvent{.slot = member.slot, .status_mask = sim_rules::kStatusPoisoned, .hp_delta = damage});
        }
    }
}

void BattleMachine::ApplyRegeneration(RoundEndSummary& summary) {
    for (auto& c : m_state.combatants) {
        if (IsActionLocked(m_state, c)) continue;
        const i64 hp_delta = sim_rules::ComputeTurnRegenHpDelta(sim_rules::TurnRegenInput{
            .is_player = c.IsPlayer(),
            .current_hp = c.hp,
            .max_hp = c.max_hp,
            .party_formation = static_cast<u8>(m_state.formation),
            .is_peco = c.IsPlayer() && c.character_id == kCharacterIdPeco,
            .is_healing_dragon_form = c.IsDragonForm() && c.dragon.form_id == kDragonFormHealingId,
            .has_beast_spear = c.has_beast_spear,
            .has_life_armor = c.has_life_armor,
            .regen_accessory_count = c.regen_accessory_count,
            .status = c.status,
        });
        if (hp_delta == 0) continue;
        ApplyRoundHP(c, std::min(c.max_hp, c.hp - hp_delta));
        ++summary.regen_ticks;
    }
}

void BattleMachine::ApplyDragonUpkeep(RoundEndSummary& summary) {
    for (auto& c : m_state.combatants) {
        if (!c.IsPlayer() || IsActionLocked(m_state, c) || !c.IsDragonForm()) continue;
        if (c.dragon_form_new) {
            c.dragon_form_new = false;
            continue;
        }
        const i64 upkeep = m_rules.EvaluateDragonApUpkeep(c.dragon.initial_ap_cost, c.dragon.form_id);
        if (c.ap < upkeep) {
            RevertDragonForm(c, true);
            ++summary.dragon_reverts;
        } else if (upkeep > 0) {
            c.ap -= upkeep;
            ++summary.dragon_ap_drains;
        }
    }
}

RoundEndSummary BattleMachine::RunRoundEnd() {
    RoundEndSummary summary{.round_completed = m_state.round};
    if (m_state.outcome != BattleOutcome::InProgress) {
        summary.outcome = m_state.outcome;
        return summary;
    }

    if (m_state.ex_turn_mode == ExTurnMode::None && m_state.action_lock == 0u) {
        summary.ex_turn_mode = EvaluateExTurns();
    } else {
        m_state.ex_turn_mode = ExTurnMode::None;
        for (auto& member : m_state.combatants) member.preemptive_turn = false;
    }

    // Recovery consumes the shared RNG in status order, party first for each status.
    TickCountdowns(summary);
    RecoverStatus(CombatantSide::Party, sim_rules::kStatusSleeping, summary.sleep_recoveries);
    RecoverStatus(CombatantSide::Enemy, sim_rules::kStatusSleeping, summary.sleep_recoveries);
    RecoverStatus(CombatantSide::Party, sim_rules::kStatusConfused, summary.confusion_recoveries);
    RecoverStatus(CombatantSide::Enemy, sim_rules::kStatusConfused, summary.confusion_recoveries);
    ApplyPoison(summary);
    ApplyRegeneration(summary);
    ApplyDragonUpkeep(summary);
    ResetRoundTransients();
    ++m_state.round;
    m_state.surprise = 0u;
    CheckBattleOutcome();
    summary.outcome = m_state.outcome;
    return summary;
}

namespace {

void PreparePartyActions(BattleState& state, Span<const BattleAction> actions) {
    // Defend and Examine take effect even if the actor acts late in the round.
    for (const auto& action : actions) {
        auto* member = state.FindCombatant(action.actor_slot);
        if (member == nullptr || !member->IsPlayer() || !member->CanAct()) continue;
        if (action.command == BattleCommandType::Defend) member->defending = true;
        if (action.command == BattleCommandType::Examine) {
            member->examining = true;
            member->examine_target_slot = action.target.slot;
        }
    }
}

} // namespace

std::vector<BattleTurnResult> BattleMachine::RunFullRound(Span<const BattleAction> party_actions) {
    std::vector<BattleTurnResult> results;
    if (m_state.outcome != BattleOutcome::InProgress) return results;

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<RoundStartedEvent>(RoundStartedEvent{
            .round = m_state.round,
            .ex_turn_mode = m_state.ex_turn_mode,
        });
    }

    PreparePartyActions(m_state, party_actions);
    m_state.phase = BattlePhase::TurnSetup;
    (void)BuildTurnOrder(party_actions);
    (void)m_boss_ai.EvaluateRoundReactions(m_state);

    const PartyCommands queued{party_actions};
    results.reserve(m_state.turn_order.size());
    m_state.phase = BattlePhase::ExecutingTurns;
    for (m_state.turn_cursor = 0u; m_state.turn_cursor < m_state.turn_order.size(); ++m_state.turn_cursor) {
        if (m_state.outcome != BattleOutcome::InProgress) break;
        const u32 slot = m_state.turn_order[m_state.turn_cursor];
        if (slot == kCancelledTurn) continue;
        const Combatant* c = m_state.FindCombatant(slot);
        if (c == nullptr || !c->CanAct()) continue;

        if (c->IsPlayer()) {
            if (const auto* chosen = queued.Find(slot)) results.push_back(Execute(*chosen));
        } else {
            results.push_back(ExecuteEnemyTurn(slot));
        }
    }

    if (m_state.outcome == BattleOutcome::InProgress) {
        m_state.phase = BattlePhase::RoundEnd;
        (void)RunRoundEnd();
        if (m_state.outcome == BattleOutcome::InProgress) {
            m_state.phase = BattlePhase::CommandSelect;
        }
    }
    return results;
}

} // namespace bof3::sim_battle
