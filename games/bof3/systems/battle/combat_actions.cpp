#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>

#include "combat_resolver.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <format>

namespace bof3::battle {
using namespace core::literals;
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

[[nodiscard]] bool TryApplyCureStatusSpell(sim::EntityStore& reg, sim::Entity target, const Ability& ability,
                                           ActionOutcome& out) noexcept {
    const StrView name = ability.name;
    if (!ContainsToken(name, "Purify") && !ContainsToken(name, "Remedy") && !ContainsToken(name, "Esuna")) {
        return false;
    }
    if (auto* st = reg.try_get<StatusAilments>(target)) {
        st->mask &= ~kCureStatusMask;
    }
    out.hit = true;
    out.healed = true;
    ++out.hits_landed;
    return true;
}

[[nodiscard]] bool TryApplyStatModifierSpell(sim::EntityStore& reg, sim::Entity target, const Ability& ability,
                                             ActionOutcome& out) {
    const StrView name = ability.name;
    party::StatKind stat = party::StatKind::Power;
    f64 pct = 0.0;
    core::StrID source = "bof3.battle_buff"_id;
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
    party::AttachModifier(
        reg, target,
        party::StatModifier{.source_id = source, .stat = stat, .op = party::ModifierOp::PercentAdd, .value = pct});
    (void)party::ResolveDirtyStats(reg);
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

[[nodiscard]] u32 ComputePartyDefenseAvg(const sim::EntityStore& reg, Span<const sim::Entity> allies,
                                         i64 target_defense) noexcept {
    i64 total = 0;
    i64 count = 0;
    for (const sim::Entity e : allies) {
        if (e == sim::kNullEntity || !reg.valid(e)) continue;
        const auto* r = reg.try_get<party::ResolvedAttributes>(e);
        if (r == nullptr) continue;
        total += r->defense;
        ++count;
    }
    if (count == 0) return static_cast<u32>(std::max<i64>(0, target_defense / 2));
    return static_cast<u32>(std::max<i64>(0, ((total / count) + target_defense) / 2));
}

[[nodiscard]] core::StrID MakeDropStackId(u32 category, u32 item_id) {
    const Str key = std::format("item.{}.{}", category, item_id);
    return core::StrID(key);
}

void ApplyHealOrReviveEffect(sim::EntityStore& reg, sim::Entity actor, sim::Entity target, i64 magnitude,
                             bool is_revive, const CombatOptions& opts, sim::EventBus* bus, ActionOutcome& out) {
    const bool reverse = CombatResolver::TargetIsUndead(reg, target) && opts.heal_on_undead;
    if (is_revive && !reverse) {
        if (auto* v = reg.try_get<party::Vitals>(target); v != nullptr && !v->Alive()) {
            const auto* r = reg.try_get<party::ResolvedAttributes>(target);
            v->hp = std::min(r != nullptr ? r->max_hp : magnitude, magnitude);
        }
    }
    bool fainted = false;
    CombatResolver::ApplyDamageAndEvents(reg, actor, target, reverse ? magnitude : -magnitude, false, false, bus,
                                         fainted);
    out.hit = true;
    out.healed = out.healed || !reverse;
    out.undead_reversed = out.undead_reversed || reverse;
    out.fainted = out.fainted || fainted;
    out.total_amount += magnitude;
    ++out.hits_landed;
}

void ResolveOffensiveItemEffect(sim::EntityStore& reg, sim::Entity actor, sim::Entity target, i64 magnitude, u16 elems,
                                FormationId formation, const CombatOptions& opts, sim::DeterministicRng& rng,
                                sim::EventBus* bus, ActionOutcome& out) {
    const auto* atk = reg.try_get<party::ResolvedAttributes>(actor);
    const auto* def = reg.try_get<party::ResolvedAttributes>(target);
    const auto* def_comb = reg.try_get<Combatant>(target);
    const auto* def_flags = reg.try_get<CombatFlags>(target);
    const auto* aff = reg.try_get<ElementalAffinity>(target);
    const i64 caster_int = atk != nullptr ? atk->intelligence : 0;
    const i64 target_int = def != nullptr ? def->intelligence : 0;
    const bool target_is_ally = def_comb != nullptr && def_comb->is_ally;
    const bool guarding = def_comb != nullptr && def_comb->guarding;
    const bool immune = def_flags != nullptr && def_flags->damage_immune;

    i64 dmg = CombatResolver::RollMagicDamage(magnitude, caster_int, target_int, elems, aff, formation, target_is_ally,
                                              guarding, immune, opts, rng);
    if (dmg > 0 && opts.scaling != nullptr && opts.scaling->IsActive()) {
        sim::scaling::ItemScaleRequest req{};
        req.value = dmg;
        req.kind = sim::scaling::ItemEffectKind::Damage;
        req.user_int = caster_int;
        req.user_pwr = atk != nullptr ? atk->power : 0;
        req.defender_int = target_int;
        req.magic_int_scaling = static_cast<i32>(kPercentFull);
        req.is_party = !target_is_ally;
        req.party_avg_level = opts.party_avg_level;
        dmg = std::max<i64>(1, extras::ScaleBattleItemEffect(*opts.scaling, req));
    }
    bool fainted = false;
    CombatResolver::ApplyDamageAndEvents(reg, actor, target, dmg, false, false, bus, fainted);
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

[[nodiscard]] bool TryApplyStealSpell(sim::EntityStore& reg, const FieldMap* active_field, const GameContent* content,
                                      sim::Entity target, const Ability& ability, const party::ResolvedAttributes& atk,
                                      const party::ResolvedAttributes& def, sim::DeterministicRng& rng,
                                      party::Inventory* inventory, ActionOutcome& out) {
    constexpr i32 kMinStealPct = 15;
    if (!ContainsToken(ability.name, "Steal") && !ContainsToken(ability.name, "Pilfer")) return false;
    const auto* comb = reg.try_get<Combatant>(target);
    if (comb == nullptr || comb->is_ally) return true;
    auto& flags = reg.get_or_emplace<CombatFlags>(target);
    if (flags.stolen) return true;
    const Enemy* edef = LookupEnemyForSteal(active_field, content, comb->enemy_id);
    if (edef == nullptr || edef->steal.id == 0u) return true;
    const i32 base_rate = edef->steal.rate > 0u ? static_cast<i32>(edef->steal.rate) : kMinStealPct;
    const i32 pct = std::clamp<i32>(base_rate + static_cast<i32>(atk.agility - def.agility), kMinStealPct,
                                    static_cast<i32>(kPercentFull));
    if (rng.RollPercent(pct, true)) {
        flags.stolen = true;
        if (inventory != nullptr) {
            (void)party::AddStack(*inventory, MakeDropStackId(edef->steal.category, edef->steal.id), 1);
        }
        out.hit = true;
        out.item_stolen = true;
        ++out.hits_landed;
    }
    return true;
}

void ApplyMagicDamageScaled(sim::EntityStore& reg, sim::Entity actor, sim::Entity target, const Ability& ability,
                            const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
                            FormationId formation, bool target_is_ally, bool guarding, bool immune,
                            const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                            extras::AoeCritPresentationLatch& crit_latch, ActionOutcome& out) {
    const auto* aff = reg.try_get<ElementalAffinity>(target);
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
    CombatResolver::ApplyDamageAndEvents(reg, actor, target, dmg, presented_crit, false, bus, fainted);
    out.hit = true;
    out.healed = out.healed || (dmg < 0);
    out.fainted = out.fainted || fainted;
    out.total_amount += std::abs(dmg);
    ++out.hits_landed;
}

void ApplyMagicOnTarget(sim::EntityStore& reg, sim::Entity actor, sim::Entity target, const Ability& ability,
                        const party::ResolvedAttributes& atk, FormationId formation, const CombatOptions& opts,
                        sim::DeterministicRng& rng, sim::EventBus* bus, extras::AoeCritPresentationLatch& crit_latch,
                        ActionOutcome& out, party::Inventory* inventory = nullptr,
                        const FieldMap* active_field = nullptr, const GameContent* content = nullptr) {
    const auto* def = reg.try_get<party::ResolvedAttributes>(target);
    if (def == nullptr) return;
    const auto* def_comb = reg.try_get<Combatant>(target);
    const bool target_is_ally = def_comb != nullptr && def_comb->is_ally;
    const bool guarding = def_comb != nullptr && def_comb->guarding;
    const auto* def_flags = reg.try_get<CombatFlags>(target);
    const bool immune = def_flags != nullptr && def_flags->damage_immune;

    if (TryApplyStealSpell(reg, active_field, content, target, ability, atk, *def, rng, inventory, out)) return;
    if (TryApplyCureStatusSpell(reg, target, ability, out)) return;
    if (TryApplyStatModifierSpell(reg, target, ability, out)) return;
    if ((ability.flags & (kAbilityFlagHeal | kAbilityFlagRevive)) != 0u) {
        const bool reverse = CombatResolver::TargetIsUndead(reg, target) && opts.heal_on_undead;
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
            const auto* tv = reg.try_get<party::Vitals>(target);
            sim::scaling::HealScaleRequest hreq{};
            hreq.value = mag;
            hreq.caster_int = atk.intelligence;
            hreq.target_hp = tv != nullptr ? tv->hp : 0;
            hreq.target_max_hp = def->max_hp;
            hreq.healing_int_scaling = static_cast<i32>(kPercentFull);
            hreq.is_party = target_is_ally;
            hreq.party_avg_level = opts.party_avg_level;
            mag = std::max<i64>(1, extras::ScaleBattleHealAmount(*opts.scaling, hreq));
        }
        ApplyHealOrReviveEffect(reg, actor, target, mag, (ability.flags & kAbilityFlagRevive) != 0u, opts, bus, out);
        return;
    }
    if ((ability.flags & kAbilityFlagStatus) != 0u) {
        const auto* aff = reg.try_get<ElementalAffinity>(target);
        const u8 status_rank = aff != nullptr ? aff->resistance[kStatusResistSlot] : kDefaultElementRank;
        if (CombatResolver::RollStatusHit(atk.intelligence, def->intelligence, status_rank, rng)) {
            const u32 bit = ResolveStatusAilmentBit(ability);
            auto& st = reg.get_or_emplace<StatusAilments>(target);
            st.mask |= bit;
            const auto slot = static_cast<usize>(std::countr_zero(bit));
            if (slot < StatusAilments::kSlotCount) st.turns[slot] = 0u;
            out.status_applied = true;
            out.hit = true;
        }
        return;
    }
    ApplyMagicDamageScaled(reg, actor, target, ability, atk, *def, formation, target_is_ally, guarding, immune, opts,
                           rng, bus, crit_latch, out);
}

struct AttackContext {
    sim::Entity actor = sim::kNullEntity;
    sim::Entity target = sim::kNullEntity;
    const party::ResolvedAttributes* atk = nullptr;
    const party::ResolvedAttributes* def = nullptr;
    const Combatant* def_comb = nullptr;
    CombatFlags atk_flags{};
    CombatFlags def_flags{};
    u32 party_def = 0u;
    u16 target_status = 0u;
    u8 hits = 1u;
    bool charging = false;
    bool guarding = false;
    bool target_is_ally = false;
};

void TryResolveCounter(const CombatResolver& resolver, sim::EntityStore& reg, const AttackContext& ctx,
                       FormationId formation, const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                       ActionOutcome& out) {
    if (!out.hit || out.fainted || !ctx.def_flags.can_counter) return;
    i32 chance = static_cast<i32>(ctx.def_flags.reprisal_pct);
    if (ctx.target_is_ally && formation == FormationId::Attack && ctx.def_comb != nullptr && ctx.def_comb->slot == 0u) {
        chance = std::min<i32>(static_cast<i32>(kPercentFull), chance * 2);
    }
    if (!rng.RollPercent(chance, ctx.target_is_ally)) return;
    bool ccrit = false;
    const auto* atk_st = reg.try_get<StatusAilments>(ctx.actor);
    const i64 cdmg = resolver.RollPhysicalDamage(
        *ctx.def, *ctx.atk, ctx.party_def, static_cast<u16>(atk_st != nullptr ? atk_st->mask : 0u), false, false,
        formation, !ctx.target_is_ally, ctx.def_flags, ctx.atk_flags, opts, rng, ccrit);
    bool afainted = false;
    CombatResolver::ApplyDamageAndEvents(reg, ctx.target, ctx.actor, cdmg, ccrit, false, bus, afainted);
    out.countered = true;
}

bool ConsumeBattleItem(party::Inventory* inventory, const Item* item) {
    if (inventory == nullptr || item == nullptr) return false;
    const core::StrID stack_id = MakeDropStackId(item->category, item->id);
    return party::StackCount(*inventory, stack_id) > 0 && party::RemoveStack(*inventory, stack_id, 1);
}

void ApplyHealApItem(sim::EntityStore& reg, sim::Entity target, i64 magnitude, ActionOutcome& out) noexcept {
    if (auto* v = reg.try_get<party::Vitals>(target)) {
        const auto* r = reg.try_get<party::ResolvedAttributes>(target);
        const i64 max_ap = r != nullptr ? r->max_ap : v->ap + magnitude;
        v->ap = std::min(max_ap, v->ap + magnitude);
    }
    out.hit = true;
    out.healed = true;
    out.total_amount = magnitude;
    out.hits_landed = 1u;
}

AttackContext BuildAttackContext(sim::EntityStore& reg, sim::Entity actor, sim::Entity target,
                                 const party::ResolvedAttributes* atk, const party::ResolvedAttributes* def,
                                 Span<const sim::Entity> allies) noexcept {
    auto* atk_flags_ptr = reg.try_get<CombatFlags>(actor);
    const auto* def_comb = reg.try_get<Combatant>(target);
    AttackContext ctx{
        .actor = actor,
        .target = target,
        .atk = atk,
        .def = def,
        .def_comb = def_comb,
        .atk_flags = atk_flags_ptr != nullptr ? *atk_flags_ptr : CombatFlags{},
        .def_flags = reg.all_of<CombatFlags>(target) ? reg.get<CombatFlags>(target) : CombatFlags{},
        .party_def = ComputePartyDefenseAvg(reg, allies, def->defense),
        .target_status =
            static_cast<u16>(reg.all_of<StatusAilments>(target) ? reg.get<StatusAilments>(target).mask : 0u),
        .hits = atk_flags_ptr != nullptr ? std::max<u8>(1u, atk_flags_ptr->combo_hits) : static_cast<u8>(1u),
        .charging = atk_flags_ptr != nullptr && atk_flags_ptr->charging,
        .guarding = def_comb != nullptr && def_comb->guarding,
        .target_is_ally = def_comb != nullptr && def_comb->is_ally,
    };
    if (atk_flags_ptr != nullptr) atk_flags_ptr->charging = false;
    return ctx;
}

} // namespace

ActionOutcome CombatResolver::ResolveAttack(sim::EntityStore& reg, sim::Entity actor, sim::Entity target,
                                            Span<const sim::Entity> allies, FormationId formation,
                                            const CombatOptions& opts, sim::DeterministicRng& rng,
                                            sim::EventBus* bus) const {
    ActionOutcome out{.executed = true};
    if (target == sim::kNullEntity || !reg.valid(target)) return out;
    const auto* atk = reg.try_get<party::ResolvedAttributes>(actor);
    const auto* def = reg.try_get<party::ResolvedAttributes>(target);
    if (atk == nullptr || def == nullptr) return out;

    const AttackContext ctx = BuildAttackContext(reg, actor, target, atk, def, allies);
    const auto* actor_status = reg.try_get<StatusAilments>(actor);
    const bool attacker_blind = actor_status != nullptr && (actor_status->mask & kBattleStatusBlind) != 0u;
    const f64 eff_accuracy = attacker_blind ? (atk->accuracy * kBlindAccuracyScale) : atk->accuracy;
    for (u8 h = 0u; h < ctx.hits; ++h) {
        const bool guaranteed = m_damage_rules.status_blocks_hit(ctx.target_status);
        const i32 hit_pct = static_cast<i32>(std::clamp(eff_accuracy - def->evasion, kMinHitPct, kMaxHitPct));
        if (!guaranteed && !rng.RollPercent(hit_pct, !ctx.target_is_ally)) {
            bool fainted = false;
            ApplyDamageAndEvents(reg, actor, target, 0, false, true, bus, fainted);
            continue;
        }
        bool crit = false;
        const i64 dmg =
            RollPhysicalDamage(*atk, *def, ctx.party_def, ctx.target_status, ctx.charging, ctx.guarding, formation,
                               ctx.target_is_ally, ctx.atk_flags, ctx.def_flags, opts, rng, crit);
        bool fainted = false;
        ApplyDamageAndEvents(reg, actor, target, dmg, crit, false, bus, fainted);
        if (dmg > 0) {
            if (auto* target_st = reg.try_get<StatusAilments>(target);
                target_st != nullptr && (target_st->mask & kBattleStatusSleeping) != 0u) {
                target_st->mask &= ~static_cast<u32>(kBattleStatusSleeping);
            }
        }
        out.hit = true;
        out.critical = out.critical || crit;
        out.fainted = out.fainted || fainted;
        out.total_amount += dmg;
        ++out.hits_landed;
    }

    TryResolveCounter(*this, reg, ctx, formation, opts, rng, bus, out);
    return out;
}

ActionOutcome CombatResolver::ResolveMagic(sim::EntityStore& reg, const GameContent* content, sim::Entity actor,
                                           const CommandChoice& choice, Span<const sim::Entity> allies,
                                           Span<const sim::Entity> enemies, FormationId formation,
                                           const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                           party::Inventory* inventory, const FieldMap* active_field) {
    ActionOutcome out{.executed = true};
    Ability ability{};
    if (const Ability* found = FindAbility(content, choice.action_id)) {
        ability = *found;
    } else {
        ability.id = choice.action_id;
        ability.power = kFallbackAbilityPower;
    }
    if (auto* vitals = reg.try_get<party::Vitals>(actor)) {
        const auto cost = static_cast<i64>(ability.cost);
        if (vitals->ap < cost) return out;
        vitals->ap -= cost;
    }
    if (bus != nullptr) bus->Emit<SpellCast>(SpellCast{.caster = actor, .spell_id = ability.id});

    const auto* atk = reg.try_get<party::ResolvedAttributes>(actor);
    if (atk == nullptr) return out;
    const bool is_ally = reg.all_of<Combatant>(actor) && reg.get<Combatant>(actor).is_ally;
    const Span<const sim::Entity> side_targets = is_ally ? enemies : allies;
    const Span<const sim::Entity> targets =
        choice.target_all ? side_targets : Span<const sim::Entity>{&choice.target, 1u};

    extras::AoeCritPresentationLatch crit_latch{};
    for (const sim::Entity target : targets) {
        if (target == sim::kNullEntity || !reg.valid(target)) continue;
        ApplyMagicOnTarget(reg, actor, target, ability, *atk, formation, opts, rng, bus, crit_latch, out, inventory,
                           active_field, content);
    }
    return out;
}

ActionOutcome CombatResolver::ResolveItem(sim::EntityStore& reg, const GameContent* content, sim::Entity actor,
                                          const CommandChoice& choice, FormationId formation, const CombatOptions& opts,
                                          sim::DeterministicRng& rng, party::Inventory* inventory, sim::EventBus* bus) {
    ActionOutcome out{.executed = true};
    const sim::Entity target = choice.target != sim::kNullEntity ? choice.target : actor;
    if (target == sim::kNullEntity || !reg.valid(target)) return out;

    const Item* item = FindItem(content, choice.action_id);
    out.item_consumed = ConsumeBattleItem(inventory, item);

    i64 magnitude =
        (item != nullptr && item->magnitude > 0u) ? static_cast<i64>(item->magnitude) : kFallbackItemMagnitude;
    const ItemEffectKind kind = item != nullptr ? ClassifyBattleItem(*item) : ItemEffectKind::HealHp;

    if (kind == ItemEffectKind::OffensiveDamage) {
        const u16 elems = item != nullptr ? static_cast<u16>(item->elements) : 0u;
        ResolveOffensiveItemEffect(reg, actor, target, magnitude, elems, formation, opts, rng, bus, out);
        return out;
    }
    if (opts.scaling != nullptr && opts.scaling->IsActive() &&
        (kind == ItemEffectKind::HealHp || kind == ItemEffectKind::HealAp || kind == ItemEffectKind::Revive)) {
        const auto* user_res = reg.try_get<party::ResolvedAttributes>(actor);
        const auto* tgt_res = reg.try_get<party::ResolvedAttributes>(target);
        const auto* tgt_vit = reg.try_get<party::Vitals>(target);
        const auto* tgt_comb = reg.try_get<Combatant>(target);
        sim::scaling::ItemScaleRequest req{};
        req.value = magnitude;
        req.kind = kind == ItemEffectKind::HealAp ? sim::scaling::ItemEffectKind::RestoreAp
                                                  : sim::scaling::ItemEffectKind::HealHp;
        req.user_int = user_res != nullptr ? user_res->intelligence : 0;
        req.target_hp = tgt_vit != nullptr ? tgt_vit->hp : 0;
        i64 max_pool = magnitude;
        if (tgt_res != nullptr) {
            max_pool = kind == ItemEffectKind::HealAp ? tgt_res->max_ap : tgt_res->max_hp;
        }
        req.target_max_pool = max_pool;
        req.healing_int_scaling = static_cast<i32>(kPercentFull);
        req.is_party = tgt_comb != nullptr && tgt_comb->is_ally;
        req.party_avg_level = opts.party_avg_level;
        magnitude = std::max<i64>(1, ScaleBattleItemEffect(*opts.scaling, req));
    }
    if (kind == ItemEffectKind::HealAp) {
        ApplyHealApItem(reg, target, magnitude, out);
        return out;
    }
    if (kind == ItemEffectKind::CureStatus) {
        if (auto* st = reg.try_get<StatusAilments>(target)) st->mask &= ~kCureStatusMask;
        out.hit = true;
        out.healed = true;
        out.hits_landed = 1u;
        return out;
    }
    ApplyHealOrReviveEffect(reg, actor, target, magnitude, kind == ItemEffectKind::Revive, opts, bus, out);
    return out;
}

ActionOutcome CombatResolver::ResolveAction(sim::EntityStore& reg, const GameContent* content, sim::Entity actor,
                                            const CommandChoice& choice, Span<const sim::Entity> allies,
                                            Span<const sim::Entity> enemies, FormationId formation, u8 escape_attempts,
                                            bool is_scripted, const CombatOptions& opts, sim::DeterministicRng& rng,
                                            party::Inventory* inventory, sim::EventBus* bus) const {
    if (actor == sim::kNullEntity || !reg.valid(actor)) return {};
    if (bus != nullptr) bus->Emit<ActionExecuted>(ActionExecuted{.actor = actor, .action_id = choice.action_id});
    if (auto* comb = reg.try_get<Combatant>(actor)) {
        comb->guarding = choice.kind == ActionKind::Defend;
        comb->observing = choice.kind == ActionKind::Observe;
    }

    switch (choice.kind) {
    case ActionKind::Attack:
        return ResolveAttack(reg, actor, choice.target, allies, formation, opts, rng, bus);
    case ActionKind::Ability:
    case ActionKind::Dragon:
        return ResolveMagic(reg, content, actor, choice, allies, enemies, formation, opts, rng, bus, inventory,
                            m_active_field);
    case ActionKind::Item:
        return ResolveItem(reg, content, actor, choice, formation, opts, rng, inventory, bus);
    case ActionKind::Defend:
    case ActionKind::Observe:
        return ActionOutcome{.executed = true};
    case ActionKind::Charge:
        reg.get_or_emplace<CombatFlags>(actor).charging = true;
        return ActionOutcome{.executed = true};
    case ActionKind::Examine:
        return ActionOutcome{.executed = true, .hit = true, .examine = BuildExamineReport(reg, content, choice.target)};
    case ActionKind::Escape:
        return ActionOutcome{
            .executed = true,
            .escape = AttemptEscape(reg, allies, enemies, escape_attempts, is_scripted, false, opts, rng),
        };
    case ActionKind::None:
        return {};
    }
    return {};
}

RewardSummary CombatResolver::AwardVictory(sim::EntityStore& reg, Span<const Enemy> defeated_enemies,
                                           Span<const sim::Entity> party_entities, const CombatOptions& opts,
                                           sim::DeterministicRng& rng, party::Inventory* inventory,
                                           sim::EventBus* bus) const {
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

    std::vector<sim::Entity> survivors{};
    survivors.reserve(party_entities.size());
    for (const sim::Entity member : party_entities) {
        if (member == sim::kNullEntity || !reg.valid(member)) continue;
        const auto* vitals = reg.try_get<party::Vitals>(member);
        const bool blocked = vitals != nullptr && !vitals->Alive();
        if (m_reward_rules.exp_recipient({.blocked = blocked, .action_flags = 0u})) survivors.push_back(member);
    }

    out.survivor_count = survivors.size();
    out.xp_per_survivor = DivideExperienceAmongSurvivors(out.total_xp, out.survivor_count);

    for (const sim::Entity member : survivors) {
        auto& prog = reg.get_or_emplace<ExperienceProgress>(member);
        prog.total_exp = m_reward_rules.exp_added({prog.total_exp, out.xp_per_survivor});
    }
    (void)bus;

    if (inventory != nullptr) {
        inventory->currency += out.total_zenny;
        out.zenny_deposited = true;
        for (const auto& [item_id, category] : out.drops) {
            const core::StrID stack_id = MakeDropStackId(category, item_id);
            if (party::AddStack(*inventory, stack_id, 1) > 0) ++out.drops_deposited;
        }
    }
    return out;
}

} // namespace bof3::battle
