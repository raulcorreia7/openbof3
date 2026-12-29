#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/systems/core/events.hpp>

#include "combat_actions_internal.hpp"

#include <algorithm>
#include <utility>

namespace bof3::battle {
namespace {

constexpr i64 kDragonStatTenthsDiv = 10;
constexpr StrView kDragonState = "battle.dragon";

[[nodiscard]] bool CanFuse(const BattleActor& ally) noexcept {
    return ally.combatant.is_ally && ally.vitals.Alive() && !ally.combatant.escaped && !ally.active_dragon.active &&
           !ally.flags.fused_into_dragon;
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
        return std::max<i64>(1, SaturatingAdd(SaturatingMul(base_val / kDragonStatTenthsDiv, clamped_mult),
                                              base_val % kDragonStatTenthsDiv * clamped_mult / kDragonStatTenthsDiv));
    };
    // A splice overrides equipment resistances for this battle only.
    const auto& ranks = caster.affinity.resistance;
    caster.mod_data.SetInt(kDragonState, "hp", caster.vitals.hp);
    caster.mod_data.Set(kDragonState, "resistances", Str(ranks.begin(), ranks.end()));
    caster.dragon_form.genes.clear();
    for (usize i = 0; i < splice.gene_count; ++i) caster.dragon_form.genes.push_back(splice.genes[i]);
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
    caster.vitals.hp = caster.stats.max_hp;
    if (splice.used_party_fusion) {
        for (const BattlerId ally_id : allies) {
            if (ally_id == actor_id) continue;
            if (BattleActor* ally = roster.Find(ally_id); ally != nullptr && CanFuse(*ally)) {
                ally->flags.fused_into_dragon = true;
                ally->mod_data.SetInt(kDragonState, "caster", static_cast<i64>(actor_id.Raw()));
            }
        }
    }
}

void RevertDragonOnActor(BattleRoster& roster, BattlerId actor_id, BattleActor& caster) {
    caster.active_dragon.saved_base.ApplyTo(caster.base);
    if (const auto* saved = std::get_if<Str>(caster.mod_data.Find(kDragonState, "resistances"));
        saved && saved->size() == caster.affinity.resistance.size()) {
        std::ranges::transform(*saved, caster.affinity.resistance.begin(),
                               [](char rank) { return static_cast<u8>(rank); });
    }
    if (const auto* hp = std::get_if<i64>(caster.mod_data.Find(kDragonState, "hp"))) {
        caster.vitals.hp = *hp;
        caster.ailments.mask &= ~u32{kBattleStatusKo};
    }
    caster.mod_data.Erase(kDragonState, "hp");
    caster.mod_data.Erase(kDragonState, "resistances");
    caster.active_dragon = {};
    caster.dragon_form = {};
    caster.dirty_stats = true;
    (void)roster.RecomputeStats(actor_id);
    for (BattleActor& ally : roster.actors.Values()) {
        if (!ally.flags.fused_into_dragon) continue;
        const auto* owner = std::get_if<i64>(ally.mod_data.Find(kDragonState, "caster"));
        if (owner && std::cmp_not_equal(*owner, actor_id.Raw())) continue;
        ally.flags.fused_into_dragon = false;
        ally.mod_data.Erase(kDragonState, "caster");
    }
}

ActionOutcome TryTransformDragon(BattleRoster& roster, BattlerId actor, BattleActor& caster,
                                 Span<const BattlerId> allies, const CombatOptions& opts) {
    ::core::SmallVector<party::GeneId, party::kDragonMaxGenes> genes{};
    for (const auto gene : opts.dragon_genes) {
        if (gene == party::GeneId::Empty) continue;
        if (static_cast<usize>(gene) >= party::kDragonGeneCount || std::ranges::contains(genes, gene)) return {};
        genes.push_back(gene);
    }
    if (genes.empty()) return {};
    ::core::SmallVector<u8, kInlineBattleTeamCapacity> living_others{};
    for (const BattlerId aid : allies) {
        if (aid == actor) continue;
        if (const BattleActor* a = roster.Find(aid);
            a != nullptr && CanFuse(*a) && std::in_range<u8>(a->identity.character_id)) {
            living_others.push_back(static_cast<u8>(a->identity.character_id));
        }
    }
    const auto splice = opts.dragon_catalog->ResolveSplice(genes, living_others);
    if (splice.used_party_fusion && living_others.empty()) return {};
    if (std::cmp_less(caster.vitals.ap, splice.total_ap_cost)) return {};
    caster.vitals.ap = std::max<i64>(0, caster.vitals.ap - static_cast<i64>(splice.total_ap_cost));
    ApplyDragonSpliceToActor(roster, actor, caster, splice, allies);
    return ActionOutcome{.executed = true, .hit = true, .dragon_transformed = true};
}

} // namespace

RoundEnd::DragonUpkeepOrderOutcome CombatResolver::StepDragonUpkeep(BattleRoster& roster, BattlerId actor, i64 ap_regen,
                                                                    const CombatOptions& opts,
                                                                    party::PartyRoster* party_roster) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr || !member->active_dragon.active) return {};
    const bool fix_order = opts.fixes != nullptr && opts.fixes->fix_dragon_upkeep_order;
    const auto res = !member->vitals.Alive()
                         ? RoundEnd::DragonUpkeepOrderOutcome{.dragon_reverted = true, .ap_after = member->vitals.ap}
                         : RoundEnd::StepDragonUpkeepAndRegen(member->vitals.ap, member->stats.max_ap,
                                                              static_cast<i64>(member->active_dragon.ap_per_turn),
                                                              ap_regen, fix_order);
    member->vitals.ap = res.ap_after;
    if (res.dragon_reverted) {
        try {
            RevertDragonOnActor(roster, actor, *member);
            if (party_roster != nullptr && member->source_character.has_value()) {
                if (party::Character* ch = party_roster->Find(*member->source_character)) {
                    (void)party::DragonCatalog::Revert(*ch);
                }
            }
        } catch (...) {
            return res;
        }
    }
    return res;
}

ActionOutcome CombatResolver::ResolveDragon(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                            const CommandChoice& choice, Span<const BattlerId> allies,
                                            Span<const BattlerId> enemies, FormationId formation,
                                            const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                            party::Inventory* inventory, const FieldMap* active_field) {
    BattleActor* caster = roster.Find(actor);
    if (caster == nullptr || !caster->vitals.Alive() || caster->combatant.escaped || caster->flags.fused_into_dragon)
        return {};

    if (choice.action_id == kAbilityRestoreForm) {
        if (!caster->active_dragon.active) return {};
        RevertDragonOnActor(roster, actor, *caster);
        return ActionOutcome{.executed = true, .hit = true, .dragon_reverted = true};
    }

    if (!caster->active_dragon.active) {
        if (!opts.dragon_catalog || (choice.action_id != 0u && choice.action_id != kAbilityAccession)) return {};
        if ((caster->ailments.mask & kBattleStatusSilenced) != 0u) return {.silenced_blocked = true};
        if (opts.party_roster) {
            const auto* member =
                caster->source_character ? opts.party_roster->Find(*caster->source_character) : nullptr;
            if (!member || !member->progression.HasAnySkill(kAbilityAccession)) return {};
        }
        return TryTransformDragon(roster, actor, *caster, allies, opts);
    }
    if (choice.action_id == 0u || choice.action_id == kAbilityAccession) return {};

    return ResolveMagic(roster, content, actor, choice, allies, enemies, formation, opts, rng, bus, inventory,
                        active_field);
}

ActionOutcome CombatResolver::ResolveAction(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                            const CommandChoice& choice, Span<const BattlerId> allies,
                                            Span<const BattlerId> enemies, FormationId formation, u8 escape_attempts,
                                            bool is_scripted, const CombatOptions& opts, sim::DeterministicRng& rng,
                                            party::Inventory* inventory, sim::EventBus* bus) const {
    BattleActor* acting = roster.Find(actor);
    if (acting == nullptr || !acting->vitals.Alive() || acting->combatant.escaped || acting->flags.fused_into_dragon)
        return {};
    if (bus != nullptr) bus->Emit<ActionExecuted>(ActionExecuted{.actor = actor, .action_id = choice.action_id});
    acting->combatant.guarding = choice.kind == ActionKind::Defend;
    acting->combatant.observing = choice.kind == ActionKind::Observe || choice.kind == ActionKind::Examine;
    acting->flags.examining = choice.kind == ActionKind::Examine || choice.kind == ActionKind::Observe;
    acting->flags.examine_target = acting->flags.examining ? choice.target : kInvalidBattlerId;

    CombatOptions effective_opts = opts;
    effective_opts.formulas = &m_formulas;
    if (choice.kind == ActionKind::Dragon && choice.action_id == kAbilityAccession) {
        if (acting->queued_genes.front() != party::GeneId::Empty) effective_opts.dragon_genes = acting->queued_genes;
        acting->queued_genes.fill(party::GeneId::Empty);
    }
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
            .escape = AttemptEscape(roster, allies, enemies, escape_attempts, is_scripted, opts.preemptive,
                                    effective_opts, rng, &m_formulas),
        };
        break;
    case ActionKind::None:
        return {};
    }
    ResetFocusAndMeditation(roster, actor, choice.kind, choice.action_id);
    return res;
}

} // namespace bof3::battle
