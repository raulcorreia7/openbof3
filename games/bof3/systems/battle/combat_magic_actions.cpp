#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>

#include "combat_actions_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>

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

using enum AbilityEffectKind;

bool RetailAim(const Ability& ability) noexcept {
    return (ability.flags & kTargetMask) != 0u ||
           (ability.id != 0u && ability.id < kRetailAbilityCount && (ability.flags & 2u) != 0u);
}

void ApplyStat(BattleRoster& roster, BattlerId target, BattleStatIndex stat, i16 change, ActionOutcome& out) {
    AddStatMultiplierClamped(roster, target, stat, change);
    (void)roster.RecomputeStats(target);
    out.buff_applied = out.hit = true;
    ++out.hits_landed;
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
    const auto effect = AbilityActionFor(ability.id).effect;
    if (effect == Depress) {
        auto* member = roster.Find(target);
        const i64 lost = std::clamp<i64>(dmg, 0, member->vitals.ap);
        member->vitals.ap -= lost;
        out.total_amount = SaturatingAdd(out.total_amount, lost);
        out.hit = true;
        ++out.hits_landed;
        return;
    }
    if (effect == MagicBall) dmg = std::max<i64>(0, dmg - def.defense);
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
        i32 spell_crit_pct = extras::EvaluateUnifiedSpellCritPct(*opts.scaling, atk.intelligence, def.intelligence,
                                                                 phys_crit, !target_is_ally);
        if (opts.rules != nullptr) {
            const std::array<std::pair<StrView, f64>, 2u> crit_params{{
                {"intelligence", static_cast<f64>(atk.intelligence)},
                {"target_intelligence", static_cast<f64>(def.intelligence)},
            }};
            const auto ruled = bof3::core::EvaluateLuauRule(opts.rules, ::core::StrID{"battle.crit"},
                                                            static_cast<f64>(spell_crit_pct), "spell", crit_params);
            spell_crit_pct = ruled.cancelled ? 0 : ::core::ClampTo<i32>(::core::math::RoundI32(ruled.value), 0, 100);
        }
        if (spell_crit_pct > 0 && rng.RollPercent(spell_crit_pct, !target_is_ally)) {
            dmg = extras::ApplySpellCritDamageScaled(*opts.scaling, dmg);
            presented_crit = crit_latch.Consume(true);
            out.critical = out.critical || presented_crit;
        }
    } else if (dmg > 0 && opts.rules != nullptr) {
        const auto ruled = bof3::core::EvaluateLuauRule(opts.rules, ::core::StrID{"battle.crit"}, 0.0, "spell");
        const i32 spell_crit_pct =
            ruled.cancelled ? 0 : ::core::ClampTo<i32>(::core::math::RoundI32(ruled.value), 0, 100);
        if (spell_crit_pct > 0 && rng.RollPercent(spell_crit_pct, !target_is_ally)) {
            dmg = SaturatingAdd(dmg, dmg / 2);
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
    const bool is_revive = CombatResolver::Revives(ability);
    if (is_revive && !reverse) {
        if (def_actor.vitals.Alive()) return;
        roster.Find(target)->ailments.mask &= ~u32{kBattleStatusKo};
        mag = AbilityActionFor(ability.id).effect == Resurrect ? def_actor.stats.max_hp
                                                               : (def_actor.stats.max_hp - 1) / 4 + 1;
    }
    // A fallen target starts at zero HP. Credit the healing amount once.
    internal::ApplyHealOrReviveEffect(roster, actor, target, mag, false, opts, bus, out);
}

void ApplyMagicOnTarget(BattleRoster& roster, BattlerId actor, BattlerId target, const Ability& ability,
                        const party::ResolvedAttributes& atk, FormationId formation, const CombatOptions& opts,
                        sim::DeterministicRng& rng, sim::EventBus* bus, extras::AoeCritPresentationLatch& crit_latch,
                        ActionOutcome& out, party::Inventory* inventory, const FieldMap* active_field,
                        const GameContent* content, Span<const BattlerId> allies) {
    auto* victim = roster.Find(target);
    if (!victim || victim->combatant.escaped || victim->flags.fused_into_dragon) return;
    if (!victim->vitals.Alive() && !CombatResolver::Revives(ability)) return;
    auto& caster = *roster.Find(actor);
    auto& flags = victim->flags;
    const auto& def = victim->stats;
    auto effect = AbilityActionFor(ability.id).effect;
    if (!RetailAim(ability)) {
        if (ability.flags & kAbilityFlagRevive)
            effect = Raise;
        else if (ability.flags & kAbilityFlagHeal)
            effect = Heal;
        else if ((ability.flags & kAbilityFlagStatus) && effect == Magic)
            effect = PoisonMist;
    }
    const auto landed = [&](usize rank) {
        return CombatResolver::RollStatusHit(atk.intelligence, def.intelligence, victim->affinity.resistance[rank],
                                             rng);
    };
    const auto status = [&](u16 mask) {
        const auto rank = (ability.elements & kElementPsionic) ? kRankIndexPsionic : kRankIndexStatus;
        if (landed(rank) && CombatResolver::ApplyStatusWithExclusion(roster, target, mask)) {
            out.status_applied = out.hit = true;
        }
    };
    const auto hp = [&](i64 amount) {
        if (amount > 0 && (flags.damage_immune || flags.boss_immune)) amount = 0;
        bool fainted = false;
        CombatResolver::ApplyDamageAndEvents(roster, actor, target, amount, false, false, bus, fainted);
        out.total_amount = SaturatingAdd(out.total_amount, std::abs(amount));
        out.fainted |= fainted;
        out.healed |= amount < 0;
        out.hit = true;
        ++out.hits_landed;
    };
    const auto restore_ap = [](BattleActor& member, i64 amount) {
        member.vitals.ap = std::min(member.stats.max_ap, SaturatingAdd(member.vitals.ap, amount));
    };
    switch (effect) {
    case Magic:
    case Chill:
    case MagicBall:
    case Depress:
        ApplyMagicDamageScaled(roster, actor, target, ability, atk, def, formation, victim->combatant.is_ally,
                               victim->combatant.guarding, flags.damage_immune, opts, rng, bus, crit_latch, out);
        return;
    case Stomp:
    case Risky:
    case Combo:
    case Strike:
    case MindSword:
    case Half:
    case Multistrike:
    case Blitz:
    case Blind:
    case Poison:
    case Snap:
    case Kick:
    case Charge:
    case AirRaid:
    case Shadowwalk:
    case Aura:
    case Bonebreak:
    case Quarter:
    case Dart:
    case Target:
    case Double:
    case HeadCracker:
    case Paralyzer:
    case Triple:
    case Demonbane:
    case Jump:
    case Backhand: {
        CombatResolver resolver{};
        if (opts.formulas) resolver.SetFormulas(*opts.formulas);
        const auto result = resolver.ResolveAttack(roster, actor, target, allies, formation, opts, rng, bus, &ability);
        out.hit |= result.hit;
        out.fainted |= result.fainted;
        out.critical |= result.critical;
        out.hits_landed += result.hits_landed;
        out.total_amount = SaturatingAdd(out.total_amount, result.total_amount);
        if (!result.hit || result.fainted) return;
        if (effect == Blind) status(kBattleStatusBlind);
        if (effect == Poison) status(kBattleStatusPoisoned);
        if (effect == Dart || effect == HeadCracker) status(kBattleStatusConfused);
        if (effect == Paralyzer) status(kBattleStatusParalyzed);
        if (effect == Snap) ApplyStat(roster, target, BattleStatIndex::Defense, kRetailStatDebuffDelta, out);
        if (effect == AirRaid && landed(kRankIndexStatus)) flags.turn_cancelled = true;
        return;
    }
    case Third:
    case HalfBreath:
    case Full:
    case Whelp:
    case Dragon: {
        constexpr auto kVariance = std::to_array<i64>({85, 90, 95, 100, 105, 110, 115, 120});
        const i64 divisor = (effect == Whelp || effect == Third)         ? 3
                            : (effect == Dragon || effect == HalfBreath) ? 2
                                                                         : 1;
        const i64 defense = effect == Whelp || effect == Dragon ? def.defense : 0;
        constexpr u32 kNatural = kElementFire | kElementFrost | kElementElectric | kElementEarth | kElementWind;
        const i64 pct = ability.elements & kNatural
                            ? ElementDamagePercent(victim->affinity.resistance, static_cast<u16>(ability.elements))
                            : internal::kPercentFull;
        const i64 factor = std::max<i64>(0, pct) * kVariance[rng.Index(kVariance.size())];
        const i64 base = caster.vitals.hp / divisor;
        constexpr i64 kScale = internal::kPercentFull * internal::kPercentFull;
        i64 damage = std::max<i64>(
            0, SaturatingAdd(SaturatingMul(base / kScale, factor), base % kScale * factor / kScale) - defense);
        if (opts.rules != nullptr) {
            const auto dmg_res = bof3::core::EvaluateLuauRule(opts.rules, ::core::StrID{"battle.damage"},
                                                              static_cast<f64>(damage), "breath");
            f64 ruled_val = dmg_res.cancelled ? static_cast<f64>(damage) : dmg_res.value;
            const auto cap_res =
                bof3::core::EvaluateLuauRule(opts.rules, ::core::StrID{"bof3.damage_limit"}, ruled_val, "breath");
            if (!cap_res.cancelled) ruled_val = cap_res.value;
            damage = std::max<i64>(0, static_cast<i64>(std::llround(std::clamp<f64>(
                                          ruled_val, 0.0, static_cast<f64>(std::numeric_limits<i64>::max() / 2)))));
        }
        hp(damage);
        return;
    }
    case Sleep:
        status(kBattleStatusSleeping);
        return;
    case Silence:
        status(kBattleStatusSilenced);
        return;
    case Paralysis:
        status(kBattleStatusParalyzed);
        return;
    case Egg:
        status(kBattleStatusEgg);
        return;
    case Confuse:
    case Howling:
        status(kBattleStatusConfused);
        return;
    case Blindness:
        status(kBattleStatusBlind);
        return;
    case PoisonMist:
        status(kBattleStatusPoisoned);
        return;
    case Venom:
        status(kBattleStatusConfused);
        status(kBattleStatusPoisoned);
        status(kBattleStatusBlind);
        return;
    case Pilfer:
    case Steal:
        (void)TryApplyStealSpell(roster, active_field, content, opts, target, ability, atk, def, rng, inventory, out);
        return;
    case Power:
    case Blunt:
        ApplyStat(roster, target, BattleStatIndex::Power,
                  effect == Power ? kRetailStatBuffDelta : kRetailStatDebuffDelta, out);
        return;
    case Defense:
    case Weaken:
        ApplyStat(roster, target, BattleStatIndex::Defense,
                  effect == Defense ? kRetailStatBuffDelta : kRetailStatDebuffDelta, out);
        return;
    case Agility:
    case Slow:
        ApplyStat(roster, target, BattleStatIndex::Agility,
                  effect == Agility ? kRetailStatBuffDelta : kRetailStatDebuffDelta, out);
        return;
    case Intelligence:
    case Barrier:
        ApplyStat(roster, target, BattleStatIndex::Intelligence, kRetailStatBuffDelta, out);
        return;
    case Ward:
        ApplyStat(roster, target, BattleStatIndex::Reprisal, kRetailStatBuffDelta, out);
        return;
    case Heal:
    case Raise:
    case Resurrect:
    case Cure:
        ApplyHealSpellOnTarget(roster, actor, target, ability, atk, *victim, opts, bus, out);
        if (effect == Cure) victim->ailments.mask &= ~internal::kCureStatusMask;
        return;
    case Remedy:
    case Purify:
        victim->ailments.mask &=
            ~(effect == Purify && RetailAim(ability) ? u32{kBattleStatusPoisoned} : internal::kCureStatusMask);
        out.healed = true;
        break;
    case Transfer:
        restore_ap(*victim, 10);
        break;
    case Rest:
    case Snooze:
        hp(effect == Rest ? -5 : -20);
        restore_ap(*victim, effect == Rest ? 1 : 4);
        if (effect == Snooze) (void)CombatResolver::ApplyStatusWithExclusion(roster, target, kBattleStatusSleeping);
        return;
    case Drain: {
        const i64 amount = flags.damage_immune || flags.boss_immune ? 0 : victim->vitals.hp / 5;
        hp(amount);
        caster.vitals.hp = std::min(caster.stats.max_hp, SaturatingAdd(caster.vitals.hp, amount));
        return;
    }
    case Leech: {
        const i64 amount = victim->vitals.ap / 5;
        victim->vitals.ap -= amount;
        restore_ap(caster, amount);
        break;
    }
    case Tsunami:
        hp(victim->vitals.hp / 2);
        return;
    case Timed: {
        const i64 spent = caster.vitals.hp - 1;
        caster.vitals.hp = 1;
        hp(spent);
        return;
    }
    case Kyrie:
        if (CombatResolver::TargetIsUndead(roster, target)) hp(victim->vitals.hp);
        return;
    case Death:
        if (landed(kRankIndexDeath)) hp(victim->vitals.hp);
        return;
    case Tornado:
        if (rng.RangeU32(0, 1) == 0u) return;
        [[fallthrough]];
    case Disembowel:
    case Sacrifice:
        if (landed(kRankIndexDeath)) hp(victim->vitals.hp - 1);
        return;
    case Focus:
        flags.power_boost = true;
        if (flags.focus_counter < kMaxFocusStacks) ++flags.focus_counter;
        break;
    case Meditation:
        flags.meditation = true;
        if (flags.meditation_counter < kMaxMeditationStacks) ++flags.meditation_counter;
        break;
    case Berserk:
        flags.berserk_charge = true;
        flags.charge_counter = 0u;
        break;
    case LastResort:
        flags.last_resort = true;
        break;
    case Counter:
        flags.reprisal_granted = true;
        break;
    case Accuracy:
        flags.always_hits = true;
        break;
    case Weretiger:
        flags.weretiger_active = true;
        flags.weretiger_turns = 0u;
        victim->dragon_form.weretiger = true;
        break;
    case Sanctuary:
        flags.stat_multipliers.fill(0);
        flags.damage_immune = false;
        flags.always_hits = false;
        flags.last_resort = false;
        flags.berserk_charge = false;
        flags.reprisal_granted = false;
        break;
    case Resist:
        flags.damage_immune = true;
        break;
    case Influence:
        if (opts.influence) *opts.influence = {true, actor, target};
        break;
    case Douse:
    case Gloom:
        if (landed(kRankIndexStatus)) victim->affinity.resistance[effect == Douse ? 0u : kRankIndexHoly] = 0u;
        break;
    case Intimidate:
        if (landed(kRankIndexStatus)) flags.turn_cancelled = true;
        break;
    case Charm:
        if (const auto enemy = LookupEnemyForSteal(active_field, content, opts, victim->combatant.enemy_id)) {
            victim->mod_data.SetInt("battle.enemy", "steal", std::min<i64>(7, i64{enemy->steal.rate} + 2));
            victim->mod_data.SetInt("battle.enemy", "drop", std::min<i64>(7, i64{enemy->drop.rate} + 1));
        }
        break;
    case Monopolize:
        for (auto id : allies)
            if (auto* member = roster.Find(id)) member->flags.exp_excluded = id != target;
        break;
    case Observe:
        caster.flags.examining = true;
        caster.flags.examine_target = target;
        break;
    case Examine:
    case Foretell:
        out.examine = CombatResolver{}.BuildExamineReport(roster, content, target);
        break;
    case Celerity:
        for (auto& member : roster.actors.Values())
            if (&member != &caster) member.flags.turn_cancelled = true;
        break;
    case None:
    case Recall:
    case Shuffle:
    case Accession:
    case Restore:
        return;
    }
    if (effect == Berserk || effect == LastResort || effect == Weretiger || effect == Sanctuary)
        (void)roster.RecomputeStats(target);
    out.hit = out.buff_applied = true;
    ++out.hits_landed;
}

} // namespace

bool CombatResolver::SelfOnly(const Ability& ability) noexcept {
    if (RetailAim(ability)) return (ability.flags & (kTargetAll | kTargetSelect)) == 0u;
    switch (AbilityActionFor(ability.id).effect) {
    case LastResort:
    case Accession:
    case Restore:
    case Rest:
    case Snooze:
    case Meditation:
    case Focus:
    case Berserk:
    case Counter:
    case Weretiger:
    case Accuracy:
    case Resist:
    case Celerity:
        return true;
    default:
        return false;
    }
}

bool CombatResolver::Revives(const Ability& ability) noexcept {
    const auto effect = AbilityActionFor(ability.id).effect;
    return effect == Raise || effect == Resurrect ||
           (!RetailAim(ability) && (ability.flags & kAbilityFlagRevive) != 0u);
}

bool CombatResolver::TargetsOwnSide(const Ability& ability) noexcept {
    if (RetailAim(ability)) return (ability.flags & kTargetOpponent) == 0u;
    if (SelfOnly(ability) || Revives(ability) || (ability.flags & kAbilityFlagHeal)) return true;
    switch (AbilityActionFor(ability.id).effect) {
    case Power:
    case Defense:
    case Agility:
    case Intelligence:
    case Barrier:
    case Ward:
    case Heal:
    case Purify:
    case Remedy:
    case Cure:
    case Transfer:
    case Monopolize:
        return true;
    default:
        return false;
    }
}

bool CombatResolver::Silenced(const Ability& ability) noexcept {
    constexpr u32 kSilenceable = 1u << 2;
    return (ability.ability_flags & kSilenceable) != 0u ||
           (ability.ability_flags == 0u && !RetailAim(ability) && (ability.type & 3u) != 3u);
}

ActionOutcome CombatResolver::ResolveMagic(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                           const CommandChoice& choice, Span<const BattlerId> allies,
                                           Span<const BattlerId> enemies, FormationId formation,
                                           const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                           party::Inventory* inventory, const FieldMap* active_field) {
    ActionOutcome out{.executed = true};
    BattleActor* caster = roster.Find(actor);
    if (!caster || !caster->vitals.Alive() || caster->combatant.escaped || caster->flags.fused_into_dragon) return {};
    Ability ability{};
    if (const auto found = internal::ResolveCombatCatalog(content, opts).ResolveAbility(choice.action_id)) {
        ability = *found;
    } else {
        ability.id = choice.action_id;
        ability.power = kFallbackAbilityPower;
    }
    if ((caster->ailments.mask & kBattleStatusSilenced) != 0u && Silenced(ability)) {
        out.silenced_blocked = true;
        return out;
    }
    const auto cost = static_cast<i64>(ability.cost);
    if (caster->vitals.ap < cost) return {};
    caster->vitals.ap -= cost;
    const auto effect = AbilityActionFor(ability.id).effect;
    if (effect == Recall || effect == Shuffle) {
        constexpr auto recall =
            std::to_array<u32>({118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118,
                                91,  91,  94,  94,  100, 97,  103, 92,  95,  101, 98,  70,  75,  82,  84,  85});
        constexpr auto shuffle =
            std::to_array<u32>({118, 118, 118, 118, 118, 118, 118, 118, 91, 91, 94, 94, 100, 97,  103, 92,
                                95,  101, 98,  102, 106, 93,  96,  70,  71, 75, 82, 84, 85,  107, 108, 55});
        const auto id = (effect == Recall ? recall : shuffle)[rng.Index(recall.size())];
        ability = internal::ResolveCombatCatalog(content, opts).ResolveAbility(id).value_or(Ability{});
        ability.id = id;
    }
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
    const bool target_own_side = TargetsOwnSide(ability);
    const bool self_only = SelfOnly(ability);
    const bool target_all = !self_only && ((choice.target_all && (!aim || (aim & kTargetAll))) ||
                                           (aim & (kTargetAll | kTargetSelect)) == kTargetAll);
    const bool both = target_all && (aim & (kTargetBoth | kTargetSelect)) == kTargetBoth;
    const Span<const BattlerId> side_targets = (is_ally == target_own_side) ? allies : enemies;
    BattlerId single_target = choice.target;
    if (self_only || ((effect == Recall || effect == Shuffle) && target_own_side)) single_target = actor;
    if (!target_all && !self_only && opts.influence != nullptr) {
        single_target = ResolveInfluenceTarget(roster, *opts.influence, actor, single_target, false, target_own_side);
    }
    const Span<const BattlerId> targets = target_all ? side_targets : Span<const BattlerId>{&single_target, 1u};

    extras::AoeCritPresentationLatch crit_latch{};
    const auto apply = [&](Span<const BattlerId> side) {
        for (const BattlerId target : side) {
            ApplyMagicOnTarget(roster, actor, target, ability, atk, formation, opts, rng, bus, crit_latch, out,
                               inventory, active_field, content, allies);
        }
    };
    apply(targets);
    if (both) apply(is_ally == target_own_side ? enemies : allies);
    return out;
}

} // namespace bof3::battle
