#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/events.hpp>

#include "combat_resolver.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <format>
#include <utility>

namespace bof3::battle {
using namespace ::core::literals;
namespace {

constexpr i64 kMaxRetailInt = 65535;
constexpr u32 kMaxRetailElemPower = 255u;
constexpr i64 kFallbackItemMagnitude = 50;
constexpr u32 kFallbackAbilityPower = 24u;
constexpr u8 kHolyNeutralRank = 5u;
constexpr i64 kPercentFull = 100;
constexpr i32 kPercentRollMax = 99;
constexpr i16 kRetailStatBuffDelta = 10;
constexpr i16 kRetailStatDebuffDelta = -10;
constexpr usize kStatusResistSlot = 6u;
constexpr u32 kAbilityFlagHeal = 1u << 0;
constexpr u32 kAbilityFlagRevive = 1u << 1;
constexpr u32 kAbilityFlagStatus = 1u << 2;
constexpr u32 kCureStatusMask = static_cast<u32>(kBattleStatusParalyzed | kBattleStatusBlind | kBattleStatusSilenced |
                                                 kBattleStatusConfused | kBattleStatusSleeping | kBattleStatusPoisoned);
constexpr u32 kWeaponDeathClaws = 0x1Bu;
constexpr u32 kWeaponHiddenDagger = 0x3Fu;
constexpr u32 kWeaponLifestealer = 0x44u;
constexpr i64 kDragonStatTenthsDiv = 10;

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
        actor->ailments.mask &= ~kCureStatusMask;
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

[[nodiscard]] core::CatalogView ResolveCombatCatalog(const GameContent* content, const CombatOptions& opts) noexcept {
    if (opts.catalog != nullptr) return *opts.catalog;
    if (content != nullptr) return core::CatalogView{*content};
    return {};
}

[[nodiscard]] ::core::Opt<Ability> ResolveCombatAbility(const GameContent* content, const CombatOptions& opts, u32 id) {
    return ResolveCombatCatalog(content, opts).ResolveAbility(id);
}

[[nodiscard]] ::core::Opt<Item> ResolveCombatItem(const GameContent* content, const CombatOptions& opts, u32 id) {
    return ResolveCombatCatalog(content, opts).ResolveItem(id);
}

[[nodiscard]] u32 ComputePartyDefenseAvg(const BattleRoster& roster, Span<const BattlerId> allies, i64 target_defense,
                                         const CombatFormulas& formulas) noexcept {
    i64 total = 0;
    usize count = 0u;
    for (const BattlerId id : allies) {
        const BattleActor* actor = roster.Find(id);
        if (actor == nullptr) continue;
        total += actor->stats.defense;
        ++count;
    }
    if (count == 0u) return static_cast<u32>(std::max<i64>(0, target_defense / 2));
    const i64 value = formulas.party_defense != nullptr ? formulas.party_defense(total, count, target_defense)
                                                        : BattlePartyDefense(total, count, target_defense);
    return static_cast<u32>(std::max<i64>(0, value));
}

[[nodiscard]] ::core::StrID MakeDropStackId(u32 category, u32 item_id) {
    const Str key = std::format("item.{}.{}", category, item_id);
    return ::core::StrID(key);
}

void ApplyHealOrReviveEffect(BattleRoster& roster, BattlerId actor, BattlerId target, i64 magnitude, bool is_revive,
                             const CombatOptions& opts, sim::EventBus* bus, ActionOutcome& out) {
    const bool reverse = CombatResolver::TargetIsUndead(roster, target) && opts.heal_on_undead;
    if (is_revive && !reverse) {
        if (BattleActor* target_actor = roster.Find(target); target_actor != nullptr && !target_actor->vitals.Alive()) {
            const i64 max_hp = target_actor->stats.max_hp > 0 ? target_actor->stats.max_hp : magnitude;
            target_actor->vitals.hp = std::min(max_hp, magnitude);
        }
    }
    bool fainted = false;
    CombatResolver::ApplyDamageAndEvents(roster, actor, target, reverse ? magnitude : -magnitude, false, false, bus,
                                         fainted);
    out.hit = true;
    out.healed = out.healed || !reverse;
    out.undead_reversed = out.undead_reversed || reverse;
    out.fainted = out.fainted || fainted;
    out.total_amount += magnitude;
    ++out.hits_landed;
}

void ResolveOffensiveItemEffect(BattleRoster& roster, BattlerId actor, BattlerId target, i64 magnitude, u16 elems,
                                FormationId formation, const CombatOptions& opts, sim::DeterministicRng& rng,
                                sim::EventBus* bus, ActionOutcome& out) {
    const BattleActor* atk_actor = roster.Find(actor);
    const BattleActor* def_actor = roster.Find(target);
    const i64 caster_int = atk_actor != nullptr ? atk_actor->stats.intelligence : 0;
    const i64 target_int = def_actor != nullptr ? def_actor->stats.intelligence : 0;
    const bool target_is_ally = def_actor != nullptr && def_actor->combatant.is_ally;
    const bool guarding = def_actor != nullptr && def_actor->combatant.guarding;
    const bool immune = def_actor != nullptr && def_actor->flags.damage_immune;
    const ElementalAffinity* aff = def_actor != nullptr ? &def_actor->affinity : nullptr;

    i64 dmg = CombatResolver::RollMagicDamage(magnitude, caster_int, target_int, elems, aff, formation, target_is_ally,
                                              guarding, immune, opts, rng);
    if (dmg > 0 && opts.scaling != nullptr && opts.scaling->IsActive()) {
        sim::scaling::ItemScaleRequest req{};
        req.value = dmg;
        req.kind = sim::scaling::ItemEffectKind::Damage;
        req.user_int = caster_int;
        req.user_pwr = atk_actor != nullptr ? atk_actor->stats.power : 0;
        req.defender_int = target_int;
        req.magic_int_scaling = static_cast<i32>(kPercentFull);
        req.is_party = !target_is_ally;
        req.party_avg_level = opts.party_avg_level;
        dmg = std::max<i64>(1, extras::ScaleBattleItemEffect(*opts.scaling, req));
    }
    bool fainted = false;
    CombatResolver::ApplyDamageAndEvents(roster, actor, target, dmg, false, false, bus, fainted);
    out.hit = true;
    out.healed = dmg < 0;
    out.fainted = fainted;
    out.total_amount = std::abs(dmg);
    out.hits_landed = 1u;
}

[[nodiscard]] ::core::Opt<Enemy> LookupEnemyForSteal(const FieldMap* active_field, const GameContent* content,
                                                     const CombatOptions& opts, u32 enemy_id) {
    const core::CatalogView view = ResolveCombatCatalog(content, opts);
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
    return static_cast<u8>(std::clamp<u32>((raw_rate + kPctRankStep - 1u) / kPctRankStep, 1u, kMaxRetailRank));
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
    const u8 rank = NormalizeStealRateRank(edef->steal.rate);
    if (CombatResolver::RollPilferSuccess(atk.agility, def.agility, rank, rng)) {
        target_actor->flags.stolen = true;
        if (inventory != nullptr) {
            (void)party::AddStack(*inventory, MakeDropStackId(edef->steal.category, edef->steal.id), 1);
        }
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
        req.magic_int_scaling = static_cast<i32>(kPercentFull);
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
    out.total_amount += std::abs(dmg);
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
        mag = std::max<i64>(1, (pwr * (intel + kPercentFull)) / kPercentFull);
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
        hreq.healing_int_scaling = static_cast<i32>(kPercentFull);
        hreq.is_party = def_actor.combatant.is_ally;
        hreq.party_avg_level = opts.party_avg_level;
        mag = std::max<i64>(1, extras::ScaleBattleHealAmount(*opts.scaling, hreq));
    }
    const bool is_revive = (ability.flags & kAbilityFlagRevive) != 0u || IsReviveAbilityId(ability.id);
    ApplyHealOrReviveEffect(roster, actor, target, mag, is_revive, opts, bus, out);
}

void ApplyStatusSpellOnTarget(BattleRoster& roster, BattlerId target, const Ability& ability,
                              const party::ResolvedAttributes& atk, const BattleActor& def_actor,
                              sim::DeterministicRng& rng, ActionOutcome& out) {
    const u8 status_rank = def_actor.affinity.resistance[kStatusResistSlot];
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

void ApplyMagicOnTarget(BattleRoster& roster, BattlerId actor, BattlerId target, const Ability& ability,
                        const party::ResolvedAttributes& atk, FormationId formation, const CombatOptions& opts,
                        sim::DeterministicRng& rng, sim::EventBus* bus, extras::AoeCritPresentationLatch& crit_latch,
                        ActionOutcome& out, party::Inventory* inventory = nullptr,
                        const FieldMap* active_field = nullptr, const GameContent* content = nullptr) {
    BattleActor* def_actor = roster.Find(target);
    if (def_actor == nullptr) return;
    const party::ResolvedAttributes def = def_actor->stats;

    if (TryApplySelfSpecialSkill(roster, actor, target, ability, opts, out)) return;
    if (TryApplyStealSpell(roster, active_field, content, opts, target, ability, atk, def, rng, inventory, out)) return;
    if (TryApplyCureStatusSpell(roster, target, ability, out)) return;
    if (TryApplyStatModifierSpell(roster, target, ability, out)) return;
    if ((ability.flags & (kAbilityFlagHeal | kAbilityFlagRevive)) != 0u || IsHealAbilityId(ability.id)) {
        ApplyHealSpellOnTarget(roster, actor, target, ability, atk, *def_actor, opts, bus, out);
        return;
    }
    if ((ability.flags & kAbilityFlagStatus) != 0u || ability.id == kAbilitySilence ||
        ability.id == kAbilitySilenceSkill || ability.id == kAbilityOvum || ability.id == kAbilityVenom ||
        ability.id == kAbilitySleep || ability.id == kAbilitySleepSkill || ability.id == kAbilitySnooze ||
        ability.id == kAbilityConfuse || ability.id == kAbilityConfuseSkill || ability.id == kAbilityBlind ||
        ability.id == kAbilityParalyzer) {
        ApplyStatusSpellOnTarget(roster, target, ability, atk, *def_actor, rng, out);
        return;
    }
    ApplyMagicDamageScaled(roster, actor, target, ability, atk, def, formation, def_actor->combatant.is_ally,
                           def_actor->combatant.guarding, def_actor->flags.damage_immune, opts, rng, bus, crit_latch,
                           out);
}

struct AttackContext {
    BattlerId actor = kInvalidBattlerId;
    BattlerId target = kInvalidBattlerId;
    party::ResolvedAttributes atk{};
    party::ResolvedAttributes def{};
    Combatant def_comb{};
    CombatFlags atk_flags{};
    CombatFlags def_flags{};
    u32 party_def = 0u;
    u16 target_status = 0u;
    u8 hits = 1u;
    bool charging = false;
    bool guarding = false;
    bool attacker_is_ally = true;
    bool target_is_ally = false;
    bool has_death_touch = false;
};

[[nodiscard]] bool HasDeathTouchWeapon(const BattleActor& actor) noexcept {
    if (actor.flags.death_touch) return true;
    const u32 weapon = actor.equipment.Get(party::EquipSlot::Weapon);
    return weapon == kWeaponDeathClaws || weapon == kWeaponHiddenDagger || weapon == kWeaponLifestealer;
}

[[nodiscard]] bool RollAsymmetricPhysicalHit(const BattleDamage& damage_rules, const AttackContext& ctx,
                                             bool attacker_blind, sim::DeterministicRng& rng) noexcept {
    if (damage_rules.status_blocks_hit(ctx.target_status)) return true;
    if (attacker_blind && rng.RangeU32(0u, 1u) != 0u) return false;
    if (ctx.target_is_ally) {
        const i32 evasion_pct = ::core::ClampTo<i32>(::core::math::RoundI32(ctx.def.evasion), 0, 100);
        return damage_rules.party_hit_lands(
            BattleHitInput{.threshold = evasion_pct, .percent_roll = rng.RangeI32(0, kPercentRollMax)});
    }
    if (ctx.attacker_is_ally && ctx.atk_flags.always_hits) return true;
    if (ctx.def_flags.enemy_event_evade && rng.RangeU32(0u, 1u) != 0u) return false;
    if (!ctx.attacker_is_ally) return true;
    const i32 acc_pct = ::core::ClampTo<i32>(::core::math::RoundI32(ctx.atk.accuracy), 0, 100);
    return damage_rules.enemy_hit_lands(
        BattleHitInput{.threshold = acc_pct, .percent_roll = rng.RangeI32(0, kPercentRollMax)});
}

void ApplyPhysicalHitWakeAndDeathTouch(BattleRoster& roster, const AttackContext& ctx, sim::DeterministicRng& rng,
                                       sim::EventBus* bus, ActionOutcome& out) noexcept {
    BattleActor* target_actor = roster.Find(ctx.target);
    if (target_actor == nullptr) return;
    constexpr u32 kWakeStatusMask = static_cast<u32>(kBattleStatusSleeping | kBattleStatusConfused);
    if ((target_actor->ailments.mask & kWakeStatusMask) != 0u) {
        if ((target_actor->ailments.mask & kBattleStatusSleeping) != 0u) {
            target_actor->ailments.turns[static_cast<usize>(std::countr_zero(u32{kBattleStatusSleeping}))] = 0u;
        }
        if ((target_actor->ailments.mask & kBattleStatusConfused) != 0u) {
            target_actor->ailments.turns[static_cast<usize>(std::countr_zero(u32{kBattleStatusConfused}))] = 0u;
        }
        target_actor->ailments.mask &= ~kWakeStatusMask;
    }
    if (ctx.has_death_touch && target_actor->vitals.Alive() &&
        target_actor->affinity.resistance[kDeathResistIndex] < kDeathResistImmuneMin &&
        rng.RangeU32(0u, kDeathTouchRollMod - 1u) == 0u) {
        bool dt_fainted = false;
        CombatResolver::ApplyDamageAndEvents(roster, ctx.actor, ctx.target, target_actor->vitals.hp, false, false, bus,
                                             dt_fainted);
        out.death_touch_ko = true;
        out.fainted = out.fainted || dt_fainted;
    }
}

void TryResolveCounter(const CombatResolver& resolver, BattleRoster& roster, const AttackContext& ctx,
                       FormationId formation, const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                       ActionOutcome& out) {
    constexpr u16 kCounterBlockedStatus =
        static_cast<u16>(kBattleStatusSleeping | kBattleStatusParalyzed | BattleSelection::kStatusPetrified |
                         BattleSelection::kStatusEgg | BattleSelection::kStatusKo);
    const BattleActor* def_actor = roster.Find(ctx.target);
    const u16 live_status = static_cast<u16>(def_actor != nullptr ? def_actor->ailments.mask : 0u);
    if (!out.hit || out.fainted || !ctx.def_flags.can_counter || def_actor == nullptr || !def_actor->vitals.Alive() ||
        ((ctx.target_status | live_status) & kCounterBlockedStatus) != 0u) {
        return;
    }
    i32 chance = static_cast<i32>(ctx.def_flags.reprisal_pct);
    if (ctx.target_is_ally && formation == FormationId::Attack && ctx.def_comb.slot == 0u) {
        chance = std::min<i32>(static_cast<i32>(kPercentFull), chance * 2);
    }
    if (!rng.RollPercent(chance, ctx.target_is_ally)) return;
    bool ccrit = false;
    const BattleActor* atk_actor = roster.Find(ctx.actor);
    const u16 atk_status = static_cast<u16>(atk_actor != nullptr ? atk_actor->ailments.mask : 0u);
    const i64 cdmg = resolver.RollPhysicalDamage(ctx.def, ctx.atk, ctx.party_def, atk_status, false, false, formation,
                                                 !ctx.target_is_ally, ctx.def_flags, ctx.atk_flags, opts, rng, ccrit);
    bool afainted = false;
    CombatResolver::ApplyDamageAndEvents(roster, ctx.target, ctx.actor, cdmg, ccrit, false, bus, afainted);
    out.countered = true;
}

bool ConsumeBattleItem(party::Inventory* inventory, const Item* item) {
    if (inventory == nullptr || item == nullptr) return false;
    const ::core::StrID stack_id = MakeDropStackId(item->category, item->id);
    if (party::StackCount(*inventory, stack_id) > 0 && party::RemoveStack(*inventory, stack_id, 1)) return true;
    if (!item->name.empty()) {
        const ::core::StrID name_id(item->name);
        return party::StackCount(*inventory, name_id) > 0 && party::RemoveStack(*inventory, name_id, 1);
    }
    return false;
}

void ApplyHealApItem(BattleRoster& roster, BattlerId target, i64 magnitude, ActionOutcome& out) noexcept {
    if (BattleActor* actor = roster.Find(target)) {
        const i64 max_ap = actor->stats.max_ap > 0 ? actor->stats.max_ap : actor->vitals.ap + magnitude;
        actor->vitals.ap = std::min(max_ap, actor->vitals.ap + magnitude);
    }
    out.hit = true;
    out.healed = true;
    out.total_amount = magnitude;
    out.hits_landed = 1u;
}

AttackContext BuildAttackContext(BattleRoster& roster, BattlerId actor_id, BattlerId target_id, BattleActor& atk_actor,
                                 const BattleActor& def_actor, Span<const BattlerId> allies,
                                 const CombatFormulas& formulas) noexcept {
    AttackContext ctx{
        .actor = actor_id,
        .target = target_id,
        .atk = atk_actor.stats,
        .def = def_actor.stats,
        .def_comb = def_actor.combatant,
        .atk_flags = atk_actor.flags,
        .def_flags = def_actor.flags,
        .party_def = ComputePartyDefenseAvg(roster, allies, def_actor.stats.defense, formulas),
        .target_status = static_cast<u16>(def_actor.ailments.mask),
        .hits = std::max<u8>(1u, atk_actor.flags.combo_hits),
        .charging = atk_actor.flags.charging,
        .guarding = def_actor.combatant.guarding,
        .attacker_is_ally = atk_actor.combatant.is_ally,
        .target_is_ally = def_actor.combatant.is_ally,
        .has_death_touch = HasDeathTouchWeapon(atk_actor),
    };
    atk_actor.flags.charging = false;
    atk_actor.flags.power_boost = false;
    atk_actor.flags.focus_counter = 0u;
    return ctx;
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
    caster.active_dragon.saved_base = party::PartyBaseStats::FromBase(caster.base);
    caster.base.max_hp =
        std::max<i64>(1, (caster.base.max_hp * splice.multipliers_tenths[kStatIdxMaxHp]) / kDragonStatTenthsDiv);
    caster.base.power =
        std::max<i64>(1, (caster.base.power * splice.multipliers_tenths[kStatIdxPower]) / kDragonStatTenthsDiv);
    caster.base.defense =
        std::max<i64>(1, (caster.base.defense * splice.multipliers_tenths[kStatIdxDefense]) / kDragonStatTenthsDiv);
    caster.base.agility =
        std::max<i64>(1, (caster.base.agility * splice.multipliers_tenths[kStatIdxAgility]) / kDragonStatTenthsDiv);
    caster.base.intelligence = std::max<i64>(
        1, (caster.base.intelligence * splice.multipliers_tenths[kStatIdxIntelligence]) / kDragonStatTenthsDiv);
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

} // namespace

ActionOutcome CombatResolver::ResolveAttack(BattleRoster& roster, BattlerId actor, BattlerId target,
                                            Span<const BattlerId> allies, FormationId formation,
                                            const CombatOptions& opts, sim::DeterministicRng& rng,
                                            sim::EventBus* bus) const {
    ActionOutcome out{.executed = true};
    BattleActor* atk_actor = roster.Find(actor);
    if (atk_actor == nullptr) return out;
    if (opts.influence != nullptr) {
        target = ResolveInfluenceTarget(roster, *opts.influence, actor, target, false, false);
    }
    BattleActor* def_actor = roster.Find(target);
    if (def_actor == nullptr) return out;

    const AttackContext ctx = BuildAttackContext(roster, actor, target, *atk_actor, *def_actor, allies, m_formulas);
    const bool attacker_blind = (atk_actor->ailments.mask & kBattleStatusBlind) != 0u;
    for (u8 h = 0u; h < ctx.hits; ++h) {
        if (!RollAsymmetricPhysicalHit(m_formulas.damage, ctx, attacker_blind, rng)) {
            bool fainted = false;
            ApplyDamageAndEvents(roster, actor, target, 0, false, true, bus, fainted);
            continue;
        }
        bool crit = false;
        const i64 dmg =
            RollPhysicalDamage(ctx.atk, ctx.def, ctx.party_def, ctx.target_status, ctx.charging, ctx.guarding,
                               formation, ctx.target_is_ally, ctx.atk_flags, ctx.def_flags, opts, rng, crit);
        bool fainted = false;
        ApplyDamageAndEvents(roster, actor, target, dmg, crit, false, bus, fainted);
        out.hit = true;
        out.critical = out.critical || crit;
        out.fainted = out.fainted || fainted;
        out.total_amount += dmg;
        ++out.hits_landed;
        if (dmg > 0) {
            ApplyPhysicalHitWakeAndDeathTouch(roster, ctx, rng, bus, out);
        }
    }

    TryResolveCounter(*this, roster, ctx, formation, opts, rng, bus, out);
    return out;
}

ActionOutcome CombatResolver::ResolveMagic(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                           const CommandChoice& choice, Span<const BattlerId> allies,
                                           Span<const BattlerId> enemies, FormationId formation,
                                           const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                           party::Inventory* inventory, const FieldMap* active_field) {
    ActionOutcome out{.executed = true};
    BattleActor* caster = roster.Find(actor);
    if (caster == nullptr) return out;
    if ((caster->ailments.mask & kBattleStatusSilenced) != 0u) {
        out.silenced_blocked = true;
        return out;
    }
    Ability ability{};
    if (const auto found = ResolveCombatAbility(content, opts, choice.action_id)) {
        ability = *found;
    } else {
        ability.id = choice.action_id;
        ability.power = kFallbackAbilityPower;
    }
    const auto cost = static_cast<i64>(ability.cost);
    if (caster->vitals.ap < cost) return out;
    caster->vitals.ap -= cost;
    if (bus != nullptr) bus->Emit<SpellCast>(SpellCast{.caster = actor, .spell_id = ability.id});

    party::ResolvedAttributes atk = caster->stats;
    if (caster->flags.meditation && caster->flags.meditation_counter > 0u && ability.id != kAbilityMeditation) {
        atk.intelligence += (atk.intelligence * static_cast<i64>(caster->flags.meditation_counter)) / 2;
        caster->flags.meditation = false;
        caster->flags.meditation_counter = 0u;
    }
    const bool is_ally = caster->combatant.is_ally;
    const bool target_own_side = IsSupportiveAbility(ability);
    const Span<const BattlerId> side_targets = (is_ally == target_own_side) ? allies : enemies;
    BattlerId single_target = choice.target;
    if (!choice.target_all && opts.influence != nullptr) {
        single_target = ResolveInfluenceTarget(roster, *opts.influence, actor, single_target, false, target_own_side);
    }
    const Span<const BattlerId> targets = choice.target_all ? side_targets : Span<const BattlerId>{&single_target, 1u};

    extras::AoeCritPresentationLatch crit_latch{};
    for (const BattlerId target : targets) {
        if (!roster.Contains(target)) continue;
        ApplyMagicOnTarget(roster, actor, target, ability, atk, formation, opts, rng, bus, crit_latch, out, inventory,
                           active_field, content);
    }
    return out;
}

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
        ::core::SmallVector<u8, kInlineBattleTeamCapacity> living_others{};
        for (const BattlerId aid : allies) {
            if (aid == actor) continue;
            if (const BattleActor* a = roster.Find(aid); a != nullptr && a->vitals.Alive()) {
                living_others.push_back(static_cast<u8>(a->identity.character_id));
            }
        }
        const auto splice = opts.dragon_catalog->ResolveSplice(opts.dragon_genes, living_others);
        if (std::cmp_less(caster->vitals.ap, splice.total_ap_cost)) {
            return ActionOutcome{.executed = false};
        }
        caster->vitals.ap -= static_cast<i64>(splice.total_ap_cost);
        ApplyDragonSpliceToActor(roster, actor, *caster, splice, allies);
        return ActionOutcome{.executed = true, .hit = true, .dragon_transformed = true};
    }

    return ResolveMagic(roster, content, actor, choice, allies, enemies, formation, opts, rng, bus, inventory,
                        active_field);
}

ActionOutcome CombatResolver::ResolveItem(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                          const CommandChoice& choice, FormationId formation, const CombatOptions& opts,
                                          sim::DeterministicRng& rng, party::Inventory* inventory, sim::EventBus* bus) {
    ActionOutcome out{.executed = true};
    const BattlerId target = choice.target.Valid() ? choice.target : actor;
    BattleActor* target_actor = roster.Find(target);
    if (target_actor == nullptr) return out;

    const auto resolved_item = ResolveCombatItem(content, opts, choice.action_id);
    const Item* item = resolved_item.has_value() ? &*resolved_item : nullptr;
    if (inventory == nullptr || !ConsumeBattleItem(inventory, item)) {
        return ActionOutcome{.executed = false};
    }
    out.item_consumed = true;

    i64 magnitude =
        (item != nullptr && item->magnitude > 0u) ? static_cast<i64>(item->magnitude) : kFallbackItemMagnitude;
    const ItemEffectKind kind = item != nullptr ? ClassifyBattleItem(*item) : ItemEffectKind::HealHp;

    if (kind == ItemEffectKind::OffensiveDamage) {
        const u16 elems = item != nullptr ? static_cast<u16>(item->elements) : 0u;
        ResolveOffensiveItemEffect(roster, actor, target, magnitude, elems, formation, opts, rng, bus, out);
        return out;
    }
    if (opts.scaling != nullptr && opts.scaling->IsActive() &&
        (kind == ItemEffectKind::HealHp || kind == ItemEffectKind::HealAp || kind == ItemEffectKind::Revive)) {
        const BattleActor* user_actor = roster.Find(actor);
        sim::scaling::ItemScaleRequest req{};
        req.value = magnitude;
        req.kind = kind == ItemEffectKind::HealAp ? sim::scaling::ItemEffectKind::RestoreAp
                                                  : sim::scaling::ItemEffectKind::HealHp;
        req.user_int = user_actor != nullptr ? user_actor->stats.intelligence : 0;
        req.target_hp = target_actor->vitals.hp;
        const i64 max_pool = kind == ItemEffectKind::HealAp ? target_actor->stats.max_ap : target_actor->stats.max_hp;
        req.target_max_pool = max_pool > 0 ? max_pool : magnitude;
        req.healing_int_scaling = static_cast<i32>(kPercentFull);
        req.is_party = target_actor->combatant.is_ally;
        req.party_avg_level = opts.party_avg_level;
        magnitude = std::max<i64>(1, ScaleBattleItemEffect(*opts.scaling, req));
    }
    if (kind == ItemEffectKind::HealAp) {
        ApplyHealApItem(roster, target, magnitude, out);
        return out;
    }
    if (kind == ItemEffectKind::CureStatus) {
        target_actor->ailments.mask &= ~kCureStatusMask;
        out.hit = true;
        out.healed = true;
        out.hits_landed = 1u;
        return out;
    }
    ApplyHealOrReviveEffect(roster, actor, target, magnitude, kind == ItemEffectKind::Revive, opts, bus, out);
    return out;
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

RewardSummary CombatResolver::AwardVictory(BattleRoster& roster, Span<const Enemy> defeated_enemies,
                                           Span<const BattlerId> party_actors, const CombatOptions& opts,
                                           sim::DeterministicRng& rng, party::Inventory* inventory, sim::EventBus* bus,
                                           party::PartyRoster* party_roster) const {
    const BattleRewards& reward_rules = m_formulas.rewards;
    RewardSummary out{};
    for (const Enemy& e : defeated_enemies) {
        out.total_xp = reward_rules.exp_added({out.total_xp, static_cast<i64>(std::max(0, e.xp))});
        out.total_zenny += static_cast<i64>(std::max(0, e.money));
        if (e.drop.id != 0u && e.drop.rate > 0u) {
            const i32 pct = std::clamp<i32>(static_cast<i32>(e.drop.rate), 1, static_cast<i32>(kPercentFull));
            if (rng.RollPercent(pct, true)) out.drops.emplace_back(e.drop.id, e.drop.category);
        }
    }
    if (opts.midas_stone) out.total_zenny += out.total_zenny >> 1;

    std::vector<BattlerId> survivors{};
    survivors.reserve(party_actors.size());
    for (const BattlerId member : party_actors) {
        const BattleActor* actor = roster.Find(member);
        if (actor == nullptr) continue;
        const bool blocked = !actor->vitals.Alive();
        if (reward_rules.exp_recipient({.blocked = blocked, .action_flags = 0u})) survivors.push_back(member);
    }

    out.survivor_count = survivors.size();
    out.xp_per_survivor = DivideExperienceAmongSurvivors(out.total_xp, out.survivor_count);

    for (const BattlerId member : survivors) {
        BattleActor* actor = roster.Find(member);
        if (actor == nullptr) continue;
        actor->experience.total_exp = reward_rules.exp_added({actor->experience.total_exp, out.xp_per_survivor});
        if (party_roster != nullptr && actor->source_character.has_value()) {
            if (party::Character* ch = party_roster->Find(*actor->source_character)) {
                ch->progression.total_exp = reward_rules.exp_added({ch->progression.total_exp, out.xp_per_survivor});
            }
        }
    }
    (void)bus;

    if (inventory != nullptr) {
        inventory->currency += out.total_zenny;
        out.zenny_deposited = true;
        for (const auto& [item_id, category] : out.drops) {
            const ::core::StrID stack_id = MakeDropStackId(category, item_id);
            if (party::AddStack(*inventory, stack_id, 1) > 0) ++out.drops_deposited;
        }
    }
    return out;
}

} // namespace bof3::battle
