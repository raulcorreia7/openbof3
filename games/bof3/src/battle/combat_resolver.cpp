#include "combat_resolver.hpp"

#include <bof3/battle_damage.hpp>
#include <bof3/bmagic_rules.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/rpg_formulas.hpp>
#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/world_tier.hpp>

#include "scripting/formula_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace bof3 {
using namespace core::literals;
namespace {

constexpr i64 kVanillaDamageCap = 9999;
constexpr i64 kDefaultEscapeBaseAttemptLimit = 3;
constexpr i64 kLowHpThresholdDiv = 4;
constexpr i32 kPhysicalCritBasePct = 6;
constexpr f64 kMinPct = 0.0;
constexpr f64 kMaxPct = 100.0;
constexpr f64 kMaxEscapeChance64 = 64.0;
constexpr i64 kMaxEscapeChance64Int = 64;
constexpr i32 kEscapePctScale = 100;
constexpr u8 kHolyResistIndex = 5u;

[[nodiscard]] bool RollPercentWithRule(f64 base_pct, f64 final_pct, sim::DeterministicRng& rng, bool is_party) {
    const f64 clamped = std::clamp(final_pct, kMinPct, kMaxPct);
    if (clamped != base_pct) {
        if (clamped <= kMinPct) return false;
        if (clamped >= kMaxPct) return true;
    }
    return rng.RollPercent(static_cast<i32>(std::llround(clamped)), is_party);
}

[[nodiscard]] i64 ClampModdedDamage(i64 dmg, bool changed, bool vanilla_caps) noexcept {
    if (!changed) return std::max<i64>(1, vanilla_caps ? std::min(dmg, kVanillaDamageCap) : dmg);
    const i64 floor_val = std::max<i64>(0, dmg);
    return vanilla_caps ? std::min(floor_val, kVanillaDamageCap) : floor_val;
}

// All 6 retail BOF3 formations verified against bof3-decomp origin/enhanced:
//   src/overlays/battle/battle/15/battle_party_rescale.c (Battle_ApplyFormationStats)
//   src/overlays/battle/battle/03/battle_damage.c (Defense -25% incoming dmg)
//   src/overlays/battle/battle/03/battle_data.c (s_BattleFullPartyTargetWeights)
//   src/engine/actor/task/actor_owner_run.c (g_FormationPartyOffsets)
constexpr std::array<FormationLayout3D, battle::kFormationCount> kFormations{{
    // Normal
    {.offset_x = {0.0f, 0.0f, 0.0f}, .offset_z = {-1.2f, 0.0f, 1.2f}, .target_weights = {6u, 6u, 4u}},
    // Attack: slot 0 +50% PWR, -25% DEF, 2x reprisal
    {.offset_x = {1.0f, -0.5f, -0.5f},
     .offset_z = {0.0f, -1.0f, 1.0f},
     .target_weights = {10u, 3u, 3u},
     .slot0_pwr_pct = 50,
     .slot0_def_pct = -25,
     .double_slot0_reprisal = true},
    // Defense: all -25% AGL, -25% incoming damage
    {.offset_x = {-0.8f, 0.8f, 0.0f},
     .offset_z = {-1.0f, -1.0f, 1.0f},
     .target_weights = {6u, 5u, 5u},
     .party_agl_pct = -25,
     .incoming_dmg_pct = -25},
    // Chain: all copy slot 0 AGL, -50% DEF
    {.offset_x = {-1.0f, 0.0f, 1.0f},
     .offset_z = {-0.8f, 0.0f, 0.8f},
     .target_weights = {8u, 5u, 3u},
     .party_def_pct = -50,
     .chain_slot0_agility = true},
    // Magic: slot 2 +50% INT, slots 0 & 1 -25% INT
    {.offset_x = {0.8f, 0.8f, -1.0f},
     .offset_z = {-1.0f, 1.0f, 0.0f},
     .target_weights = {6u, 6u, 4u},
     .slot2_int_pct = 50,
     .front_int_pct = -25},
    // Refuge: back-row defensive posture
    {.offset_x = {-1.2f, -0.4f, 0.8f}, .offset_z = {0.0f, 0.8f, -1.0f}, .target_weights = {8u, 5u, 3u}},
}};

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

[[nodiscard]] const Enemy* FindEnemyDef(const GameContent* content, u32 id) noexcept {
    if (content == nullptr) return nullptr;
    for (const FieldMap& area : content->areas) {
        for (const Enemy& e : area.units) {
            if (e.id == id) return &e;
        }
    }
    return nullptr;
}

[[nodiscard]] i64 ClampDamage(i64 dmg, bool vanilla_caps) noexcept {
    const i64 positive = std::max<i64>(1, dmg);
    return vanilla_caps ? std::min(positive, kVanillaDamageCap) : positive;
}

[[nodiscard]] i64 ApplyPercentDelta(i64 value, i32 pct) noexcept {
    return std::max<i64>(1, (value * (100 + static_cast<i64>(pct))) / 100);
}

[[nodiscard]] i32 ElementModPercent(u16 elements, const ElementalAffinity* aff) noexcept {
    if (aff == nullptr || (elements & kBattleElementMask) == 0u) return 100;
    std::array<u8, kElementRankCount> ranks{};
    ranks.fill(kDefaultElementRank);
    for (usize i = 0u; i < kElementRankCount; ++i) ranks[i] = aff->resistance[i];
    return ElementDamagePercent(ranks, elements);
}

[[nodiscard]] i64 AvgTeamAgility(const entt::registry& reg, Span<const entt::entity> team) noexcept {
    i64 sum = 0;
    i64 count = 0;
    for (const entt::entity e : team) {
        if (e == entt::null || !reg.valid(e)) continue;
        const auto* v = reg.try_get<systems::Vitals>(e);
        if (v == nullptr || !v->Alive()) continue;
        const auto* r = reg.try_get<systems::ResolvedAttributes>(e);
        sum += r != nullptr ? r->agility : 10;
        ++count;
    }
    return count > 0 ? (sum / count) : 10;
}

[[nodiscard]] bool TeamLowHp(const entt::registry& reg, Span<const entt::entity> team) noexcept {
    for (const entt::entity e : team) {
        if (e == entt::null || !reg.valid(e)) continue;
        const auto* v = reg.try_get<systems::Vitals>(e);
        const auto* r = reg.try_get<systems::ResolvedAttributes>(e);
        if (v == nullptr || r == nullptr || !v->Alive()) continue;
        if (v->hp * kLowHpThresholdDiv <= r->max_hp) return true;
    }
    return false;
}

} // namespace

const FormationLayout3D& CombatResolver::FormationSpec(FormationId id) noexcept {
    const auto idx = static_cast<usize>(id);
    return kFormations[idx < battle::kFormationCount ? idx : 0u];
}

StrView CombatResolver::FormationName(FormationId id) noexcept {
    switch (id) {
    case FormationId::Normal:
        return "Normal";
    case FormationId::Attack:
        return "Attack";
    case FormationId::Defense:
        return "Defense";
    case FormationId::Chain:
        return "Chain";
    case FormationId::Magic:
        return "Magic";
    case FormationId::Refuge:
        return "Refuge";
    }
    return "Normal";
}

void CombatResolver::ApplyFormationBonuses(entt::registry& reg, Span<const entt::entity> party_slots, FormationId id) {
    const FormationLayout3D& spec = FormationSpec(id);
    const core::StrID kSource = "bof3.formation"_id;
    for (const entt::entity e : party_slots) {
        if (e != entt::null && reg.valid(e)) systems::DetachModifiersBySource(reg, e, kSource);
    }

    const auto add_pct = [&](entt::entity e, systems::StatKind stat, f64 pct) {
        if (e == entt::null || !reg.valid(e) || pct == 0.0) return;
        systems::AttachModifier(
            reg, e,
            systems::StatModifier{
                .source_id = kSource, .stat = stat, .op = systems::ModifierOp::PercentAdd, .value = pct});
    };

    if (id == FormationId::Attack && !party_slots.empty()) {
        add_pct(party_slots[0], systems::StatKind::Power, spec.slot0_pwr_pct);
        add_pct(party_slots[0], systems::StatKind::Defense, spec.slot0_def_pct);
    } else if (id == FormationId::Defense) {
        for (const entt::entity e : party_slots) add_pct(e, systems::StatKind::Agility, spec.party_agl_pct);
    } else if (id == FormationId::Chain && !party_slots.empty()) {
        const auto* lead = reg.try_get<systems::BaseAttributes>(party_slots[0]);
        const f64 lead_agi = lead != nullptr ? static_cast<f64>(lead->agility) : 10.0;
        for (const entt::entity e : party_slots) {
            if (e == entt::null || !reg.valid(e)) continue;
            add_pct(e, systems::StatKind::Defense, spec.party_def_pct);
            systems::AttachModifier(reg, e,
                                    systems::StatModifier{.source_id = kSource,
                                                          .stat = systems::StatKind::Agility,
                                                          .op = systems::ModifierOp::Override,
                                                          .value = lead_agi});
        }
    } else if (id == FormationId::Magic) {
        if (party_slots.size() >= 1u) add_pct(party_slots[0], systems::StatKind::Intelligence, spec.front_int_pct);
        if (party_slots.size() >= 2u) add_pct(party_slots[1], systems::StatKind::Intelligence, spec.front_int_pct);
        if (party_slots.size() >= 3u) add_pct(party_slots[2], systems::StatKind::Intelligence, spec.slot2_int_pct);
    }
    (void)systems::ResolveDirtyStats(reg);
}

bool CombatResolver::TargetIsUndead(const entt::registry& reg, entt::entity target) noexcept {
    if (const auto* flags = reg.try_get<CombatFlags>(target)) return flags->undead;
    if (const auto* aff = reg.try_get<ElementalAffinity>(target)) {
        return aff->resistance[kHolyResistIndex] == 0u;
    }
    return false;
}

void CombatResolver::SpawnPopup(BattleDamageFxQueue* fx, const entt::registry& reg, entt::entity target, i64 amount,
                                DamagePopupKind kind) {
    if (fx == nullptr) return;
    const bool is_ally = reg.all_of<Combatant>(target) && reg.get<Combatant>(target).is_ally;
    const i32 slot = reg.all_of<Combatant>(target) ? static_cast<i32>(reg.get<Combatant>(target).slot) : 0;
    fx->Spawn(DamagePopupSpawn{
        .screen_x = is_ally ? kHeroPopupBaseX : kEnemyPopupBaseX,
        .screen_y = is_ally ? kHeroPopupBaseY : kEnemyPopupBaseY,
        .amount = amount,
        .kind = kind,
        .target_index = slot,
    });
}

void CombatResolver::ApplyDamageAndEvents(entt::registry& reg, entt::entity attacker, entt::entity defender,
                                          i64 signed_delta, bool critical, bool missed, sim::EventBus* bus,
                                          BattleDamageFxQueue* fx, bool& out_fainted) {
    out_fainted = false;
    const bool healed = signed_delta < 0;
    const i64 mag = signed_delta < 0 ? -signed_delta : signed_delta;
    if (!missed) {
        if (auto* vitals = reg.try_get<systems::Vitals>(defender)) {
            const auto* stats = reg.try_get<systems::ResolvedAttributes>(defender);
            const i64 max_hp = stats != nullptr ? stats->max_hp : vitals->hp;
            if (healed) {
                vitals->hp = std::min(max_hp, vitals->hp + mag);
            } else {
                const bool was_alive = vitals->Alive();
                vitals->hp = std::max<i64>(0, vitals->hp - mag);
                if (was_alive && !vitals->Alive()) out_fainted = true;
            }
        }
    }
    const DamagePopupKind popup =
        missed ? DamagePopupKind::Miss
               : (healed ? DamagePopupKind::Heal : (critical ? DamagePopupKind::Crit : DamagePopupKind::Damage));
    SpawnPopup(fx, reg, defender, mag, popup);
    if (bus != nullptr) {
        bus->Emit<DamageDealt>(DamageDealt{
            .attacker = attacker,
            .defender = defender,
            .amount = mag,
            .critical = critical,
            .healed = healed,
            .missed = missed,
        });
        if (out_fainted) {
            const bool is_ally = reg.all_of<Combatant>(defender) && reg.get<Combatant>(defender).is_ally;
            bus->Emit<CombatantFainted>(CombatantFainted{.actor = defender, .is_ally = is_ally});
        }
    }
}

i64 CombatResolver::RollPhysicalDamage(const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def,
                                       entt::entity attacker, entt::entity defender, bool charging, bool guarding,
                                       FormationId formation, bool target_is_ally, const CombatOptions& opts,
                                       sim::DeterministicRng& rng, const sim::RulePipelineRegistry* rules,
                                       bool& out_crit) {
    out_crit = false;
    const i32 low_roll = static_cast<i32>(rng.Range(0u, 7u));
    const i32 raw = BattleBaseDamage(BattleBaseDamageInput{
        .power = static_cast<i32>(std::clamp<i64>(atk.power, 1, 32767)),
        .defense = static_cast<i32>(std::clamp<i64>(def.defense, 0, 32767)),
        .skip_reduction = false,
        .random_low = low_roll,
    });
    i64 dmg = std::max<i64>(1, raw);
    // Support unbounded stats cleanly above retail 16-bit clamp.
    if (atk.power > 32767 || def.defense > 32767) {
        dmg = std::max<i64>(1, atk.power - (def.defense / 2));
    }
    if (charging) dmg *= 2;
    const i32 crit_pct = std::max(kPhysicalCritBasePct, static_cast<i32>(std::llround(atk.crit_rate))) +
                         (opts.rng_mode == sim::RngMode::Lucky ? 3 : 0);
    const std::array<std::pair<StrView, f64>, 3u> crit_params{{
        {"power", static_cast<f64>(atk.power)},
        {"defense", static_cast<f64>(def.defense)},
        {"target_is_ally", target_is_ally ? 1.0 : 0.0},
    }};
    const f64 modded_crit =
        scripting::EvaluateBattleCrit(rules, static_cast<f64>(crit_pct), attacker, defender, "physical", crit_params);
    if (RollPercentWithRule(static_cast<f64>(crit_pct), modded_crit, rng, !target_is_ally)) {
        dmg = (dmg * 3) / 2;
        out_crit = true;
    }
    if (target_is_ally && formation == FormationId::Defense) {
        dmg = ApplyPercentDelta(dmg, FormationSpec(FormationId::Defense).incoming_dmg_pct);
    }
    if (guarding) dmg = std::max<i64>(1, dmg / 2);
    const i64 base_dmg = ClampDamage(dmg, opts.vanilla_caps);
    const std::array<std::pair<StrView, f64>, 5u> dmg_params{{
        {"power", static_cast<f64>(atk.power)},
        {"defense", static_cast<f64>(def.defense)},
        {"charging", charging ? 1.0 : 0.0},
        {"guarding", guarding ? 1.0 : 0.0},
        {"critical", out_crit ? 1.0 : 0.0},
    }};
    const f64 modded_dmg =
        scripting::EvaluateBattleDamage(rules, static_cast<f64>(base_dmg), attacker, defender, "physical", dmg_params);
    const i64 final_dmg = static_cast<i64>(std::llround(modded_dmg));
    return ClampModdedDamage(final_dmg, modded_dmg != static_cast<f64>(base_dmg), opts.vanilla_caps);
}

i64 CombatResolver::RollMagicDamage(const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def,
                                    entt::entity attacker, entt::entity defender, const Ability& ability,
                                    const ElementalAffinity* affinity, const CombatOptions& opts,
                                    sim::DeterministicRng& rng, const sim::RulePipelineRegistry* rules,
                                    bool& out_crit) {
    out_crit = false;
    const i64 base = std::max<i64>(1, static_cast<i64>(ability.power) + (atk.intelligence / 2));
    const i32 elem_mod = ElementModPercent(static_cast<u16>(ability.elements), affinity);
    i64 dmg = std::max<i64>(1, (base * elem_mod) / 100);
    i32 base_crit_chance = 0;
    if (opts.spell_crit && opts.spell_crit_base_pct > 0) {
        const i32 bonus = opts.rng_mode == sim::RngMode::Modern
                              ? systems::kSpellCritModernBonusPct
                              : (opts.rng_mode == sim::RngMode::Lucky ? systems::kSpellCritLuckyBonusPct : 0);
        base_crit_chance = systems::EvalSpellCritChancePct({
            .base_pct = opts.spell_crit_base_pct,
            .caster_int = atk.intelligence,
            .target_int = def.intelligence,
            .caster_phys_crit = static_cast<i32>(std::llround(atk.crit_rate)),
            .is_party = true,
            .rng_bonus_pct = bonus,
        });
    }
    const std::array<std::pair<StrView, f64>, 3u> crit_params{{
        {"ability_id", static_cast<f64>(ability.id)},
        {"intelligence", static_cast<f64>(atk.intelligence)},
        {"element_mod", static_cast<f64>(elem_mod)},
    }};
    const f64 modded_crit = scripting::EvaluateBattleCrit(rules, static_cast<f64>(base_crit_chance), attacker, defender,
                                                          "magic", crit_params);
    if (modded_crit > kMinPct && RollPercentWithRule(static_cast<f64>(base_crit_chance), modded_crit, rng, true)) {
        dmg = systems::ApplySpellCritDamage(dmg);
        out_crit = true;
    }
    const i64 base_dmg = ClampDamage(dmg, opts.vanilla_caps);
    const std::array<std::pair<StrView, f64>, 5u> dmg_params{{
        {"ability_id", static_cast<f64>(ability.id)},
        {"ability_power", static_cast<f64>(ability.power)},
        {"intelligence", static_cast<f64>(atk.intelligence)},
        {"element_mod", static_cast<f64>(elem_mod)},
        {"critical", out_crit ? 1.0 : 0.0},
    }};
    const f64 modded_dmg =
        scripting::EvaluateBattleDamage(rules, static_cast<f64>(base_dmg), attacker, defender, "magic", dmg_params);
    const i64 final_dmg = static_cast<i64>(std::llround(modded_dmg));
    return ClampModdedDamage(final_dmg, modded_dmg != static_cast<f64>(base_dmg), opts.vanilla_caps);
}

ActionOutcome CombatResolver::ResolveAttack(entt::registry& reg, entt::entity actor, entt::entity target,
                                            FormationId formation, const CombatOptions& opts,
                                            sim::DeterministicRng& rng, sim::EventBus* bus, BattleDamageFxQueue* fx,
                                            const sim::RulePipelineRegistry* rules) {
    ActionOutcome out{.executed = true};
    if (target == entt::null || !reg.valid(target)) return out;
    const auto* atk = reg.try_get<systems::ResolvedAttributes>(actor);
    const auto* def = reg.try_get<systems::ResolvedAttributes>(target);
    if (atk == nullptr || def == nullptr) return out;

    auto* atk_flags = reg.try_get<CombatFlags>(actor);
    const bool charging = atk_flags != nullptr && atk_flags->charging;
    if (atk_flags != nullptr) atk_flags->charging = false;

    const auto* def_comb = reg.try_get<Combatant>(target);
    const bool guarding = def_comb != nullptr && def_comb->guarding;
    const bool target_is_ally = def_comb != nullptr && def_comb->is_ally;
    const u8 hits = atk_flags != nullptr ? std::max<u8>(1u, atk_flags->combo_hits) : 1u;

    for (u8 h = 0u; h < hits; ++h) {
        const i32 hit_pct = static_cast<i32>(std::clamp(atk->accuracy - def->evasion, 10.0, 100.0));
        const std::array<std::pair<StrView, f64>, 2u> hit_params{{
            {"accuracy", atk->accuracy},
            {"evasion", def->evasion},
        }};
        const f64 modded_hit =
            scripting::EvaluateBattleHit(rules, static_cast<f64>(hit_pct), actor, target, hit_params);
        const bool landed = RollPercentWithRule(static_cast<f64>(hit_pct), modded_hit, rng, !target_is_ally);
        if (!landed) {
            bool fainted = false;
            ApplyDamageAndEvents(reg, actor, target, 0, false, true, bus, fx, fainted);
            continue;
        }
        bool crit = false;
        const i64 dmg = RollPhysicalDamage(*atk, *def, actor, target, charging, guarding, formation, target_is_ally,
                                           opts, rng, rules, crit);
        bool fainted = false;
        ApplyDamageAndEvents(reg, actor, target, dmg, crit, false, bus, fx, fainted);
        out.hit = true;
        out.critical = out.critical || crit;
        out.fainted = out.fainted || fainted;
        out.total_amount += dmg;
        ++out.hits_landed;
    }

    // Authentic retail counter / Attack-formation slot 0 double reprisal.
    if (!out.fainted && out.hit) {
        const auto* def_flags = reg.try_get<CombatFlags>(target);
        if (def_flags != nullptr && def_flags->can_counter) {
            i32 chance = static_cast<i32>(def_flags->reprisal_pct);
            if (target_is_ally && formation == FormationId::Attack && def_comb != nullptr && def_comb->slot == 0u) {
                chance = std::min(100, chance * 2);
            }
            if (rng.RollPercent(chance, target_is_ally)) {
                bool ccrit = false;
                const i64 cdmg = RollPhysicalDamage(*def, *atk, target, actor, false, false, formation, !target_is_ally,
                                                    opts, rng, rules, ccrit);
                bool afainted = false;
                ApplyDamageAndEvents(reg, target, actor, cdmg, ccrit, false, bus, fx, afainted);
                out.countered = true;
            }
        }
    }
    return out;
}

ActionOutcome CombatResolver::ResolveAbility(entt::registry& reg, const GameContent* content, entt::entity actor,
                                             const CommandChoice& choice, Span<const entt::entity> allies,
                                             Span<const entt::entity> enemies, FormationId formation,
                                             const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                             BattleDamageFxQueue* fx, const sim::RulePipelineRegistry* rules) {
    (void)formation;
    ActionOutcome out{.executed = true};
    const Ability* ab = FindAbility(content, choice.action_id);
    Ability fallback{};
    fallback.id = choice.action_id;
    fallback.power = 24u;
    const Ability& ability = ab != nullptr ? *ab : fallback;

    if (auto* vitals = reg.try_get<systems::Vitals>(actor)) {
        if (vitals->ap < static_cast<i64>(ability.cost)) return out;
        vitals->ap -= static_cast<i64>(ability.cost);
    }
    if (bus != nullptr) {
        bus->Emit<SpellCast>(SpellCast{.caster = actor, .spell_id = ability.id});
    }

    const SpellTimelineDef* timeline = m_spells != nullptr ? m_spells->Find(static_cast<u16>(ability.id)) : nullptr;
    const SpellDispatchKind dispatch = timeline != nullptr ? timeline->dispatch : SpellDispatchKind::Damage;
    const auto* atk = reg.try_get<systems::ResolvedAttributes>(actor);
    if (atk == nullptr) return out;

    const bool is_ally = reg.all_of<Combatant>(actor) && reg.get<Combatant>(actor).is_ally;
    const Span<const entt::entity> target_pool =
        choice.target_all ? (is_ally ? enemies : allies) : Span<const entt::entity>{&choice.target, 1u};

    for (const entt::entity target : target_pool) {
        if (target == entt::null || !reg.valid(target)) continue;
        const auto* def = reg.try_get<systems::ResolvedAttributes>(target);
        if (def == nullptr) continue;

        if (dispatch == SpellDispatchKind::Heal || dispatch == SpellDispatchKind::Revive) {
            const bool undead = TargetIsUndead(reg, target);
            const u8 holy_rank = (undead && opts.heal_on_undead) ? 0u : 5u;
            i32 signed_heal = CalculateHealAmount(static_cast<u8>(std::min<u32>(ability.power, 255u)),
                                                  static_cast<u16>(std::min<i64>(atk->intelligence, 65535)), holy_rank);
            if (undead && opts.heal_on_undead) {
                signed_heal = std::max<i32>(1, std::abs(signed_heal));
                out.undead_reversed = true;
            } else {
                signed_heal = -std::max<i32>(1, std::abs(signed_heal));
                out.healed = true;
            }
            bool fainted = false;
            ApplyDamageAndEvents(reg, actor, target, signed_heal, false, false, bus, fx, fainted);
            out.hit = true;
            out.fainted = out.fainted || fainted;
            out.total_amount += std::abs(signed_heal);
            ++out.hits_landed;
            continue;
        }

        bool crit = false;
        const auto* elem = reg.try_get<ElementalAffinity>(target);
        const i64 dmg = RollMagicDamage(*atk, *def, actor, target, ability, elem, opts, rng, rules, crit);
        bool fainted = false;
        ApplyDamageAndEvents(reg, actor, target, dmg, crit, false, bus, fx, fainted);
        out.hit = true;
        out.critical = out.critical || crit;
        out.fainted = out.fainted || fainted;
        out.total_amount += dmg;
        ++out.hits_landed;
        if (dispatch == SpellDispatchKind::DrainHp) {
            bool dummy = false;
            ApplyDamageAndEvents(reg, actor, actor, -dmg, false, false, bus, fx, dummy);
        }
    }
    return out;
}

ActionOutcome CombatResolver::ResolveItem(entt::registry& reg, const GameContent* content, entt::entity actor,
                                          const CommandChoice& choice, const CombatOptions& opts, sim::EventBus* bus,
                                          BattleDamageFxQueue* fx) {
    (void)opts;
    ActionOutcome out{.executed = true, .hit = true};
    const Item* item = FindItem(content, choice.action_id);
    const i64 heal = item != nullptr && item->magnitude > 0u ? static_cast<i64>(item->magnitude) : 50;
    const entt::entity target = choice.target != entt::null ? choice.target : actor;
    bool fainted = false;
    ApplyDamageAndEvents(reg, actor, target, -heal, false, false, bus, fx, fainted);
    out.healed = true;
    out.total_amount = heal;
    out.hits_landed = 1u;
    return out;
}

ObserveOutcome CombatResolver::AttemptObserveLearn(entt::registry& reg, entt::entity observer, const Ability& ability,
                                                   bool is_peco, const CombatOptions& opts,
                                                   sim::DeterministicRng& rng) {
    ObserveOutcome out{.attempted = true, .skill_id = ability.id};
    const LearnEligibility elig = BossAi::CheckLearnEligibility(ability, is_peco);
    if (!elig.learnable) return out;
    out.odds_out_of_256 = elig.odds_out_of_256;

    bool learned = false;
    if (opts.rng_mode == sim::RngMode::Original) {
        learned = rng.Range(0u, 255u) < elig.odds_out_of_256;
    } else {
        m_observe_pity.base_chance = std::max(10, static_cast<i32>((elig.odds_out_of_256 * 100u) / 256u));
        m_observe_pity.step = 20;
        m_observe_pity.ceiling = 100;
        m_observe_pity.max_misses = 4u;
        learned = rng.RollWithPity(m_observe_pity, true);
    }
    if (learned) {
        auto& book = reg.get_or_emplace<SkillBook>(observer);
        (void)book.AddSkill(ability.id);
        out.learned = true;
    }
    return out;
}

StealOutcome CombatResolver::AttemptSteal(const Enemy& enemy, const CombatOptions& opts, sim::DeterministicRng& rng) {
    StealOutcome out{.attempted = true};
    if (enemy.steal.id == 0u || enemy.steal.rate == 0u) return out;
    const auto profile = systems::EvalDragonTrialProfile(opts.dragon_trial);
    const i32 pct = std::clamp<i32>(static_cast<i32>(enemy.steal.rate) + profile.rate_bonus_pct, 1, 100);
    if (rng.RollPercent(pct, true)) {
        out.succeeded = true;
        out.item_id = enemy.steal.id;
        out.category = enemy.steal.category;
    }
    return out;
}

EscapeOutcome CombatResolver::AttemptEscape(const entt::registry& reg, Span<const entt::entity> allies,
                                            Span<const entt::entity> enemies, u8 attempt_number, bool is_scripted,
                                            bool preemptive, const CombatOptions& opts, sim::DeterministicRng& rng,
                                            sim::PityAccumulator& escape_pity, const sim::RulePipelineRegistry* rules) {
    EscapeOutcome out{.attempted = true};
    if (is_scripted) return out;
    if (attempt_number >= kDefaultEscapeBaseAttemptLimit || preemptive) {
        out.escaped = true;
        out.chance = 100u;
        return out;
    }
    const i64 party_agi = AvgTeamAgility(reg, allies);
    const i64 enemy_agi = AvgTeamAgility(reg, enemies);
    const i32 diff = static_cast<i32>(std::clamp<i64>(party_agi - enemy_agi, -1000, 1000));
    const bool low_hp = TeamLowHp(reg, allies);
    const u8 base_chance64 = BattleEscapeChance(diff, attempt_number, low_hp);
    const std::array<std::pair<StrView, f64>, 5u> esc_params{{
        {"attempt", static_cast<f64>(attempt_number)},
        {"party_agi", static_cast<f64>(party_agi)},
        {"enemy_agi", static_cast<f64>(enemy_agi)},
        {"low_hp", low_hp ? 1.0 : 0.0},
        {"modern", opts.rng_mode == sim::RngMode::Original ? 0.0 : 1.0},
    }};
    const f64 modded = scripting::EvaluateBattleEscape(rules, static_cast<f64>(base_chance64), esc_params);
    const bool changed = modded != static_cast<f64>(base_chance64);
    const i64 clamped_chance = std::clamp<i64>(static_cast<i64>(std::llround(modded)), 0, kMaxEscapeChance64Int);
    const u8 chance64 = static_cast<u8>(clamped_chance);
    out.chance = chance64;
    if (changed && modded <= 0.0) {
        out.escaped = false;
        return out;
    }
    if (changed && modded >= kMaxEscapeChance64) {
        out.escaped = true;
        return out;
    }
    if (opts.rng_mode == sim::RngMode::Original) {
        out.escaped = rng.Range(0u, 63u) <= chance64;
    } else {
        escape_pity.base_chance = std::clamp<i32>(
            (static_cast<i32>(chance64) * kEscapePctScale) / static_cast<i32>(kMaxEscapeChance64Int), 25, 95);
        escape_pity.step = 20;
        escape_pity.ceiling = 100;
        escape_pity.max_misses = 3u;
        out.escaped = rng.RollWithPity(escape_pity, true);
    }
    return out;
}

ExamineReport CombatResolver::BuildExamineReport(const entt::registry& reg, const Enemy* enemy_def,
                                                 entt::entity target) noexcept {
    ExamineReport r{};
    if (target == entt::null || !reg.valid(target)) return r;
    r.valid = true;
    r.target = target;
    if (enemy_def != nullptr) {
        r.name = enemy_def->name;
        r.level = static_cast<i64>(enemy_def->level);
        r.drop = enemy_def->drop;
        r.steal = enemy_def->steal;
    }
    if (const auto* v = reg.try_get<systems::Vitals>(target)) {
        r.hp = v->hp;
        r.ap = v->ap;
    }
    if (const auto* stats = reg.try_get<systems::ResolvedAttributes>(target)) {
        r.max_hp = stats->max_hp;
        r.max_ap = stats->max_ap;
        if (r.level <= 1) r.level = stats->level;
    }
    if (const auto* aff = reg.try_get<ElementalAffinity>(target)) r.resistances = aff->resistance;
    return r;
}

ActionOutcome CombatResolver::ResolveAction(entt::registry& reg, const GameContent* content, entt::entity actor,
                                            const CommandChoice& choice, Span<const entt::entity> allies,
                                            Span<const entt::entity> enemies, FormationId formation, u8 escape_attempts,
                                            bool is_scripted, const CombatOptions& opts, sim::DeterministicRng& rng,
                                            sim::EventBus* bus, BattleDamageFxQueue* fx,
                                            const sim::RulePipelineRegistry* rules) {
    if (actor == entt::null || !reg.valid(actor)) return {};
    if (bus != nullptr) {
        bus->Emit<ActionExecuted>(ActionExecuted{.actor = actor, .action_id = choice.action_id});
    }
    if (auto* comb = reg.try_get<Combatant>(actor)) {
        comb->guarding = choice.kind == ActionKind::Defend;
        comb->observing = choice.kind == ActionKind::Observe;
    }

    switch (choice.kind) {
    case ActionKind::Attack:
        return ResolveAttack(reg, actor, choice.target, formation, opts, rng, bus, fx, rules);
    case ActionKind::Ability:
    case ActionKind::Dragon:
        return ResolveAbility(reg, content, actor, choice, allies, enemies, formation, opts, rng, bus, fx, rules);
    case ActionKind::Item:
        return ResolveItem(reg, content, actor, choice, opts, bus, fx);
    case ActionKind::Defend:
        return ActionOutcome{.executed = true};
    case ActionKind::Observe: {
        ActionOutcome out{.executed = true};
        if (const auto* flags = reg.try_get<CombatFlags>(actor); flags != nullptr && flags->last_observed_skill != 0u) {
            if (const Ability* ab = FindAbility(content, flags->last_observed_skill)) {
                out.observe = AttemptObserveLearn(reg, actor, *ab, flags->character_id == 6u, opts, rng);
            }
        }
        return out;
    }
    case ActionKind::Charge:
        reg.get_or_emplace<CombatFlags>(actor).charging = true;
        return ActionOutcome{.executed = true};
    case ActionKind::Examine: {
        const auto* target_comb = reg.try_get<Combatant>(choice.target);
        const Enemy* enemy_def = target_comb != nullptr ? FindEnemyDef(content, target_comb->enemy_id) : nullptr;
        return ActionOutcome{.executed = true, .examine = BuildExamineReport(reg, enemy_def, choice.target)};
    }
    case ActionKind::Escape: {
        sim::PityAccumulator pity{};
        return ActionOutcome{
            .executed = true,
            .escape = AttemptEscape(reg, allies, enemies, escape_attempts, is_scripted, false, opts, rng, pity, rules)};
    }
    case ActionKind::None:
        return {};
    }
    return {};
}

RewardSummary CombatResolver::AwardVictory(entt::registry& reg, const sim::PrototypeDb& catalog,
                                           Span<const Enemy> defeated_enemies, Span<const entt::entity> party_entities,
                                           Span<const StrView> party_slugs, const CombatOptions& opts,
                                           sim::DeterministicRng& rng, sim::EventBus* bus,
                                           const sim::RulePipelineRegistry* rules) const {
    RewardSummary out{};
    const auto trial = systems::EvalDragonTrialProfile(opts.dragon_trial);
    for (const Enemy& e : defeated_enemies) {
        out.total_xp += static_cast<i64>(std::llround(static_cast<f64>(std::max(0, e.xp)) * trial.exp_mul));
        out.total_zenny += static_cast<i64>(std::llround(static_cast<f64>(std::max(0, e.money)) * trial.zenny_mul));
        if (e.drop.id != 0u && e.drop.rate > 0u) {
            const i32 pct = std::clamp<i32>(static_cast<i32>(e.drop.rate) + trial.rate_bonus_pct, 1, 100);
            if (rng.RollPercent(pct, true)) out.drops.push_back({e.drop.id, e.drop.category});
        }
    }
    const std::array<std::pair<StrView, f64>, 2u> reward_params{{
        {"enemy_count", static_cast<f64>(defeated_enemies.size())},
        {"dragon_trial", static_cast<f64>(opts.dragon_trial)},
    }};
    out.total_xp = std::max<i64>(0, static_cast<i64>(std::llround(scripting::EvaluateBattleExp(
                                        rules, static_cast<f64>(out.total_xp), entt::null, reward_params))));
    out.total_zenny = std::max<i64>(0, static_cast<i64>(std::llround(scripting::EvaluateBattleZenny(
                                           rules, static_cast<f64>(out.total_zenny), reward_params))));

    if (m_growth != nullptr) {
        const GrowthConfig gcfg{
            .vanilla_caps = opts.vanilla_caps,
            .dragon_trial = opts.dragon_trial,
            .exp_scale = opts.xp_scale,
        };
        for (usize i = 0u; i < party_entities.size(); ++i) {
            const entt::entity member = party_entities[i];
            if (member == entt::null || !reg.valid(member)) continue;
            const StrView slug = i < party_slugs.size() ? party_slugs[i] : StrView{"ryu"};
            out.level_ups.push_back(m_growth->GrantExp(reg, catalog, member, slug, out.total_xp, gcfg, bus, rules));
        }
    }
    return out;
}

i64 CombatResolver::ApplyPoisonTick(entt::registry& reg, entt::entity actor, sim::EventBus* bus,
                                    BattleDamageFxQueue* fx, const sim::RulePipelineRegistry* rules) {
    if (actor == entt::null || !reg.valid(actor)) return 0;
    auto* vitals = reg.try_get<systems::Vitals>(actor);
    if (vitals == nullptr || !vitals->Alive()) return 0;
    const i64 base_dmg = std::max<i64>(1, BattlePoisonDamage(vitals->hp));
    const f64 modded = scripting::EvaluateBattleDamage(rules, static_cast<f64>(base_dmg), entt::null, actor, "poison");
    const i64 dmg = std::max<i64>(0, static_cast<i64>(std::llround(modded)));
    vitals->hp = std::max<i64>(0, vitals->hp - dmg);
    SpawnPopup(fx, reg, actor, dmg, DamagePopupKind::Damage);
    if (bus != nullptr) {
        bus->Emit<DamageDealt>(DamageDealt{.attacker = entt::null, .defender = actor, .amount = dmg});
        if (!vitals->Alive()) {
            const bool is_ally = reg.all_of<Combatant>(actor) && reg.get<Combatant>(actor).is_ally;
            bus->Emit<CombatantFainted>(CombatantFainted{.actor = actor, .is_ally = is_ally});
        }
    }
    return dmg;
}

} // namespace bof3
