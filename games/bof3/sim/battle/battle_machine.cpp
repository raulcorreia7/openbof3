#include <bof3/sim/battle/battle_machine.hpp>

#include <algorithm>
#include <array>
#include <format>

namespace bof3::sim_battle {
namespace {

using ::core::literals::operator""_id;

constexpr usize kClassicSkillListLimit = 10u;
constexpr usize kClassicDropListLimit = 15u;
constexpr u8 kDragonFormHealingId = 0x12u;

[[nodiscard]] i64 AddStatClamped(i64 value, i64 delta, const sim_rules::RuleLimits& limits) noexcept {
    i64 next = value + delta;
    if (next < 0) next = 0;
    if (limits.IsClassic()) {
        const i64 cap = limits.max_stat > 0 ? limits.max_stat : 999;
        if (next > cap) next = cap;
    } else if (limits.max_stat > 0 && next > limits.max_stat) {
        next = limits.max_stat;
    }
    return next;
}

[[nodiscard]] i64 AddPercentClamped(i64 value, i64 delta) noexcept {
    return std::clamp<i64>(value + delta, 0, 100);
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

void BattleMachine::DispatchLuauEvent(StrView name, Span<const std::pair<StrView, sim::LuauScalar>> fields) const {
    if (m_luau != nullptr) {
        m_luau->DispatchEvent(StrID{name}, fields);
    }
}

void BattleMachine::RescaleCombatant(Combatant& c) const noexcept {
    const sim_rules::StatRescaleRequest req{
        .is_player = c.IsPlayer(),
        .base = c.base,
        .stat_multipliers = c.stat_multipliers,
        .dragon_form_queued = c.dragon_form_queued,
        .charging = c.charging,
        .selection_bonus = c.selection_bonus,
        .is_dragon_form = c.IsDragonForm(),
        .dragon_form_id = c.dragon.form_id,
        .zero_holy_resist = c.zero_holy_resist,
        .zero_fire_resist = c.zero_fire_resist,
    };
    c.stats = sim_rules::RescaleBattlerStats(req, m_rules.Limits());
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
    const usize max_party = classic ? 3u : config.party.size();
    const usize max_enemies = classic ? 8u : config.enemies.size();

    u32 slot = 0u;
    for (usize i = 0u; i < std::min(config.party.size(), max_party); ++i) {
        Combatant member = std::move(config.party[i]);
        member.side = CombatantSide::Party;
        member.slot = slot++;
        member.active = true;
        member.escaped = false;
        member.base = member.stats;
        member.stat_multipliers.fill(0);
        RefreshLowHpFlag(member);
        m_state.combatants.push_back(std::move(member));
    }

    u32 enemy_slot = classic ? 3u : slot;
    for (usize i = 0u; i < std::min(config.enemies.size(), max_enemies); ++i) {
        Combatant enemy = std::move(config.enemies[i]);
        enemy.side = CombatantSide::Enemy;
        enemy.slot = enemy_slot++;
        enemy.active = true;
        enemy.escaped = false;
        enemy.base = enemy.stats;
        enemy.stat_multipliers.fill(0);
        RefreshLowHpFlag(enemy);
        m_state.combatants.push_back(std::move(enemy));
        ++m_state.initial_enemy_count;
    }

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
    const std::array<std::pair<StrView, sim::LuauScalar>, 3u> fields{{
        {"encounter_id", static_cast<f64>(m_state.encounter_id)},
        {"party_count", static_cast<f64>(m_state.living_party_count)},
        {"enemy_count", static_cast<f64>(m_state.living_enemy_count)},
    }};
    DispatchLuauEvent("battle.start", fields);
}

void BattleMachine::ApplyFormationStats() {
    if (m_state.formation_applied) return;
    m_state.formation_applied = true;

    std::vector<Combatant*> party;
    for (auto& c : m_state.combatants) {
        if (c.IsPlayer() && c.active) party.push_back(&c);
    }
    if (party.empty()) return;

    const auto& limits = m_rules.Limits();
    switch (m_state.formation) {
    case PartyFormation::Attack:
        party[0u]->base.power = AddStatClamped(party[0u]->base.power, party[0u]->base.power >> 1, limits);
        party[0u]->base.defense = AddStatClamped(party[0u]->base.defense, -(party[0u]->base.defense >> 2), limits);
        party[0u]->base.reprisal_chance =
            AddPercentClamped(party[0u]->base.reprisal_chance, party[0u]->base.reprisal_chance);
        break;
    case PartyFormation::Defense:
        for (Combatant* m : party) {
            if (!m->IsBlocked()) {
                m->base.agility = AddStatClamped(m->base.agility, -(m->base.agility >> 2), limits);
            }
        }
        break;
    case PartyFormation::Chain: {
        const i64 leader_agi = party[0u]->base.agility;
        for (Combatant* m : party) {
            if (!m->IsBlocked()) {
                const i64 cur_def = m->base.defense;
                m->base.agility = leader_agi;
                m->base.defense = AddStatClamped(cur_def, -(cur_def >> 1), limits);
            }
        }
        break;
    }
    case PartyFormation::Magic:
        if (party.size() >= 3u) {
            party[2u]->base.intelligence =
                AddStatClamped(party[2u]->base.intelligence, party[2u]->base.intelligence >> 1, limits);
        }
        party[0u]->base.intelligence =
            AddStatClamped(party[0u]->base.intelligence, -(party[0u]->base.intelligence >> 2), limits);
        if (party.size() >= 2u) {
            party[1u]->base.intelligence =
                AddStatClamped(party[1u]->base.intelligence, -(party[1u]->base.intelligence >> 2), limits);
        }
        break;
    case PartyFormation::Normal:
    case PartyFormation::Refuge:
        break;
    }

    for (Combatant* m : party) {
        m->stats = m->base;
    }
}

ExTurnMode BattleMachine::EvaluateExTurns() {
    std::vector<i64> party_agis;
    std::vector<i64> enemy_agis;
    for (const auto& c : m_state.combatants) {
        if (c.IsBlocked()) continue;
        if (c.IsPlayer()) {
            party_agis.push_back(c.stats.agility);
        } else {
            enemy_agis.push_back(c.stats.agility);
        }
    }

    const auto enemy_thresh = sim_rules::ComputeExTurnThresholds(enemy_agis, m_rules.Limits());
    const auto party_thresh = sim_rules::ComputeExTurnThresholds(party_agis, m_rules.Limits());

    bool party_ex = false;
    bool enemy_ex = false;
    std::vector<u32> ex_slots;
    for (auto& c : m_state.combatants) {
        c.preemptive_turn = false;
        if (c.IsBlocked()) continue;
        if (c.IsPlayer()) {
            if (m_rules.EvaluateExTurn(c.stats.agility, enemy_thresh)) {
                c.preemptive_turn = true;
                party_ex = true;
                ex_slots.push_back(c.slot);
            }
        } else {
            if (m_rules.EvaluateExTurn(c.stats.agility, party_thresh)) {
                c.preemptive_turn = true;
                enemy_ex = true;
                ex_slots.push_back(c.slot);
            }
        }
    }

    // Retail Battle_RoundEndStartRound ambush gate: enemy surprise (2) suppresses party EX turns.
    if (m_state.surprise == 2u) {
        party_ex = false;
        for (auto& c : m_state.combatants) {
            if (c.IsPlayer()) c.preemptive_turn = false;
        }
    }

    ExTurnMode mode = ExTurnMode::None;
    if (party_ex && enemy_ex) {
        mode = ExTurnMode::Both;
    } else if (party_ex) {
        mode = ExTurnMode::Party;
    } else if (enemy_ex) {
        mode = ExTurnMode::Enemy;
    }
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

std::vector<u32> BattleMachine::BuildTurnOrder(Span<const BattleAction> queued_party_actions) {
    std::vector<sim_rules::TurnOrderRank> ranks;
    ranks.reserve(m_state.combatants.size());

    for (const auto& c : m_state.combatants) {
        if (c.IsBlocked()) continue;
        sim_rules::TurnSpeedEntry entry{
            .slot = c.slot,
            .is_player = c.IsPlayer(),
            .agility = c.stats.agility,
            .level = c.level,
            .command_type = 0u,
            .ability_type = 0u,
        };
        if (c.IsPlayer()) {
            for (const auto& qa : queued_party_actions) {
                if (qa.actor_slot != c.slot) continue;
                entry.command_type = static_cast<u8>(qa.command);
                if (qa.command == BattleCommandType::Ability) {
                    if (const auto spec = m_spells.ResolveSpec(qa.ability_id); spec.has_value()) {
                        entry.ability_type = static_cast<u8>(spec->ability_type & 0x03u);
                    }
                }
                break;
            }
        }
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

ActionValidation BattleMachine::Query(const BattleAction& action) const noexcept {
    if (m_state.phase == BattlePhase::Uninitialized || m_state.phase == BattlePhase::Finished ||
        m_state.outcome != BattleOutcome::InProgress) {
        return {.allowed = false, .reason = ActionRejectReason::BattleNotActive, .detail = "battle is not active"};
    }
    const Combatant* actor = m_state.FindCombatant(action.actor_slot);
    if (actor == nullptr) {
        return {.allowed = false, .reason = ActionRejectReason::InvalidActorSlot, .detail = "unknown actor slot"};
    }
    if (!actor->CanAct()) {
        return {.allowed = false, .reason = ActionRejectReason::ActorIncapacitated, .detail = "actor cannot act"};
    }
    if (action.command == BattleCommandType::None) {
        return {.allowed = false, .reason = ActionRejectReason::InvalidCommand, .detail = "command is none"};
    }

    // Dragon form restricts Item and Examine commands (mirrors Battle_ReadCommandMenu panel lock).
    if (actor->IsDragonForm() &&
        (action.command == BattleCommandType::Item || action.command == BattleCommandType::Examine)) {
        return {
            .allowed = false,
            .reason = ActionRejectReason::DragonFormRestricted,
            .detail = "item and examine commands are blocked in dragon form",
        };
    }

    if (action.command == BattleCommandType::DragonAccession) {
        if (actor->IsDragonForm()) {
            return {.allowed = false,
                    .reason = ActionRejectReason::AlreadyInDragonForm,
                    .detail = "already in dragon form"};
        }
        if (action.dragon_genes.empty() || action.dragon_genes.size() > 3u) {
            return {.allowed = false,
                    .reason = ActionRejectReason::InvalidDragonGenes,
                    .detail = "need 1 to 3 dragon genes"};
        }
        for (const u8 g : action.dragon_genes) {
            if (g >= sim_rules::kDragonGeneCount) {
                return {.allowed = false,
                        .reason = ActionRejectReason::InvalidDragonGenes,
                        .detail = "gene id out of range"};
            }
        }
        const i64 ap_cost = sim_rules::ComputeDragonGeneApCost(action.dragon_genes);
        if (actor->ap < ap_cost) {
            return {.allowed = false,
                    .reason = ActionRejectReason::InsufficientAp,
                    .detail = "not enough AP for accession"};
        }
        return {.allowed = true, .reason = ActionRejectReason::None};
    }

    if (action.command == BattleCommandType::DragonRevert) {
        if (!actor->IsDragonForm()) {
            return {.allowed = false,
                    .reason = ActionRejectReason::NotInDragonForm,
                    .detail = "actor is not in dragon form"};
        }
        return {.allowed = true, .reason = ActionRejectReason::None};
    }

    if (action.command == BattleCommandType::Escape) {
        if (actor->IsPlayer() && m_state.scripted) {
            return {
                .allowed = false,
                .reason = ActionRejectReason::EscapeBlockedInScriptedBattle,
                .detail = "cannot escape scripted boss battle",
            };
        }
        return {.allowed = true, .reason = ActionRejectReason::None};
    }

    if (action.command == BattleCommandType::Defend) {
        return {.allowed = true, .reason = ActionRejectReason::None};
    }

    if (action.command == BattleCommandType::Examine) {
        const Combatant* target = m_state.FindCombatant(action.target.slot);
        if (target == nullptr || target->IsPlayer() || target->IsBlocked()) {
            return {
                .allowed = false, .reason = ActionRejectReason::InvalidTargetSlot, .detail = "invalid examine target"};
        }
        return {.allowed = true, .reason = ActionRejectReason::None};
    }

    if (action.command == BattleCommandType::Ability) {
        if (action.ability_id == kAbilityAccessionId) {
            if (actor->IsDragonForm()) {
                return {.allowed = false,
                        .reason = ActionRejectReason::AlreadyInDragonForm,
                        .detail = "already in dragon form"};
            }
            const i64 ap_cost = sim_rules::ComputeDragonGeneApCost(action.dragon_genes);
            if (action.dragon_genes.empty() || actor->ap < ap_cost) {
                return {
                    .allowed = false, .reason = ActionRejectReason::InsufficientAp, .detail = "invalid genes or AP"};
            }
            return {.allowed = true, .reason = ActionRejectReason::None};
        }
        const auto spec = m_spells.ResolveSpec(action.ability_id);
        if (!spec.has_value()) {
            return {
                .allowed = false, .reason = ActionRejectReason::AbilityNotFound, .detail = "ability spec not found"};
        }
        if ((actor->status & sim_rules::kStatusSilenced) != 0u && spec->silenceable) {
            return {.allowed = false, .reason = ActionRejectReason::Silenced, .detail = "silenced caster"};
        }
        const i64 cost = m_spells.ComputeEffectiveApCost(*spec, *actor);
        if (actor->ap < cost) {
            return {.allowed = false, .reason = ActionRejectReason::InsufficientAp, .detail = "insufficient AP"};
        }
        return {.allowed = true, .reason = ActionRejectReason::None};
    }

    if (action.command == BattleCommandType::Attack && action.target.scope == TargetScope::Single) {
        const Combatant* target = m_state.FindCombatant(action.target.slot);
        if (target == nullptr || !target->active) {
            return {
                .allowed = false, .reason = ActionRejectReason::InvalidTargetSlot, .detail = "invalid attack target"};
        }
    }
    return {.allowed = true, .reason = ActionRejectReason::None};
}

BattleAction BattleMachine::ApplyConfusionOrBerserkRetarget(const BattleAction& action, Combatant& actor) {
    if (!actor.IsPlayer()) return action;
    const bool forced_attack = (actor.status & sim_rules::kStatusConfused) != 0u || actor.charging ||
                               actor.berserk_kaiser || actor.dragon_form_queued;
    if (!forced_attack) return action;

    BattleAction out = action;
    out.command = BattleCommandType::Attack;
    if (m_state.influence_active) {
        const auto* inf = m_state.FindCombatant(m_state.influence_target_slot);
        if (inf != nullptr && !inf->IsBlocked() && m_state.influence_target_slot != actor.slot) {
            out.target = TargetSpec::SingleSlot(m_state.influence_target_slot);
            return out;
        }
    }

    std::vector<u32> allies;
    std::vector<u32> enemies;
    for (const auto& c : m_state.combatants) {
        if (c.IsBlocked()) continue;
        if (c.IsPlayer() && c.slot != actor.slot) allies.push_back(c.slot);
        if (!c.IsPlayer()) enemies.push_back(c.slot);
    }

    if (actor.dragon_form_queued) {
        const u8 charge = std::min<u8>(actor.charge_counter, 5u);
        if (m_state.rng.Mod(20) < charge && !allies.empty()) {
            out.target =
                TargetSpec::SingleSlot(allies[static_cast<usize>(m_state.rng.Mod(static_cast<i32>(allies.size())))]);
        } else if (!enemies.empty()) {
            out.target =
                TargetSpec::SingleSlot(enemies[static_cast<usize>(m_state.rng.Mod(static_cast<i32>(enemies.size())))]);
        }
        return out;
    }

    if ((m_state.rng.Mask(7) >= 3) && !allies.empty()) {
        out.target =
            TargetSpec::SingleSlot(allies[static_cast<usize>(m_state.rng.Mod(static_cast<i32>(allies.size())))]);
    } else if (!enemies.empty()) {
        out.target =
            TargetSpec::SingleSlot(enemies[static_cast<usize>(m_state.rng.Mod(static_cast<i32>(enemies.size())))]);
    }
    return out;
}

TargetHitRecord BattleMachine::ExecutePhysicalStrike(Combatant& attacker, Combatant& target, bool force_critical,
                                                     bool is_reprisal) {
    std::vector<i64> party_defenses;
    for (const auto& c : m_state.combatants) {
        if (c.IsPlayer() && c.active) party_defenses.push_back(c.stats.defense);
    }

    const bool crit =
        force_critical || (!is_reprisal && sim_rules::RollCriticalHit(attacker.stats.critical_chance, m_state.rng));
    const sim_rules::PhysicalDamageRequest req{
        .attacker_is_player = attacker.IsPlayer(),
        .target_is_player = target.IsPlayer(),
        .attacker_power = attacker.stats.power,
        .attacker_level = attacker.level,
        .attacker_accuracy = attacker.stats.accuracy,
        .attacker_status = attacker.status,
        .attacker_power_boost = attacker.power_boost,
        .attacker_focus_counter = attacker.focus_counter,
        .attacker_always_hits = attacker.always_hits,
        .demon_slayer_bonus = attacker.weapon_demon_slayer && target.enemy_family == kEnemyFamilyDemon,
        .dragon_slayer_bonus = attacker.weapon_dragon_slayer && target.enemy_family == kEnemyFamilyDragon,
        .target_defense = target.stats.defense,
        .target_evasion = target.stats.evasion,
        .target_status = target.status,
        .target_defending = target.defending,
        .target_immune = target.immune,
        .target_enemy_evade_flag = !target.IsPlayer() && (target.event_flags & kEnemyFlagEvade) != 0u,
        .target_resistances = target.stats.resistances,
        .party_defenses = party_defenses,
        .element_mask = attacker.weapon_elements,
        .party_formation = static_cast<u8>(m_state.formation),
        .is_critical = crit,
    };
    const auto phys = m_rules.EvaluatePhysicalDamage(req, m_state.rng);

    TargetHitRecord hit{
        .target_slot = target.slot,
        .hp_delta = phys.damage,
        .hit_landed = phys.hit_landed,
        .critical = crit,
        .cured_statuses = phys.cured_statuses,
    };
    if (phys.cured_statuses != 0u) {
        target.status &= static_cast<u16>(~phys.cured_statuses);
    }
    if (phys.hit_landed) {
        target.hp = std::clamp<i64>(target.hp - phys.damage, 0, std::max<i64>(1, target.max_hp));
        if (target.hp == 0) {
            if (target.IsPlayer() && target.IsDragonForm()) {
                RevertDragonForm(target, false);
                target.hp = 1;
                target.status &= static_cast<u16>(~sim_rules::kStatusKo);
            } else if (target.IsPlayer() && target.soul_gem_available) {
                target.soul_gem_available = false;
                target.hp = target.max_hp;
                target.status &= static_cast<u16>(~sim_rules::kStatusKo);
            } else {
                target.status |= sim_rules::kStatusKo;
                hit.defeated = true;
                if (!target.IsPlayer()) {
                    HandleEnemyDefeat(target);
                } else {
                    CancelTurnSlot(target.slot);
                }
            }
        }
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

bool BattleMachine::CanPartyReprisal(u32 defender_slot, u32 attacker_slot, BattleCommandType incoming_cmd,
                                     u32 incoming_ability_id, bool already_reprisal) {
    if (already_reprisal) return false;
    const Combatant* defender = m_state.FindCombatant(defender_slot);
    const Combatant* attacker = m_state.FindCombatant(attacker_slot);
    if (defender == nullptr || attacker == nullptr || !defender->IsPlayer() || attacker->IsPlayer()) return false;
    if (defender->examining) return false;
    constexpr u16 kBlockMask = sim_rules::kStatusParalyzed | sim_rules::kStatusConfused | sim_rules::kStatusSleeping |
                               sim_rules::kStatusEgg | sim_rules::kStatusKo;
    if ((defender->status & kBlockMask) != 0u) return false;
    if (incoming_cmd == BattleCommandType::Ability && incoming_ability_id == kAbilityTimedBlowId) return false;
    if (m_state.action_lock != 0u && !defender->suppression_exempt) return false;
    return sim_rules::RollReprisal(defender->stats.reprisal_chance, defender->forced_reprisal, m_state.rng);
}

bool BattleMachine::CanEnemyReprisal(u32 defender_slot, u32 attacker_slot, BattleCommandType incoming_cmd,
                                     u32 incoming_ability_id, bool already_reprisal) {
    if (already_reprisal) return false;
    const Combatant* defender = m_state.FindCombatant(defender_slot);
    const Combatant* attacker = m_state.FindCombatant(attacker_slot);
    if (defender == nullptr || attacker == nullptr || defender->IsPlayer() || !attacker->IsPlayer()) return false;
    constexpr u16 kBlockMask =
        sim_rules::kStatusParalyzed | sim_rules::kStatusConfused | sim_rules::kStatusSleeping | sim_rules::kStatusKo;
    if ((defender->status & kBlockMask) != 0u) return false;
    if (incoming_cmd == BattleCommandType::Ability && incoming_ability_id == kAbilityTimedBlowId) return false;
    if (m_state.action_lock != 0u && !defender->suppression_exempt) return false;
    if ((defender->event_flags & kEnemyFlagReprisal) == 0u) return false;
    return sim_rules::RollReprisal(defender->stats.reprisal_chance, defender->forced_reprisal, m_state.rng);
}

Opt<u32> BattleMachine::TryLearnSkillFromAction(u32 actor_slot, u32 ability_id, const TargetSpec& target) {
    const auto spec_opt = m_spells.ResolveSpec(ability_id);
    if (!spec_opt.has_value()) return std::nullopt;
    const SpellSpec& spec = *spec_opt;
    const u8 difficulty = static_cast<u8>((static_cast<u32>(spec.ability_type) >> 4u) & 0x07u);
    const bool classic = m_rules.Limits().IsClassic();

    const auto roll_member = [&](const Combatant& m) -> bool {
        if (!m.IsPlayer() || m.IsBlocked() || !m.examining || m.examine_target_slot != actor_slot) return false;
        if (classic && m.learned_skills.size() >= kClassicSkillListLimit) return false;
        if (spec.learnable) {
            if (m_state.HasLearnedAbility(ability_id)) return false;
            const u8 odds =
                m.character_id == kCharacterIdPeco ? kLearnOddsPeco[difficulty] : kLearnOddsStandard[difficulty];
            return m_state.rng.Mod(odds) == 0;
        }
        return m_state.rng.Mod(2) == 0;
    };

    Opt<u32> picked_slot{};
    if (target.scope == TargetScope::Single) {
        if (const Combatant* direct = m_state.FindCombatant(target.slot); direct != nullptr && direct->IsPlayer()) {
            if (roll_member(*direct)) picked_slot = direct->slot;
        }
    }
    if (!picked_slot.has_value()) {
        std::vector<u32> candidates;
        for (const auto& c : m_state.combatants) {
            if (c.IsPlayer() && roll_member(c)) candidates.push_back(c.slot);
        }
        if (!candidates.empty()) {
            picked_slot = candidates[static_cast<usize>(m_state.rng.Mod(static_cast<i32>(candidates.size())))];
        }
    }

    if (!picked_slot.has_value()) return std::nullopt;
    if (!spec.learnable) return std::nullopt;

    if (Combatant* learner = m_state.FindCombatant(*picked_slot); learner != nullptr) {
        if (!std::ranges::contains(learner->learned_skills, ability_id)) {
            learner->learned_skills.push_back(ability_id);
        }
        if (!std::ranges::contains(learner->known_abilities, ability_id)) {
            learner->known_abilities.push_back(ability_id);
        }
        m_state.MarkLearnedAbility(ability_id);
        if (m_event_bus != nullptr) {
            m_event_bus->Trigger<SkillLearnedEvent>(SkillLearnedEvent{
                .learner_slot = learner->slot,
                .source_slot = actor_slot,
                .ability_id = ability_id,
            });
        }
        const std::array<std::pair<StrView, sim::LuauScalar>, 3u> fields{{
            {"learner_slot", static_cast<f64>(learner->slot)},
            {"source_slot", static_cast<f64>(actor_slot)},
            {"ability_id", static_cast<f64>(ability_id)},
        }};
        DispatchLuauEvent("battle.skill_learned", fields);
        return learner->slot;
    }
    return std::nullopt;
}

bool BattleMachine::ExecuteDragonAccession(Combatant& actor, Span<const u8> genes, BattleTurnResult& out) {
    std::vector<u8> ally_ids;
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
    const auto splice = sim_rules::ResolveDragonSplice(req, m_state.rng, m_rules.Limits());
    if (actor.ap < splice.initial_ap_cost) return false;

    actor.ap -= splice.initial_ap_cost;
    out.ap_spent = splice.initial_ap_cost;

    actor.dragon = DragonFormBackup{
        .active = true,
        .form_id = splice.form_id,
        .palette_id = splice.palette_id,
        .initial_ap_cost = splice.initial_ap_cost,
        .per_round_ap_upkeep = m_rules.EvaluateDragonApUpkeep(splice.initial_ap_cost, splice.form_id),
        .saved_max_hp = actor.max_hp,
        .saved_max_ap = actor.max_ap,
        .saved_base = actor.base,
        .saved_abilities = actor.known_abilities,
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
    actor.known_abilities = splice.abilities;
    RescaleCombatant(actor);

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
    const std::array<std::pair<StrView, sim::LuauScalar>, 3u> fields{{
        {"actor_slot", static_cast<f64>(actor.slot)},
        {"form_id", static_cast<f64>(splice.form_id)},
        {"ap_cost", static_cast<f64>(splice.initial_ap_cost)},
    }};
    DispatchLuauEvent("battle.dragon_form", fields);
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
    actor.known_abilities = actor.dragon.saved_abilities;
    actor.dragon = DragonFormBackup{};
    actor.dragon_form_new = false;
    actor.berserk_kaiser = false;
    actor.controlled_kaiser = false;
    RescaleCombatant(actor);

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
    if (m_state.escape_attempts >= 3u) {
        m_state.outcome = BattleOutcome::Escaped;
        m_state.phase = BattlePhase::Finished;
        if (m_event_bus != nullptr) {
            m_event_bus->Trigger<BattleEndedEvent>(BattleEndedEvent{
                .encounter_id = m_state.encounter_id,
                .outcome = m_state.outcome,
                .reward_exp = m_state.reward_exp,
                .reward_zenny = m_state.reward_zenny,
            });
        }
        const std::array<std::pair<StrView, sim::LuauScalar>, 4u> fields{{
            {"encounter_id", static_cast<f64>(m_state.encounter_id)},
            {"outcome", static_cast<f64>(static_cast<u8>(m_state.outcome))},
            {"reward_exp", static_cast<f64>(m_state.reward_exp)},
            {"reward_zenny", static_cast<f64>(m_state.reward_zenny)},
        }};
        DispatchLuauEvent("battle.ended", fields);
        return true;
    }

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
    const bool ok = (chance >= static_cast<u8>(m_state.rng.Mask(0x3F))) || m_state.surprise == 1u;
    if (ok) {
        m_state.outcome = BattleOutcome::Escaped;
        m_state.phase = BattlePhase::Finished;
        if (m_event_bus != nullptr) {
            m_event_bus->Trigger<BattleEndedEvent>(BattleEndedEvent{
                .encounter_id = m_state.encounter_id,
                .outcome = m_state.outcome,
                .reward_exp = m_state.reward_exp,
                .reward_zenny = m_state.reward_zenny,
            });
        }
        const std::array<std::pair<StrView, sim::LuauScalar>, 4u> fields{{
            {"encounter_id", static_cast<f64>(m_state.encounter_id)},
            {"outcome", static_cast<f64>(static_cast<u8>(m_state.outcome))},
            {"reward_exp", static_cast<f64>(m_state.reward_exp)},
            {"reward_zenny", static_cast<f64>(m_state.reward_zenny)},
        }};
        DispatchLuauEvent("battle.ended", fields);
    }
    return ok;
}

void BattleMachine::RollEnemyDrops(Combatant& enemy) {
    const bool classic = m_rules.Limits().IsClassic();
    for (auto& slot : enemy.drops) {
        if (slot.item_id == 0u || slot.rate == 0u) continue;
        const u8 chance = kEnemyDropChances[std::min<usize>(slot.rate, kEnemyDropChances.size() - 1u)];
        if (chance < static_cast<u8>(m_state.rng.Mask(0xFF))) continue;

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
            m_state.turn_order[i] = 0xFFFFFFFFu;
        }
    }
}

void BattleMachine::CheckBattleOutcome() {
    m_state.RefreshLivingCounts();
    if (m_state.outcome != BattleOutcome::InProgress) return;
    if (m_state.living_enemy_count == 0u) {
        m_state.outcome = BattleOutcome::Victory;
        m_state.phase = BattlePhase::Finished;
    } else if (m_state.living_party_count == 0u) {
        m_state.outcome = BattleOutcome::Defeat;
        m_state.phase = BattlePhase::Finished;
    }
    if (m_state.outcome != BattleOutcome::InProgress) {
        if (m_event_bus != nullptr) {
            m_event_bus->Trigger<BattleEndedEvent>(BattleEndedEvent{
                .encounter_id = m_state.encounter_id,
                .outcome = m_state.outcome,
                .reward_exp = m_state.reward_exp,
                .reward_zenny = m_state.reward_zenny,
            });
        }
        const std::array<std::pair<StrView, sim::LuauScalar>, 4u> fields{{
            {"encounter_id", static_cast<f64>(m_state.encounter_id)},
            {"outcome", static_cast<f64>(static_cast<u8>(m_state.outcome))},
            {"reward_exp", static_cast<f64>(m_state.reward_exp)},
            {"reward_zenny", static_cast<f64>(m_state.reward_zenny)},
        }};
        DispatchLuauEvent("battle.ended", fields);
    }
}

BattleTurnResult BattleMachine::Execute(const BattleAction& raw_action) {
    BattleTurnResult res{};
    res.validation = Query(raw_action);
    if (!res.validation.allowed) {
        res.outcome = m_state.outcome;
        return res;
    }

    Combatant* actor = m_state.FindCombatant(raw_action.actor_slot);
    const BattleAction action = ApplyConfusionOrBerserkRetarget(raw_action, *actor);
    res.actor_slot = action.actor_slot;
    res.command = action.command;
    res.executed = true;

    const auto clear_focus_if_needed = [&](u32 used_ability) {
        if (action.command != BattleCommandType::Ability || used_ability != kAbilityFocusId) {
            actor->power_boost = false;
            actor->focus_counter = 0u;
        }
        if (action.command != BattleCommandType::Ability || used_ability != kAbilityMeditationId) {
            actor->meditation = false;
            actor->meditation_counter = 0u;
        }
    };

    switch (action.command) {
    case BattleCommandType::Defend:
        actor->defending = true;
        clear_focus_if_needed(0u);
        break;

    case BattleCommandType::Examine:
        actor->examining = true;
        actor->examine_target_slot = action.target.slot;
        if (Combatant* tgt = m_state.FindCombatant(action.target.slot); tgt != nullptr) {
            tgt->identified = true;
        }
        clear_focus_if_needed(0u);
        break;

    case BattleCommandType::Escape:
        res.escaped = TryExecuteEscape(*actor);
        clear_focus_if_needed(0u);
        if (res.escaped && m_state.outcome == BattleOutcome::Escaped) {
            CheckBattleOutcome();
        }
        break;

    case BattleCommandType::DragonAccession:
        (void)ExecuteDragonAccession(*actor, action.dragon_genes, res);
        clear_focus_if_needed(kAbilityAccessionId);
        break;

    case BattleCommandType::DragonRevert:
        RevertDragonForm(*actor, false);
        res.dragon_reverted = true;
        clear_focus_if_needed(kAbilityRestoreFormId);
        break;

    case BattleCommandType::Attack: {
        Combatant* tgt = m_state.FindCombatant(action.target.slot);
        if (tgt == nullptr || tgt->IsBlocked()) {
            // Retail retargets dead single-attack targets to the first living opposing combatant.
            for (auto& c : m_state.combatants) {
                if (c.IsPlayer() != actor->IsPlayer() && c.IsAlive()) {
                    tgt = &c;
                    break;
                }
            }
        }
        if (tgt != nullptr && tgt->IsAlive()) {
            const TargetHitRecord hit = ExecutePhysicalStrike(*actor, *tgt, action.force_critical, false);
            res.hits.push_back(hit);

            if (!tgt->IsPlayer()) {
                res.reactions_triggered += m_boss_ai.EvaluateHitReactions(m_state, tgt->slot,
                                                                          HitEventContext{
                                                                              .action_type = BattleCommandType::Attack,
                                                                              .attacker_slot = actor->slot,
                                                                              .element_mask = actor->weapon_elements,
                                                                              .hp_change = hit.hp_delta,
                                                                          });
            }

            // Reprisal / Counter check (non-chaining).
            if (tgt->IsAlive() && actor->IsAlive()) {
                const bool do_reprisal =
                    tgt->IsPlayer() ? CanPartyReprisal(tgt->slot, actor->slot, BattleCommandType::Attack, 0u, false)
                                    : CanEnemyReprisal(tgt->slot, actor->slot, BattleCommandType::Attack, 0u, false);
                if (do_reprisal) {
                    const TargetHitRecord counter_hit = ExecutePhysicalStrike(*tgt, *actor, false, true);
                    res.reprisal_triggered = true;
                    res.reprisal_actor_slot = tgt->slot;
                    res.reprisal_damage = counter_hit.hp_delta;
                    if (m_event_bus != nullptr) {
                        m_event_bus->Trigger<ReprisalTriggeredEvent>(ReprisalTriggeredEvent{
                            .defender_slot = tgt->slot,
                            .attacker_slot = actor->slot,
                            .damage = counter_hit.hp_delta,
                        });
                    }
                }
            }
        }
        clear_focus_if_needed(0u);
        break;
    }

    case BattleCommandType::Ability: {
        if (action.ability_id == kAbilityAccessionId) {
            (void)ExecuteDragonAccession(*actor, action.dragon_genes, res);
            clear_focus_if_needed(kAbilityAccessionId);
            break;
        }
        const auto spell_res = m_spells.Execute(m_state, actor->slot, action.ability_id, action.target, true);
        res.resolved_ability_id = spell_res.resolved_ability_id;
        res.ap_spent = spell_res.ap_spent;
        res.hits = spell_res.hits;
        if (spell_res.dragon_reverted) {
            RevertDragonForm(*actor, false);
            res.dragon_reverted = true;
        }

        const auto spec_opt = m_spells.ResolveSpec(res.resolved_ability_id);
        for (const auto& h : res.hits) {
            Combatant* tgt = m_state.FindCombatant(h.target_slot);
            if (tgt == nullptr) continue;
            if (h.defeated && !tgt->IsPlayer()) {
                HandleEnemyDefeat(*tgt);
            } else if (h.defeated && tgt->IsPlayer()) {
                CancelTurnSlot(tgt->slot);
            }
            if (!tgt->IsPlayer()) {
                res.reactions_triggered += m_boss_ai.EvaluateHitReactions(
                    m_state, tgt->slot,
                    HitEventContext{
                        .action_type = BattleCommandType::Ability,
                        .attacker_slot = actor->slot,
                        .ability_id = res.resolved_ability_id,
                        .element_mask = spec_opt.has_value() ? spec_opt->element_mask : u16{0u},
                        .hp_change = h.hp_delta,
                    });
            }
        }

        // Physical-pose single-target abilities can trigger Reprisal (mirrors Battle_PartyDamageEnd /
        // Battle_EnemyDamageEnd).
        if (spec_opt.has_value() && spec_opt->physical_pose && (spec_opt->targeting_flags & kAbilityTargetAll) == 0u &&
            res.hits.size() == 1u) {
            Combatant* tgt = m_state.FindCombatant(res.hits[0u].target_slot);
            if (tgt != nullptr && tgt->IsAlive() && actor->IsAlive()) {
                const bool do_reprisal = tgt->IsPlayer()
                                             ? CanPartyReprisal(tgt->slot, actor->slot, BattleCommandType::Ability,
                                                                res.resolved_ability_id, false)
                                             : CanEnemyReprisal(tgt->slot, actor->slot, BattleCommandType::Ability,
                                                                res.resolved_ability_id, false);
                if (do_reprisal) {
                    const TargetHitRecord counter_hit = ExecutePhysicalStrike(*tgt, *actor, false, true);
                    res.reprisal_triggered = true;
                    res.reprisal_actor_slot = tgt->slot;
                    res.reprisal_damage = counter_hit.hp_delta;
                    if (m_event_bus != nullptr) {
                        m_event_bus->Trigger<ReprisalTriggeredEvent>(ReprisalTriggeredEvent{
                            .defender_slot = tgt->slot,
                            .attacker_slot = actor->slot,
                            .damage = counter_hit.hp_delta,
                        });
                    }
                }
            }
        }

        // Examine & Skill Learning when an enemy executes an ability.
        if (!actor->IsPlayer() && spell_res.succeeded) {
            if (const auto learner = TryLearnSkillFromAction(actor->slot, res.resolved_ability_id, action.target);
                learner.has_value()) {
                res.skill_learned = true;
                res.learner_slot = *learner;
                res.learned_ability_id = res.resolved_ability_id;
            }
        }
        clear_focus_if_needed(res.resolved_ability_id);
        break;
    }

    case BattleCommandType::Item: {
        // Basic headless healing/utility item resolution driven by PrototypeCatalog when available.
        i64 heal_amount = 40;
        if (m_catalog != nullptr) {
            if (const auto* item = m_catalog->Items().Find(std::format("item_{}", action.item_id)); item != nullptr) {
                heal_amount = std::max<i64>(20, item->price * 2);
            }
        }
        if (Combatant* tgt = m_state.FindCombatant(action.target.slot); tgt != nullptr && tgt->IsAlive()) {
            tgt->hp = std::min(tgt->max_hp, tgt->hp + heal_amount);
            RefreshLowHpFlag(*tgt);
            res.hits.push_back(TargetHitRecord{.target_slot = tgt->slot, .hp_delta = -heal_amount, .hit_landed = true});
        }
        clear_focus_if_needed(0u);
        break;
    }

    case BattleCommandType::None:
        break;
    }

    CheckBattleOutcome();
    res.outcome = m_state.outcome;

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<ActionExecutedEvent>(ActionExecutedEvent{
            .actor_slot = res.actor_slot,
            .command = res.command,
            .ability_id = res.resolved_ability_id,
            .hit_count = static_cast<u32>(res.hits.size()),
        });
    }
    return res;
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

RoundEndSummary BattleMachine::RunRoundEnd() {
    RoundEndSummary summary{.round_completed = m_state.round};
    if (m_state.outcome != BattleOutcome::InProgress) {
        summary.outcome = m_state.outcome;
        return summary;
    }

    // 1. Evaluate EX turn flags for the upcoming round before incrementing round counter.
    if (m_state.ex_turn_mode == ExTurnMode::None && m_state.action_lock == 0u) {
        summary.ex_turn_mode = EvaluateExTurns();
    } else {
        m_state.ex_turn_mode = ExTurnMode::None;
        for (auto& c : m_state.combatants) c.preemptive_turn = false;
    }

    // 2. Tick countdowns (charge/berserk, egg, action_lock) matching Battle_TickCountdowns.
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

        // 3. Berserk / Charge 3-turn penalty (Battle_EndRound).
        if (ticked.charge_expired) {
            c.charge_counter = 0u;
            c.charging = false;
            c.hp = 0;
            c.status |= sim_rules::kStatusKo;
            if (!c.IsPlayer()) HandleEnemyDefeat(c);
            ++summary.berserk_penalties;
        }

        // 4. Egg / Ovum 5-turn hatch (Battle_HatchEggMembers).
        if (ticked.egg_hatched) {
            c.status_counter = 0u;
            c.hp = c.max_hp;
            c.ap = c.max_ap;
            c.status &= static_cast<u16>(~0x08FFu);
            ++summary.eggs_hatched;
        }
    }

    if (m_state.action_lock > 0u) {
        --m_state.action_lock;
        if (m_state.action_lock == 0u) {
            for (auto& c : m_state.combatants) {
                if (!c.IsBlocked()) c.suppression_exempt = false;
            }
        }
    }

    // 5. Sleep recovery (party then enemy) and Confusion recovery (party then enemy).
    const auto run_recovery = [&](bool players, u16 status_bit, u32& out_count) {
        for (auto& c : m_state.combatants) {
            if (c.IsPlayer() != players || IsActionLocked(m_state, c) || (c.status & status_bit) == 0u) continue;
            if (sim_rules::RollStatusRecovery(c.recovery_counter, c.stats.resistances[7u], m_state.rng)) {
                c.recovery_counter = 0u;
                c.status &= static_cast<u16>(~status_bit);
                ++out_count;
                if (m_event_bus != nullptr) {
                    m_event_bus->Trigger<StatusTickedEvent>(
                        StatusTickedEvent{.slot = c.slot, .status_mask = status_bit, .recovered = true});
                }
            } else {
                ++c.recovery_counter;
            }
        }
    };
    run_recovery(true, sim_rules::kStatusSleeping, summary.sleep_recoveries);
    run_recovery(false, sim_rules::kStatusSleeping, summary.sleep_recoveries);
    run_recovery(true, sim_rules::kStatusConfused, summary.confusion_recoveries);
    run_recovery(false, sim_rules::kStatusConfused, summary.confusion_recoveries);

    // 6. Poison damage (Battle_ApplyPartyPoison -> Battle_SetPoisonDamage).
    for (auto& c : m_state.combatants) {
        if (IsActionLocked(m_state, c) || (c.status & sim_rules::kStatusPoisoned) == 0u) continue;
        const i64 dmg = sim_rules::ComputePoisonDamage(c.hp);
        c.hp = std::max<i64>(0, c.hp - dmg);
        if (c.hp == 0) {
            c.status |= sim_rules::kStatusKo;
            if (!c.IsPlayer()) HandleEnemyDefeat(c);
        }
        RefreshLowHpFlag(c);
        ++summary.poison_ticks;
        if (m_event_bus != nullptr) {
            m_event_bus->Trigger<StatusTickedEvent>(
                StatusTickedEvent{.slot = c.slot, .status_mask = sim_rules::kStatusPoisoned, .hp_delta = dmg});
        }
    }

    // 7. Turn Regen / Drain (Battle_ApplyTurnDamage).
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
        if (hp_delta != 0) {
            c.hp = std::clamp<i64>(c.hp - hp_delta, 0, c.max_hp);
            if (c.hp == 0) {
                c.status |= sim_rules::kStatusKo;
                if (!c.IsPlayer()) HandleEnemyDefeat(c);
            }
            RefreshLowHpFlag(c);
            ++summary.regen_ticks;
        }
    }

    // 8. Dragon AP upkeep drain & auto-revert (Battle_StepBattlers).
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

    ResetRoundTransients();
    ++m_state.round;
    m_state.surprise = 0u;
    CheckBattleOutcome();
    summary.outcome = m_state.outcome;
    return summary;
}

std::vector<BattleTurnResult> BattleMachine::RunFullRound(Span<const BattleAction> party_actions) {
    std::vector<BattleTurnResult> results;
    if (m_state.outcome != BattleOutcome::InProgress) return results;

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<RoundStartedEvent>(RoundStartedEvent{
            .round = m_state.round,
            .ex_turn_mode = m_state.ex_turn_mode,
        });
    }

    // Pre-mark defending / examining party members so turn order and defense modifiers apply immediately.
    for (const auto& pa : party_actions) {
        if (Combatant* m = m_state.FindCombatant(pa.actor_slot); m != nullptr && m->IsPlayer() && m->CanAct()) {
            if (pa.command == BattleCommandType::Defend) m->defending = true;
            if (pa.command == BattleCommandType::Examine) {
                m->examining = true;
                m->examine_target_slot = pa.target.slot;
            }
        }
    }

    m_state.phase = BattlePhase::TurnSetup;
    (void)BuildTurnOrder(party_actions);
    (void)m_boss_ai.EvaluateRoundReactions(m_state);

    m_state.phase = BattlePhase::ExecutingTurns;
    for (m_state.turn_cursor = 0u; m_state.turn_cursor < m_state.turn_order.size(); ++m_state.turn_cursor) {
        if (m_state.outcome != BattleOutcome::InProgress) break;
        const u32 slot = m_state.turn_order[m_state.turn_cursor];
        if (slot == 0xFFFFFFFFu) continue;
        const Combatant* c = m_state.FindCombatant(slot);
        if (c == nullptr || !c->CanAct()) continue;

        if (c->IsPlayer()) {
            const BattleAction* chosen = nullptr;
            for (const auto& pa : party_actions) {
                if (pa.actor_slot == slot) {
                    chosen = &pa;
                    break;
                }
            }
            if (chosen != nullptr) {
                results.push_back(Execute(*chosen));
            }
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
