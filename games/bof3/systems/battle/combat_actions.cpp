#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>

#include "combat_resolver.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <format>

namespace bof3::battle {
using namespace ::core::literals;
namespace {

constexpr i64 kMaxRetailInt = 65535;
constexpr u32 kMaxRetailElemPower = 255u;
constexpr i64 kFallbackItemMagnitude = 50;
constexpr u32 kFallbackAbilityPower = 24u;
constexpr u8 kHolyNeutralRank = 5u;
constexpr i64 kPercentFull = 100;
constexpr f64 kMinHitPct = 10.0;
constexpr f64 kMaxHitPct = 100.0;
constexpr f64 kBlindAccuracyScale = 0.5;
constexpr f64 kBattleBuffPct = 20.0;
constexpr f64 kBattleDebuffPct = -20.0;
constexpr usize kStatusResistSlot = 6u;
constexpr u32 kAbilityFlagHeal = 1u << 0;
constexpr u32 kAbilityFlagRevive = 1u << 1;
constexpr u32 kAbilityFlagStatus = 1u << 2;
constexpr u32 kCureStatusMask = static_cast<u32>(kBattleStatusParalyzed | kBattleStatusBlind | kBattleStatusConfused |
                                                 kBattleStatusSleeping | kBattleStatusPoisoned);

[[nodiscard]] bool ContainsToken(StrView text, StrView token) noexcept {
    return !text.empty() && text.find(token) != StrView::npos;
}

[[nodiscard]] bool IsSupportiveAbility(const Ability& ability) noexcept {
    if ((ability.flags & (kAbilityFlagHeal | kAbilityFlagRevive)) != 0u) return true;
    const StrView name = ability.name;
    return ContainsToken(name, "Purify") || ContainsToken(name, "Remedy") || ContainsToken(name, "Esuna") ||
           ContainsToken(name, "Might") || ContainsToken(name, "Protect") || ContainsToken(name, "Shield") ||
           ContainsToken(name, "Speed") || ContainsToken(name, "Barrier");
}

[[nodiscard]] u32 ResolveStatusAilmentBit(const Ability& ability) noexcept {
    const StrView name = ability.name;
    if (ContainsToken(name, "Sleep") || ContainsToken(name, "Snooze")) return kBattleStatusSleeping;
    if (ContainsToken(name, "Confus") || ContainsToken(name, "Muddle")) return kBattleStatusConfused;
    if (ContainsToken(name, "Blind") || ContainsToken(name, "Dazzle")) return kBattleStatusBlind;
    if (ContainsToken(name, "Stun") || ContainsToken(name, "Paraly") || ContainsToken(name, "Silence")) {
        return kBattleStatusParalyzed;
    }
    return kBattleStatusPoisoned;
}

[[nodiscard]] bool TryApplyCureStatusSpell(BattleRoster& roster, BattlerId target, const Ability& ability,
                                           ActionOutcome& out) noexcept {
    const StrView name = ability.name;
    if (!ContainsToken(name, "Purify") && !ContainsToken(name, "Remedy") && !ContainsToken(name, "Esuna")) {
        return false;
    }
    if (BattleActor* actor = roster.Find(target)) {
        actor->ailments.mask &= ~kCureStatusMask;
    }
    out.hit = true;
    out.healed = true;
    ++out.hits_landed;
    return true;
}

[[nodiscard]] bool TryApplyStatModifierSpell(BattleRoster& roster, BattlerId target, const Ability& ability,
                                             ActionOutcome& out) {
    const StrView name = ability.name;
    party::StatKind stat = party::StatKind::Power;
    f64 pct = 0.0;
    ::core::StrID source = "bof3.battle_buff"_id;
    if (ContainsToken(name, "Might")) {
        stat = party::StatKind::Power;
        pct = kBattleBuffPct;
    } else if (ContainsToken(name, "Protect") || ContainsToken(name, "Shield")) {
        stat = party::StatKind::Defense;
        pct = kBattleBuffPct;
    } else if (ContainsToken(name, "Speed")) {
        stat = party::StatKind::Agility;
        pct = kBattleBuffPct;
    } else if (ContainsToken(name, "Barrier")) {
        stat = party::StatKind::Intelligence;
        pct = kBattleBuffPct;
    } else if (ContainsToken(name, "Weaken")) {
        stat = party::StatKind::Power;
        pct = kBattleDebuffPct;
        source = "bof3.battle_debuff"_id;
    } else if (ContainsToken(name, "Blunt")) {
        stat = party::StatKind::Defense;
        pct = kBattleDebuffPct;
        source = "bof3.battle_debuff"_id;
    } else if (ContainsToken(name, "Slow")) {
        stat = party::StatKind::Agility;
        pct = kBattleDebuffPct;
        source = "bof3.battle_debuff"_id;
    } else {
        return false;
    }
    AttachModifier(
        roster, target,
        party::StatModifier{.source_id = source, .stat = stat, .op = party::ModifierOp::PercentAdd, .value = pct});
    (void)roster.ResolveAllDirtyStats();
    out.buff_applied = true;
    out.hit = true;
    ++out.hits_landed;
    return true;
}

[[nodiscard]] const Ability* FindAbility(const GameContent* content, u32 id) noexcept {
    if (content == nullptr) return nullptr;
    for (const Ability& a : content->abilities) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

[[nodiscard]] const Item* FindItem(const GameContent* content, u32 id) noexcept {
    if (content == nullptr) return nullptr;
    for (const Item& item : content->items) {
        if (item.id == id) return &item;
    }
    return nullptr;
}

[[nodiscard]] u32 ComputePartyDefenseAvg(const BattleRoster& roster, Span<const BattlerId> allies,
                                         i64 target_defense) noexcept {
    i64 total = 0;
    i64 count = 0;
    for (const BattlerId id : allies) {
        const BattleActor* actor = roster.Find(id);
        if (actor == nullptr) continue;
        total += actor->stats.defense;
        ++count;
    }
    if (count == 0) return static_cast<u32>(std::max<i64>(0, target_defense / 2));
    return static_cast<u32>(std::max<i64>(0, ((total / count) + target_defense) / 2));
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

[[nodiscard]] const Enemy* LookupEnemyForSteal(const FieldMap* active_field, const GameContent* content,
                                               u32 enemy_id) noexcept {
    if (active_field != nullptr) {
        for (const Enemy& e : active_field->units) {
            if (e.id == enemy_id) return &e;
        }
    }
    if (content != nullptr) {
        for (const Enemy& e : content->enemy_catalog) {
            if (e.id == enemy_id) return &e;
        }
    }
    return nullptr;
}

[[nodiscard]] bool TryApplyStealSpell(BattleRoster& roster, const FieldMap* active_field, const GameContent* content,
                                      BattlerId target, const Ability& ability, const party::ResolvedAttributes& atk,
                                      const party::ResolvedAttributes& def, sim::DeterministicRng& rng,
                                      party::Inventory* inventory, ActionOutcome& out) {
    constexpr i32 kMinStealPct = 15;
    if (!ContainsToken(ability.name, "Steal") && !ContainsToken(ability.name, "Pilfer")) return false;
    BattleActor* target_actor = roster.Find(target);
    if (target_actor == nullptr || target_actor->combatant.is_ally) return true;
    if (target_actor->flags.stolen) return true;
    const Enemy* edef = LookupEnemyForSteal(active_field, content, target_actor->combatant.enemy_id);
    if (edef == nullptr || edef->steal.id == 0u) return true;
    const i32 base_rate = edef->steal.rate > 0u ? static_cast<i32>(edef->steal.rate) : kMinStealPct;
    const i32 pct = std::clamp<i32>(base_rate + static_cast<i32>(atk.agility - def.agility), kMinStealPct,
                                    static_cast<i32>(kPercentFull));
    if (rng.RollPercent(pct, true)) {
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

void ApplyMagicOnTarget(BattleRoster& roster, BattlerId actor, BattlerId target, const Ability& ability,
                        const party::ResolvedAttributes& atk, FormationId formation, const CombatOptions& opts,
                        sim::DeterministicRng& rng, sim::EventBus* bus, extras::AoeCritPresentationLatch& crit_latch,
                        ActionOutcome& out, party::Inventory* inventory = nullptr,
                        const FieldMap* active_field = nullptr, const GameContent* content = nullptr) {
    BattleActor* def_actor = roster.Find(target);
    if (def_actor == nullptr) return;
    const party::ResolvedAttributes def = def_actor->stats;
    const bool target_is_ally = def_actor->combatant.is_ally;
    const bool guarding = def_actor->combatant.guarding;
    const bool immune = def_actor->flags.damage_immune;

    if (TryApplyStealSpell(roster, active_field, content, target, ability, atk, def, rng, inventory, out)) return;
    if (TryApplyCureStatusSpell(roster, target, ability, out)) return;
    if (TryApplyStatModifierSpell(roster, target, ability, out)) return;
    if ((ability.flags & (kAbilityFlagHeal | kAbilityFlagRevive)) != 0u) {
        const bool reverse = CombatResolver::TargetIsUndead(roster, target) && opts.heal_on_undead;
        i64 mag = 1;
        if (!opts.vanilla_caps && (ability.power > kMaxRetailElemPower || atk.intelligence > kMaxRetailInt)) {
            const i64 pwr = std::max<i64>(1, static_cast<i64>(ability.power));
            const i64 intel = std::max<i64>(0, atk.intelligence);
            constexpr i64 kHealDivisor = 100;
            mag = std::max<i64>(1, (pwr * (intel + kHealDivisor)) / kHealDivisor);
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
            hreq.target_hp = def_actor->vitals.hp;
            hreq.target_max_hp = def.max_hp;
            hreq.healing_int_scaling = static_cast<i32>(kPercentFull);
            hreq.is_party = target_is_ally;
            hreq.party_avg_level = opts.party_avg_level;
            mag = std::max<i64>(1, extras::ScaleBattleHealAmount(*opts.scaling, hreq));
        }
        ApplyHealOrReviveEffect(roster, actor, target, mag, (ability.flags & kAbilityFlagRevive) != 0u, opts, bus, out);
        return;
    }
    if ((ability.flags & kAbilityFlagStatus) != 0u) {
        const u8 status_rank = def_actor->affinity.resistance[kStatusResistSlot];
        if (CombatResolver::RollStatusHit(atk.intelligence, def.intelligence, status_rank, rng)) {
            const u32 bit = ResolveStatusAilmentBit(ability);
            def_actor->ailments.mask |= bit;
            const auto slot = static_cast<usize>(std::countr_zero(bit));
            if (slot < StatusAilments::kSlotCount) def_actor->ailments.turns[slot] = 0u;
            out.status_applied = true;
            out.hit = true;
        }
        return;
    }
    ApplyMagicDamageScaled(roster, actor, target, ability, atk, def, formation, target_is_ally, guarding, immune, opts,
                           rng, bus, crit_latch, out);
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
    bool target_is_ally = false;
};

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
                                 const BattleActor& def_actor, Span<const BattlerId> allies) noexcept {
    AttackContext ctx{
        .actor = actor_id,
        .target = target_id,
        .atk = atk_actor.stats,
        .def = def_actor.stats,
        .def_comb = def_actor.combatant,
        .atk_flags = atk_actor.flags,
        .def_flags = def_actor.flags,
        .party_def = ComputePartyDefenseAvg(roster, allies, def_actor.stats.defense),
        .target_status = static_cast<u16>(def_actor.ailments.mask),
        .hits = std::max<u8>(1u, atk_actor.flags.combo_hits),
        .charging = atk_actor.flags.charging,
        .guarding = def_actor.combatant.guarding,
        .target_is_ally = def_actor.combatant.is_ally,
    };
    atk_actor.flags.charging = false;
    return ctx;
}

} // namespace

ActionOutcome CombatResolver::ResolveAttack(BattleRoster& roster, BattlerId actor, BattlerId target,
                                            Span<const BattlerId> allies, FormationId formation,
                                            const CombatOptions& opts, sim::DeterministicRng& rng,
                                            sim::EventBus* bus) const {
    ActionOutcome out{.executed = true};
    BattleActor* atk_actor = roster.Find(actor);
    BattleActor* def_actor = roster.Find(target);
    if (atk_actor == nullptr || def_actor == nullptr) return out;

    const AttackContext ctx = BuildAttackContext(roster, actor, target, *atk_actor, *def_actor, allies);
    const bool attacker_blind = (atk_actor->ailments.mask & kBattleStatusBlind) != 0u;
    const f64 eff_accuracy = attacker_blind ? (ctx.atk.accuracy * kBlindAccuracyScale) : ctx.atk.accuracy;
    for (u8 h = 0u; h < ctx.hits; ++h) {
        const bool guaranteed = m_damage_rules.status_blocks_hit(ctx.target_status);
        const i32 hit_pct = ::core::ClampTo<i32>(eff_accuracy - ctx.def.evasion, kMinHitPct, kMaxHitPct);
        if (!guaranteed && !rng.RollPercent(hit_pct, !ctx.target_is_ally)) {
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
        if (dmg > 0) {
            if (BattleActor* target_actor = roster.Find(target);
                target_actor != nullptr && (target_actor->ailments.mask & kBattleStatusSleeping) != 0u) {
                target_actor->ailments.mask &= ~static_cast<u32>(kBattleStatusSleeping);
            }
        }
        out.hit = true;
        out.critical = out.critical || crit;
        out.fainted = out.fainted || fainted;
        out.total_amount += dmg;
        ++out.hits_landed;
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
    Ability ability{};
    if (const Ability* found = FindAbility(content, choice.action_id)) {
        ability = *found;
    } else {
        ability.id = choice.action_id;
        ability.power = kFallbackAbilityPower;
    }
    const auto cost = static_cast<i64>(ability.cost);
    if (caster->vitals.ap < cost) return out;
    caster->vitals.ap -= cost;
    if (bus != nullptr) bus->Emit<SpellCast>(SpellCast{.caster = actor, .spell_id = ability.id});

    const party::ResolvedAttributes atk = caster->stats;
    const bool is_ally = caster->combatant.is_ally;
    const bool target_own_side = IsSupportiveAbility(ability);
    const Span<const BattlerId> side_targets = (is_ally == target_own_side) ? allies : enemies;
    const Span<const BattlerId> targets = choice.target_all ? side_targets : Span<const BattlerId>{&choice.target, 1u};

    extras::AoeCritPresentationLatch crit_latch{};
    for (const BattlerId target : targets) {
        if (!roster.Contains(target)) continue;
        ApplyMagicOnTarget(roster, actor, target, ability, atk, formation, opts, rng, bus, crit_latch, out, inventory,
                           active_field, content);
    }
    return out;
}

ActionOutcome CombatResolver::ResolveItem(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                          const CommandChoice& choice, FormationId formation, const CombatOptions& opts,
                                          sim::DeterministicRng& rng, party::Inventory* inventory, sim::EventBus* bus) {
    ActionOutcome out{.executed = true};
    const BattlerId target = choice.target.Valid() ? choice.target : actor;
    BattleActor* target_actor = roster.Find(target);
    if (target_actor == nullptr) return out;

    const Item* item = FindItem(content, choice.action_id);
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
    acting->combatant.observing = choice.kind == ActionKind::Observe;

    switch (choice.kind) {
    case ActionKind::Attack:
        return ResolveAttack(roster, actor, choice.target, allies, formation, opts, rng, bus);
    case ActionKind::Ability:
    case ActionKind::Dragon:
        return ResolveMagic(roster, content, actor, choice, allies, enemies, formation, opts, rng, bus, inventory,
                            m_active_field);
    case ActionKind::Item:
        return ResolveItem(roster, content, actor, choice, formation, opts, rng, inventory, bus);
    case ActionKind::Defend:
    case ActionKind::Observe:
        return ActionOutcome{.executed = true};
    case ActionKind::Charge:
        acting->flags.charging = true;
        return ActionOutcome{.executed = true};
    case ActionKind::Examine:
        return ActionOutcome{
            .executed = true, .hit = true, .examine = BuildExamineReport(roster, content, choice.target)};
    case ActionKind::Escape:
        return ActionOutcome{
            .executed = true,
            .escape = AttemptEscape(roster, allies, enemies, escape_attempts, is_scripted, false, opts, rng),
        };
    case ActionKind::None:
        return {};
    }
    return {};
}

RewardSummary CombatResolver::AwardVictory(BattleRoster& roster, Span<const Enemy> defeated_enemies,
                                           Span<const BattlerId> party_actors, const CombatOptions& opts,
                                           sim::DeterministicRng& rng, party::Inventory* inventory, sim::EventBus* bus,
                                           party::PartyRoster* party_roster) const {
    RewardSummary out{};
    for (const Enemy& e : defeated_enemies) {
        out.total_xp = m_reward_rules.exp_added({out.total_xp, static_cast<i64>(std::max(0, e.xp))});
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
        if (m_reward_rules.exp_recipient({.blocked = blocked, .action_flags = 0u})) survivors.push_back(member);
    }

    out.survivor_count = survivors.size();
    out.xp_per_survivor = DivideExperienceAmongSurvivors(out.total_xp, out.survivor_count);

    for (const BattlerId member : survivors) {
        BattleActor* actor = roster.Find(member);
        if (actor == nullptr) continue;
        actor->experience.total_exp = m_reward_rules.exp_added({actor->experience.total_exp, out.xp_per_survivor});
        if (party_roster != nullptr && actor->source_character.has_value()) {
            if (party::Character* ch = party_roster->Find(*actor->source_character)) {
                ch->progression.total_exp = m_reward_rules.exp_added({ch->progression.total_exp, out.xp_per_survivor});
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
