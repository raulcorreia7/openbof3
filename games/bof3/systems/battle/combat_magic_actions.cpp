#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>

#include "combat_actions_internal.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace bof3::battle {
namespace {

constexpr i64 kMaxRetailInt = 65535;
constexpr u32 kMaxRetailElemPower = 255u;
constexpr u32 kFallbackAbilityPower = 24u;
constexpr u8 kHolyNeutralRank = 5u;
constexpr i16 kRetailStatBuffDelta = 10;
constexpr i16 kRetailStatDebuffDelta = -10;
constexpr u32 kAbilityFlagHeal = 1u << 0;
constexpr u32 kAbilityFlagRevive = 1u << 1;
constexpr u32 kAbilityFlagStatus = 1u << 2;
constexpr u32 kTargetAll = 1u << 4;
constexpr u32 kTargetOpponent = 1u << 5;
constexpr u32 kTargetSelect = 1u << 6;
constexpr u32 kTargetBoth = 1u << 7;
constexpr u32 kTargetMask = kTargetAll | kTargetOpponent | kTargetSelect | kTargetBoth;

[[nodiscard]] bool IsCureStatusAbilityId(u32 id) noexcept {
    return id == kAbilityPurify || id == kAbilityPurifySkill || id == kAbilityRemedy || id == kAbilityRemedySkill;
}

[[nodiscard]] bool IsBuffAbilityId(u32 id) noexcept {
    switch (id) {
    case kAbilityWarShout:
    case kAbilityFocus:
    case kAbilityBerserk:
    case kAbilityTarget:
    case kAbilityWeretiger:
    case kAbilityProtect:
    case kAbilityShield:
    case kAbilitySpeed:
    case kAbilityMight:
    case kAbilityBarrier:
    case kAbilityMeditation:
    case kAbilityLastResort:
    case kAbilityProtectSkill:
    case kAbilityShieldSkill:
    case kAbilitySpeedSkill:
    case kAbilityMightSkill:
    case kAbilityBarrierSkill:
    case kAbilityCharge:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] bool IsHealAbilityId(u32 id) noexcept {
    switch (id) {
    case kAbilityHeal:
    case kAbilityRejuvenate:
    case kAbilityRestore:
    case kAbilityVitalize:
    case kAbilityVigor:
    case kAbilityRaiseDead:
    case kAbilityResurrect:
    case kAbilityCure:
    case kAbilityHealSkill:
    case kAbilityRejuvenateSkill:
    case kAbilityRestoreSkill:
    case kAbilityVitalizeSkill:
    case kAbilityVigorSkill:
    case kAbilityRaiseDeadSkill:
    case kAbilityResurrectSkill:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] bool IsReviveAbilityId(u32 id) noexcept {
    return id == kAbilityRaiseDead || id == kAbilityResurrect || id == kAbilityRaiseDeadSkill ||
           id == kAbilityResurrectSkill;
}

[[nodiscard]] bool IsSupportiveAbility(const Ability& ability) noexcept {
    if ((ability.flags & (kAbilityFlagHeal | kAbilityFlagRevive)) != 0u) return true;
    return IsHealAbilityId(ability.id) || IsCureStatusAbilityId(ability.id) || IsBuffAbilityId(ability.id);
}

[[nodiscard]] u16 ResolveStatusAilmentBit(const Ability& ability) noexcept {
    switch (ability.id) {
    case kAbilitySleep:
    case kAbilitySleepSkill:
    case kAbilitySnooze:
        return kBattleStatusSleeping;
    case kAbilityConfuse:
    case kAbilityConfuseSkill:
        return kBattleStatusConfused;
    case kAbilityBlind:
        return kBattleStatusBlind;
    case kAbilitySilence:
    case kAbilitySilenceSkill:
        return kBattleStatusSilenced;
    case kAbilityParalyzer:
        return kBattleStatusParalyzed;
    case kAbilityOvum:
        return kBattleStatusEgg;
    default:
        return kBattleStatusPoisoned;
    }
}

[[nodiscard]] bool TryApplyCureStatusSpell(BattleRoster& roster, BattlerId target, const Ability& ability,
                                           ActionOutcome& out) noexcept {
    if (!IsCureStatusAbilityId(ability.id)) return false;
    if (BattleActor* actor = roster.Find(target)) {
        actor->ailments.mask &= ~internal::kCureStatusMask;
    }
    out.hit = true;
    out.healed = true;
    ++out.hits_landed;
    return true;
}

[[nodiscard]] bool ResolveStatSpellDelta(u32 ability_id, BattleStatIndex& out_stat, i16& out_delta) noexcept {
    switch (ability_id) {
    case kAbilityMight:
    case kAbilityMightSkill:
    case kAbilityWarShout:
        out_stat = BattleStatIndex::Power;
        out_delta = kRetailStatBuffDelta;
        return true;
    case kAbilityProtect:
    case kAbilityProtectSkill:
    case kAbilityShield:
    case kAbilityShieldSkill:
        out_stat = BattleStatIndex::Defense;
        out_delta = kRetailStatBuffDelta;
        return true;
    case kAbilitySpeed:
    case kAbilitySpeedSkill:
        out_stat = BattleStatIndex::Agility;
        out_delta = kRetailStatBuffDelta;
        return true;
    case kAbilityBarrier:
    case kAbilityBarrierSkill:
        out_stat = BattleStatIndex::Intelligence;
        out_delta = kRetailStatBuffDelta;
        return true;
    case kAbilityWeaken:
    case kAbilityWeakenSkill:
        out_stat = BattleStatIndex::Power;
        out_delta = kRetailStatDebuffDelta;
        return true;
    case kAbilityBlunt:
    case kAbilityBluntSkill:
        out_stat = BattleStatIndex::Defense;
        out_delta = kRetailStatDebuffDelta;
        return true;
    case kAbilitySlow:
    case kAbilitySlowSkill:
        out_stat = BattleStatIndex::Agility;
        out_delta = kRetailStatDebuffDelta;
        return true;
    default:
        return false;
    }
}

[[nodiscard]] bool TryApplyStatModifierSpell(BattleRoster& roster, BattlerId target, const Ability& ability,
                                             ActionOutcome& out) {
    if (ability.id == kAbilitySanctuary) {
        if (BattleActor* actor = roster.Find(target)) {
            actor->flags.stat_multipliers.fill(0);
            actor->flags.damage_immune = false;
            actor->flags.always_hits = false;
            actor->dirty_stats = true;
            (void)roster.RecomputeStats(target);
        }
        out.buff_applied = true;
        out.hit = true;
        ++out.hits_landed;
        return true;
    }
    BattleStatIndex stat = BattleStatIndex::Power;
    i16 delta = 0;
    if (!ResolveStatSpellDelta(ability.id, stat, delta)) return false;
    AddStatMultiplierClamped(roster, target, stat, delta);
    (void)roster.ResolveAllDirtyStats();
    out.buff_applied = true;
    out.hit = true;
    ++out.hits_landed;
    return true;
}

[[nodiscard]] bool TryApplySelfSpecialSkill(BattleRoster& roster, BattlerId actor, BattlerId target,
                                            const Ability& ability, const CombatOptions& opts,
                                            ActionOutcome& out) noexcept {
    BattleActor* caster = roster.Find(actor);
    if (caster == nullptr) return false;
    if (ability.id == kAbilityFocus) {
        caster->flags.power_boost = true;
        if (caster->flags.focus_counter < kMaxFocusStacks) ++caster->flags.focus_counter;
    } else if (ability.id == kAbilityMeditation) {
        caster->flags.meditation = true;
        if (caster->flags.meditation_counter < kMaxMeditationStacks) ++caster->flags.meditation_counter;
    } else if (ability.id == kAbilityCharge || ability.id == kAbilityBerserk) {
        caster->flags.berserk_charge = true;
        caster->flags.charge_counter = 0u;
        caster->dirty_stats = true;
        (void)roster.RecomputeStats(actor);
    } else if (ability.id == kAbilityWeretiger) {
        caster->flags.weretiger_active = true;
        caster->flags.weretiger_turns = 0u;
        caster->dragon_form.weretiger = true;
        caster->dirty_stats = true;
        (void)roster.RecomputeStats(actor);
    } else if (ability.id == kAbilityTarget) {
        caster->flags.always_hits = true;
    } else if (ability.id == kAbilityInfluence) {
        if (opts.influence != nullptr) {
            opts.influence->active = true;
            opts.influence->caster = actor;
            opts.influence->target = target;
        }
    } else {
        return false;
    }
    out.buff_applied = true;
    out.hit = true;
    ++out.hits_landed;
    return true;
}

[[nodiscard]] ::core::Opt<Enemy> LookupEnemyForSteal(const FieldMap* active_field, const GameContent* content,
                                                     const CombatOptions& opts, u32 enemy_id) {
    const core::CatalogView view = internal::ResolveCombatCatalog(content, opts);
    if (active_field != nullptr) {
        for (const Enemy& e : active_field->units) {
            if (e.id == enemy_id) return view.OverlayEnemy(e);
        }
    }
    return view.ResolveEnemy(enemy_id);
}

[[nodiscard]] u8 NormalizeStealRateRank(u32 raw_rate) noexcept {
    constexpr u32 kMaxRetailRank = 7u;
    constexpr u32 kPctRankStep = 15u;
    if (raw_rate == 0u) return 0u;
    if (raw_rate <= kMaxRetailRank) return static_cast<u8>(raw_rate);
    return static_cast<u8>(std::clamp<u32>(1u + (raw_rate - 1u) / kPctRankStep, 1u, kMaxRetailRank));
}

[[nodiscard]] bool TryApplyStealSpell(BattleRoster& roster, const FieldMap* active_field, const GameContent* content,
                                      const CombatOptions& opts, BattlerId target, const Ability& ability,
                                      const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
                                      sim::DeterministicRng& rng, party::Inventory* inventory, ActionOutcome& out) {
    if (ability.id != kAbilityPilfer && ability.id != kAbilitySteal) return false;
    BattleActor* target_actor = roster.Find(target);
    if (target_actor == nullptr || target_actor->combatant.is_ally) return true;
    if (target_actor->flags.stolen) return true;
    const auto edef = LookupEnemyForSteal(active_field, content, opts, target_actor->combatant.enemy_id);
    if (!edef.has_value() || edef->steal.id == 0u) return true;
    const auto* adjusted = std::get_if<i64>(target_actor->mod_data.Find("battle.enemy", "steal"));
    const u8 rank = NormalizeStealRateRank(adjusted ? ::core::SaturateCast<u32>(*adjusted) : edef->steal.rate);
    if (CombatResolver::RollPilferSuccess(atk.agility, def.agility, rank, rng)) {
        if (inventory &&
            party::AddStack(*inventory, internal::MakeDropStackId(edef->steal.category, edef->steal.id), 1) == 0)
            return true;
        target_actor->flags.stolen = true;
        out.hit = true;
        out.item_stolen = true;
        ++out.hits_landed;
    }
    return true;
}

void ApplyMagicDamageScaled(BattleRoster& roster, BattlerId actor, BattlerId target, const Ability& ability,
                            const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
                            FormationId formation, bool target_is_ally, bool guarding, bool immune,
                            const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                            extras::AoeCritPresentationLatch& crit_latch, ActionOutcome& out) {
    const BattleActor* def_actor = roster.Find(target);
    const ElementalAffinity* aff = def_actor != nullptr ? &def_actor->affinity : nullptr;
    i64 dmg = CombatResolver::RollMagicDamage(static_cast<i64>(ability.power), atk.intelligence, def.intelligence,
                                              static_cast<u16>(ability.elements), aff, formation, target_is_ally,
                                              guarding, immune, opts, rng);
    bool presented_crit = false;
    if (dmg > 0 && opts.scaling != nullptr && opts.scaling->IsActive()) {
        sim::scaling::AbilityScaleRequest req{};
        req.value = dmg;
        req.category = sim::scaling::AbilityScaleCategory::MagicAttack;
        req.attacker.power = atk.power;
        req.attacker.agility = atk.agility;
        req.attacker.intelligence = atk.intelligence;
        req.defender.defense = def.defense;
        req.defender.agility = def.agility;
        req.defender.intelligence = def.intelligence;
        req.primary_axis = sim::scaling::AbilityStatAxis::Intelligence;
        req.magic_int_scaling = static_cast<i32>(internal::kPercentFull);
        req.enemy_base_level = static_cast<i32>(std::max<i64>(1, atk.level));
        req.enemy_effective_level = req.enemy_base_level;
        req.is_party = !target_is_ally;
        req.party_avg_level = opts.party_avg_level;
        dmg = std::max<i64>(1, extras::ScaleBattleAbilityDamage(*opts.scaling, req));

        const i32 phys_crit =
            extras::EvaluateUnifiedPhysicalCritPct(*opts.scaling, static_cast<i64>(atk.crit_rate), atk.agility,
                                                   def.agility, !target_is_ally, opts.party_avg_level);
        const i32 spell_crit_pct = extras::EvaluateUnifiedSpellCritPct(*opts.scaling, atk.intelligence,
                                                                       def.intelligence, phys_crit, !target_is_ally);
        if (spell_crit_pct > 0 && rng.RollPercent(spell_crit_pct, !target_is_ally)) {
            dmg = extras::ApplySpellCritDamageScaled(*opts.scaling, dmg);
            presented_crit = crit_latch.Consume(true);
            out.critical = out.critical || presented_crit;
        }
    }
    bool fainted = false;
    CombatResolver::ApplyDamageAndEvents(roster, actor, target, dmg, presented_crit, false, bus, fainted);
    out.hit = true;
    out.healed = out.healed || (dmg < 0);
    out.fainted = out.fainted || fainted;
    out.total_amount = SaturatingAdd(out.total_amount, std::abs(dmg));
    ++out.hits_landed;
}

void ApplyHealSpellOnTarget(BattleRoster& roster, BattlerId actor, BattlerId target, const Ability& ability,
                            const party::ResolvedAttributes& atk, const BattleActor& def_actor,
                            const CombatOptions& opts, sim::EventBus* bus, ActionOutcome& out) {
    const bool reverse = CombatResolver::TargetIsUndead(roster, target) && opts.heal_on_undead;
    i64 mag = 1;
    if (!opts.vanilla_caps && (ability.power > kMaxRetailElemPower || atk.intelligence > kMaxRetailInt)) {
        const i64 pwr = std::max<i64>(1, static_cast<i64>(ability.power));
        const i64 intel = std::max<i64>(0, atk.intelligence);
        mag = SaturatingAdd(pwr, SaturatingAdd(SaturatingMul(intel / internal::kPercentFull, pwr),
                                               intel % internal::kPercentFull * pwr / internal::kPercentFull));
    } else {
        const i32 heal_amt = CalculateHealAmount(static_cast<u8>(std::min<u32>(ability.power, kMaxRetailElemPower)),
                                                 static_cast<u16>(std::min<i64>(atk.intelligence, kMaxRetailInt)),
                                                 reverse ? 0u : kHolyNeutralRank);
        mag = std::max<i64>(1, std::abs(heal_amt));
    }
    if (opts.scaling != nullptr && opts.scaling->IsActive()) {
        sim::scaling::HealScaleRequest hreq{};
        hreq.value = mag;
        hreq.caster_int = atk.intelligence;
        hreq.target_hp = def_actor.vitals.hp;
        hreq.target_max_hp = def_actor.stats.max_hp;
        hreq.healing_int_scaling = static_cast<i32>(internal::kPercentFull);
        hreq.is_party = def_actor.combatant.is_ally;
        hreq.party_avg_level = opts.party_avg_level;
        mag = std::max<i64>(1, extras::ScaleBattleHealAmount(*opts.scaling, hreq));
    }
    const bool is_revive = (ability.flags & kAbilityFlagRevive) != 0u || IsReviveAbilityId(ability.id);
    if (is_revive && !reverse) {
        if (def_actor.vitals.Alive()) return;
        roster.Find(target)->ailments.mask &= ~u32{kBattleStatusKo};
    }
    // A fallen target starts at zero HP. Credit the healing amount once.
    internal::ApplyHealOrReviveEffect(roster, actor, target, mag, false, opts, bus, out);
}

void ApplyStatusSpellOnTarget(BattleRoster& roster, BattlerId target, const Ability& ability,
                              const party::ResolvedAttributes& atk, const BattleActor& def_actor,
                              sim::DeterministicRng& rng, ActionOutcome& out) {
    usize index = kRankIndexStatus;
    if ((ability.elements & kElementDeath) != 0u) {
        index = kRankIndexDeath;
    } else if ((ability.elements & kElementPsionic) != 0u) {
        index = kRankIndexPsionic;
    }
    const u8 status_rank = def_actor.affinity.resistance[index];
    if (ability.id == kAbilityVenom) {
        constexpr auto kVenomStatuses =
            std::to_array<u16>({kBattleStatusConfused, kBattleStatusPoisoned, kBattleStatusBlind});
        for (const u16 bit : kVenomStatuses) {
            if (CombatResolver::RollStatusHit(atk.intelligence, def_actor.stats.intelligence, status_rank, rng) &&
                CombatResolver::ApplyStatusWithExclusion(roster, target, bit)) {
                out.status_applied = true;
                out.hit = true;
            }
        }
        return;
    }
    if (CombatResolver::RollStatusHit(atk.intelligence, def_actor.stats.intelligence, status_rank, rng)) {
        const u16 bit = ResolveStatusAilmentBit(ability);
        if (CombatResolver::ApplyStatusWithExclusion(roster, target, bit)) {
            out.status_applied = true;
            out.hit = true;
        }
    }
}

[[nodiscard]] bool IsStatusSpell(const Ability& ability) noexcept {
    return (ability.flags & kAbilityFlagStatus) != 0u || ability.id == kAbilitySilence ||
           ability.id == kAbilitySilenceSkill || ability.id == kAbilityOvum || ability.id == kAbilityVenom ||
           ability.id == kAbilitySleep || ability.id == kAbilitySleepSkill || ability.id == kAbilitySnooze ||
           ability.id == kAbilityConfuse || ability.id == kAbilityConfuseSkill || ability.id == kAbilityBlind ||
           ability.id == kAbilityParalyzer;
}

void ApplyMagicOnTarget(BattleRoster& roster, BattlerId actor, BattlerId target, const Ability& ability,
                        const party::ResolvedAttributes& atk, FormationId formation, const CombatOptions& opts,
                        sim::DeterministicRng& rng, sim::EventBus* bus, extras::AoeCritPresentationLatch& crit_latch,
                        ActionOutcome& out, party::Inventory* inventory, const FieldMap* active_field,
                        const GameContent* content) {
    BattleActor* def_actor = roster.Find(target);
    if (!def_actor || def_actor->combatant.escaped || def_actor->flags.fused_into_dragon) return;
    if (!def_actor->vitals.Alive() && !IsReviveAbilityId(ability.id) && (ability.flags & kAbilityFlagRevive) == 0u)
        return;
    const party::ResolvedAttributes def = def_actor->stats;

    if (TryApplySelfSpecialSkill(roster, actor, target, ability, opts, out)) return;
    if (TryApplyStealSpell(roster, active_field, content, opts, target, ability, atk, def, rng, inventory, out)) return;
    if (TryApplyCureStatusSpell(roster, target, ability, out)) return;
    if (TryApplyStatModifierSpell(roster, target, ability, out)) return;
    if ((ability.flags & (kAbilityFlagHeal | kAbilityFlagRevive)) != 0u || IsHealAbilityId(ability.id)) {
        ApplyHealSpellOnTarget(roster, actor, target, ability, atk, *def_actor, opts, bus, out);
        return;
    }
    if (IsStatusSpell(ability)) {
        ApplyStatusSpellOnTarget(roster, target, ability, atk, *def_actor, rng, out);
        return;
    }
    ApplyMagicDamageScaled(roster, actor, target, ability, atk, def, formation, def_actor->combatant.is_ally,
                           def_actor->combatant.guarding, def_actor->flags.damage_immune, opts, rng, bus, crit_latch,
                           out);
}

} // namespace

ActionOutcome CombatResolver::ResolveMagic(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                           const CommandChoice& choice, Span<const BattlerId> allies,
                                           Span<const BattlerId> enemies, FormationId formation,
                                           const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                           party::Inventory* inventory, const FieldMap* active_field) {
    ActionOutcome out{.executed = true};
    BattleActor* caster = roster.Find(actor);
    if (!caster || !caster->vitals.Alive() || caster->combatant.escaped || caster->flags.fused_into_dragon) return {};
    if ((caster->ailments.mask & kBattleStatusSilenced) != 0u) {
        out.silenced_blocked = true;
        return out;
    }
    Ability ability{};
    if (const auto found = internal::ResolveCombatCatalog(content, opts).ResolveAbility(choice.action_id)) {
        ability = *found;
    } else {
        ability.id = choice.action_id;
        ability.power = kFallbackAbilityPower;
    }
    const auto cost = static_cast<i64>(ability.cost);
    if (caster->vitals.ap < cost) return {};
    caster->vitals.ap -= cost;
    if (bus != nullptr) bus->Emit<SpellCast>(SpellCast{.caster = actor, .spell_id = ability.id});

    party::ResolvedAttributes atk = caster->stats;
    if (caster->flags.meditation && caster->flags.meditation_counter > 0u && ability.id != kAbilityMeditation) {
        const i64 stacks = caster->flags.meditation_counter;
        atk.intelligence = SaturatingAdd(atk.intelligence, SaturatingAdd(SaturatingMul(atk.intelligence / 2, stacks),
                                                                         atk.intelligence % 2 * stacks / 2));
        caster->flags.meditation = false;
        caster->flags.meditation_counter = 0u;
    }
    const bool is_ally = caster->combatant.is_ally;
    // Imported rows use the low bits for availability, authored spells use them for effects.
    const u32 aim = ability.flags & kTargetMask;
    if (aim != 0u) ability.flags &= kTargetMask;
    const bool target_own_side = aim != 0u ? (aim & kTargetOpponent) == 0u : IsSupportiveAbility(ability);
    const bool target_all = choice.target_all || (aim & (kTargetAll | kTargetSelect)) == kTargetAll;
    const bool both = target_all && (aim & (kTargetBoth | kTargetSelect)) == kTargetBoth;
    const Span<const BattlerId> side_targets = (is_ally == target_own_side) ? allies : enemies;
    BattlerId single_target = choice.target;
    if (!target_all && opts.influence != nullptr) {
        single_target = ResolveInfluenceTarget(roster, *opts.influence, actor, single_target, false, target_own_side);
    }
    const Span<const BattlerId> targets = target_all ? side_targets : Span<const BattlerId>{&single_target, 1u};

    extras::AoeCritPresentationLatch crit_latch{};
    const auto apply = [&](Span<const BattlerId> side) {
        for (const BattlerId target : side) {
            ApplyMagicOnTarget(roster, actor, target, ability, atk, formation, opts, rng, bus, crit_latch, out,
                               inventory, active_field, content);
        }
    };
    apply(targets);
    if (both) apply(is_ally == target_own_side ? enemies : allies);
    return out;
}

} // namespace bof3::battle
