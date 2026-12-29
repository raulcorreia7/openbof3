#include <bof3/systems/core/events.hpp>

#include "combat_actions_internal.hpp"

#include <algorithm>
#include <utility>

namespace bof3::battle {
namespace {

constexpr i64 kDragonStatTenthsDiv = 10;
constexpr u16 kMaxDragonApCost = 4096u;

[[nodiscard]] bool IsValidGeneSlot(party::GeneId g) noexcept {
    return g == party::GeneId::Empty || static_cast<usize>(g) < party::kDragonGeneCount;
}

[[nodiscard]] bool AreSelectedGenesValid(Span<const party::GeneId> genes) noexcept {
    if (genes.size() > party::kDragonMaxGenes) return false;
    return std::ranges::all_of(genes, IsValidGeneSlot);
}

[[nodiscard]] bool HasAnySelectedGene(Span<const party::GeneId> genes) noexcept {
    return std::ranges::any_of(genes, [](party::GeneId g) noexcept { return g != party::GeneId::Empty; });
}

void ApplyDragonSpliceToActor(BattleRoster& roster, BattlerId actor_id, BattleActor& caster,
                              const party::DragonSpliceResult& splice, Span<const BattlerId> allies) {
    constexpr usize kStatIdxMaxHp = 0u;
    constexpr usize kStatIdxPower = 1u;
    constexpr usize kStatIdxDefense = 2u;
    constexpr usize kStatIdxAgility = 3u;
    constexpr usize kStatIdxIntelligence = 4u;
    constexpr usize kResistCopyCount = std::min(ElementalAffinity::kElementCount, party::kDragonResistCount);
    static_assert(kStatIdxIntelligence < party::kDragonStatCount);
    static_assert(kResistCopyCount <= ElementalAffinity::kElementCount);
    static_assert(kResistCopyCount <= party::kDragonResistCount);

    const auto scale_stat = [](i64 base_val, i32 mult_tenths) noexcept -> i64 {
        const i64 clamped_mult = std::max<i64>(1, static_cast<i64>(mult_tenths));
        return std::max<i64>(1, (std::max<i64>(1, base_val) * clamped_mult) / kDragonStatTenthsDiv);
    };
    caster.active_dragon.saved_base = party::PartyBaseStats::FromBase(caster.base);
    caster.base.max_hp = scale_stat(caster.base.max_hp, splice.multipliers_tenths[kStatIdxMaxHp]);
    caster.base.power = scale_stat(caster.base.power, splice.multipliers_tenths[kStatIdxPower]);
    caster.base.defense = scale_stat(caster.base.defense, splice.multipliers_tenths[kStatIdxDefense]);
    caster.base.agility = scale_stat(caster.base.agility, splice.multipliers_tenths[kStatIdxAgility]);
    caster.base.intelligence = scale_stat(caster.base.intelligence, splice.multipliers_tenths[kStatIdxIntelligence]);
    for (usize i = 0u; i < kResistCopyCount; ++i) {
        caster.affinity.resistance[i] = splice.resistances[i];
    }
    const u16 upkeep = static_cast<u16>((static_cast<u32>(splice.total_ap_cost) + 1u) / 2u);
    caster.active_dragon.form = splice.form;
    caster.active_dragon.ap_per_turn = upkeep;
    caster.active_dragon.active = true;
    caster.active_dragon.controlled = splice.controlled;
    caster.active_dragon.berserk = splice.berserk;
    caster.dragon_form.form_id = static_cast<u32>(splice.form);
    caster.dragon_form.ap_per_turn = upkeep;
    caster.dragon_form.active = true;
    caster.dirty_stats = true;
    (void)roster.RecomputeStats(actor_id);
    if (splice.used_party_fusion) {
        for (const BattlerId ally_id : allies) {
            if (ally_id == actor_id) continue;
            if (BattleActor* ally = roster.Find(ally_id); ally != nullptr && ally->vitals.Alive()) {
                ally->flags.fused_into_dragon = true;
            }
        }
    }
}

void RevertDragonOnActor(BattleRoster& roster, BattlerId actor_id, BattleActor& caster, Span<const BattlerId> allies) {
    if (!caster.active_dragon.active) return;
    caster.active_dragon.saved_base.ApplyTo(caster.base);
    caster.active_dragon.active = false;
    caster.active_dragon.berserk = false;
    caster.active_dragon.controlled = true;
    caster.active_dragon.ap_per_turn = 0u;
    caster.dragon_form.active = false;
    caster.dirty_stats = true;
    (void)roster.RecomputeStats(actor_id);
    for (const BattlerId ally_id : allies) {
        if (BattleActor* ally = roster.Find(ally_id)) {
            ally->flags.fused_into_dragon = false;
        }
    }
}

ActionOutcome TryTransformDragon(BattleRoster& roster, BattlerId actor, BattleActor& caster,
                                 Span<const BattlerId> allies, const CombatOptions& opts) {
    if (!AreSelectedGenesValid(opts.dragon_genes)) return ActionOutcome{.executed = false};
    ::core::SmallVector<u8, kInlineBattleTeamCapacity> living_others{};
    for (const BattlerId aid : allies) {
        if (aid == actor) continue;
        if (const BattleActor* a = roster.Find(aid); a != nullptr && a->vitals.Alive()) {
            living_others.push_back(static_cast<u8>(a->identity.character_id));
        }
    }
    const auto splice = opts.dragon_catalog->ResolveSplice(opts.dragon_genes, living_others);
    if (splice.total_ap_cost > kMaxDragonApCost || caster.vitals.ap < 0 ||
        std::cmp_less(caster.vitals.ap, splice.total_ap_cost)) {
        return ActionOutcome{.executed = false};
    }
    caster.vitals.ap = std::max<i64>(0, caster.vitals.ap - static_cast<i64>(splice.total_ap_cost));
    ApplyDragonSpliceToActor(roster, actor, caster, splice, allies);
    return ActionOutcome{.executed = true, .hit = true, .dragon_transformed = true};
}

} // namespace

ActionOutcome CombatResolver::ResolveDragon(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                            const CommandChoice& choice, Span<const BattlerId> allies,
                                            Span<const BattlerId> enemies, FormationId formation,
                                            const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                            party::Inventory* inventory, const FieldMap* active_field) {
    BattleActor* caster = roster.Find(actor);
    if (caster == nullptr) return {};

    if (choice.action_id == kAbilityRestoreForm) {
        RevertDragonOnActor(roster, actor, *caster, allies);
        return ActionOutcome{.executed = true, .hit = true, .dragon_reverted = true};
    }

    if (!caster->active_dragon.active && opts.dragon_catalog != nullptr && HasAnySelectedGene(opts.dragon_genes)) {
        return TryTransformDragon(roster, actor, *caster, allies, opts);
    }

    return ResolveMagic(roster, content, actor, choice, allies, enemies, formation, opts, rng, bus, inventory,
                        active_field);
}

ActionOutcome CombatResolver::ResolveAction(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                            const CommandChoice& choice, Span<const BattlerId> allies,
                                            Span<const BattlerId> enemies, FormationId formation, u8 escape_attempts,
                                            bool is_scripted, const CombatOptions& opts, sim::DeterministicRng& rng,
                                            party::Inventory* inventory, sim::EventBus* bus) const {
    BattleActor* acting = roster.Find(actor);
    if (acting == nullptr) return {};
    if (bus != nullptr) bus->Emit<ActionExecuted>(ActionExecuted{.actor = actor, .action_id = choice.action_id});
    acting->combatant.guarding = choice.kind == ActionKind::Defend;
    acting->combatant.observing = choice.kind == ActionKind::Observe || choice.kind == ActionKind::Examine;
    acting->flags.examining = choice.kind == ActionKind::Examine || choice.kind == ActionKind::Observe;
    if (acting->flags.examining) {
        acting->flags.examine_target = choice.target;
    }

    CombatOptions effective_opts = opts;
    if (effective_opts.catalog == nullptr && m_catalog != nullptr) {
        effective_opts.catalog = m_catalog;
    }
    ActionOutcome res{};
    switch (choice.kind) {
    case ActionKind::Attack:
        res = ResolveAttack(roster, actor, choice.target, allies, formation, effective_opts, rng, bus);
        break;
    case ActionKind::Ability:
        res = ResolveMagic(roster, content, actor, choice, allies, enemies, formation, effective_opts, rng, bus,
                           inventory, m_active_field);
        break;
    case ActionKind::Dragon:
        res = ResolveDragon(roster, content, actor, choice, allies, enemies, formation, effective_opts, rng, bus,
                            inventory, m_active_field);
        break;
    case ActionKind::Item:
        res = ResolveItem(roster, content, actor, choice, formation, effective_opts, rng, inventory, bus);
        break;
    case ActionKind::Defend:
    case ActionKind::Observe:
        res = ActionOutcome{.executed = true};
        break;
    case ActionKind::Charge:
        acting->flags.charging = true;
        res = ActionOutcome{.executed = true};
        break;
    case ActionKind::Examine:
        res =
            ActionOutcome{.executed = true, .hit = true, .examine = BuildExamineReport(roster, content, choice.target)};
        break;
    case ActionKind::Escape:
        res = ActionOutcome{
            .executed = true,
            .escape = AttemptEscape(roster, allies, enemies, escape_attempts, is_scripted, false, effective_opts, rng,
                                    &m_formulas),
        };
        break;
    case ActionKind::None:
        return {};
    }
    ResetFocusAndMeditation(roster, actor, choice.kind, choice.action_id);
    return res;
}

} // namespace bof3::battle
