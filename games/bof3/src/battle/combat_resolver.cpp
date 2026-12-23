#include "combat_resolver.hpp"

#include <bof3/bmagic_rules.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/rpg_formulas.hpp>
#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/world_tier.hpp>

#include "scripting/formula_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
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
constexpr i32 kLuckyCritBonusPct = 3;
constexpr i32 kMaxRetailStat = 32767;
constexpr i32 kMaxRetailElemRank = 255;
constexpr u32 kMaxRetailElemPower = 255u;
constexpr i64 kMaxRetailInt = 65535;
constexpr i64 kMaxAgiDiff = 1000;
constexpr i64 kCritBonusDiv = 4;
constexpr i64 kApDrainDiv = 4;
constexpr i64 kFallbackItemHeal = 50;
constexpr u32 kFallbackAbilityPower = 24u;
constexpr u8 kHolyResistIndex = 5u;
constexpr u8 kHolyNeutralRank = 5u;
constexpr u32 kPecoCharId = 6u;
constexpr u32 kReiCharId = 4u;
constexpr i64 kPercentFull = 100;
constexpr i64 kDefaultAgility = 10;
constexpr f64 kDefaultLeadAgility = 10.0;
constexpr f64 kMinHitPct = 10.0;
constexpr u32 kBaseDamageRollMax = 7u;
constexpr u32 kMaxEscapeRoll = 63u;
constexpr u32 kMaxByteRoll = 255u;
constexpr i32 kObserveMinBasePct = 10;
constexpr i32 kObservePityStep = 20;
constexpr i32 kObservePityCeiling = 100;
constexpr u32 kObservePityMaxMisses = 4u;
constexpr i32 kEscapeMinBasePct = 25;
constexpr i32 kEscapeMaxBasePct = 95;
constexpr i32 kEscapePityStep = 20;
constexpr i32 kEscapePityCeiling = 100;
constexpr u32 kEscapePityMaxMisses = 3u;
constexpr i64 kBuffPercentDelta = 25;
constexpr i64 kDebuffPercentDelta = -25;
constexpr i64 kLastResortPowerPct = 100;
constexpr i64 kLastResortDefensePct = -50;
constexpr f64 kBuffDefaultPct = 20.0;
constexpr u32 kSpellClearStatusMask =
    static_cast<u32>(kBattleStatusParalyzed | kBattleStatusBlind | kBattleStatusConfused | kBattleStatusSleeping |
                     kBattleStatusPoisoned);
constexpr u16 kMaxRandomStyle = 1u;

// Verified byte-for-byte against bof3-decomp origin/enhanced:src/overlays/battle/battle/03/battle_data.c.
constexpr auto kRetailDamageBandDivisors =
    std::to_array<u8>({0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x0Eu, 0x0Fu, 0x10u, 0x12u, 0x14u});
constexpr auto kRetailDamageMultipliers = std::to_array<i32>({218, 230, 243, 256, 269, 282, 294, 307});

// All 6 retail BOF3 formations verified against bof3-decomp origin/enhanced:
//   src/overlays/battle/battle/15/battle_party_rescale.c (Battle_ApplyFormationStats)
//   src/overlays/battle/battle/03/battle_damage.c (Defense -25% incoming dmg)
//   src/overlays/battle/battle/03/battle_data.c (s_BattleFullPartyTargetWeights)
//   src/engine/actor/task/actor_owner_run.c (g_FormationPartyOffsets)
constexpr std::array<FormationLayout3D, battle::kFormationCount> kFormations{{
    {.offset_x = {0.0f, 0.0f, 0.0f}, .offset_z = {-1.2f, 0.0f, 1.2f}, .target_weights = {6u, 6u, 4u}},
    {.offset_x = {1.0f, -0.5f, -0.5f},
     .offset_z = {0.0f, -1.0f, 1.0f},
     .target_weights = {10u, 3u, 3u},
     .slot0_pwr_pct = 50,
     .slot0_def_pct = -25,
     .double_slot0_reprisal = true},
    {.offset_x = {-0.8f, 0.8f, 0.0f},
     .offset_z = {-1.0f, -1.0f, 1.0f},
     .target_weights = {6u, 5u, 5u},
     .party_agl_pct = -25,
     .incoming_dmg_pct = -25},
    {.offset_x = {-1.0f, 0.0f, 1.0f},
     .offset_z = {-0.8f, 0.0f, 0.8f},
     .target_weights = {8u, 5u, 3u},
     .party_def_pct = -50,
     .chain_slot0_agility = true},
    {.offset_x = {0.8f, 0.8f, -1.0f},
     .offset_z = {-1.0f, 1.0f, 0.0f},
     .target_weights = {6u, 6u, 4u},
     .slot2_int_pct = 50,
     .front_int_pct = -25},
    {.offset_x = {-1.2f, -0.4f, 0.8f}, .offset_z = {0.0f, 0.8f, -1.0f}, .target_weights = {8u, 5u, 3u}},
}};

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

[[nodiscard]] i64 ClampDamage(i64 dmg, bool vanilla_caps) noexcept {
    const i64 positive = std::max<i64>(1, dmg);
    return vanilla_caps ? std::min(positive, kVanillaDamageCap) : positive;
}

[[nodiscard]] DamagePopupKind ChoosePopupKind(bool missed, bool healed, bool critical) noexcept {
    if (missed) return DamagePopupKind::Miss;
    if (healed) return DamagePopupKind::Heal;
    if (critical) return DamagePopupKind::Crit;
    return DamagePopupKind::Damage;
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

[[nodiscard]] i32 ElementModPercent(u16 elements, const ElementalAffinity* aff) noexcept {
    if (aff == nullptr || (elements & kBattleElementMask) == 0u) return static_cast<i32>(kPercentFull);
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
        sum += r != nullptr ? r->agility : kDefaultAgility;
        ++count;
    }
    return count > 0 ? (sum / count) : kDefaultAgility;
}

[[nodiscard]] u32 ComputePartyDefenseAvg(const entt::registry& reg, Span<const entt::entity> allies,
                                         i64 target_defense) noexcept {
    i64 total = 0;
    i64 count = 0;
    for (const entt::entity e : allies) {
        if (e == entt::null || !reg.valid(e)) continue;
        const auto* r = reg.try_get<systems::ResolvedAttributes>(e);
        if (r == nullptr) continue;
        total += r->defense;
        ++count;
    }
    if (count == 0) return static_cast<u32>(std::max<i64>(0, target_defense / 2));
    const i64 avg = total / count;
    return static_cast<u32>(std::max<i64>(0, (avg + target_defense) / 2));
}

[[nodiscard]] bool TeamLowHp(const entt::registry& reg, Span<const entt::entity> team) noexcept {
    return std::ranges::any_of(team, [&reg](entt::entity e) {
        if (e == entt::null || !reg.valid(e)) return false;
        const auto* v = reg.try_get<systems::Vitals>(e);
        const auto* r = reg.try_get<systems::ResolvedAttributes>(e);
        return v != nullptr && r != nullptr && v->Alive() && v->hp * kLowHpThresholdDiv <= r->max_hp;
    });
}

void AttachPercentStatMod(entt::registry& reg, entt::entity e, core::StrID source, systems::StatKind stat, f64 pct) {
    if (e == entt::null || !reg.valid(e) || pct == 0.0) return;
    systems::AttachModifier(
        reg, e,
        systems::StatModifier{.source_id = source, .stat = stat, .op = systems::ModifierOp::PercentAdd, .value = pct});
}

void ApplyChainFormationBonuses(entt::registry& reg, Span<const entt::entity> party_slots,
                                const FormationLayout3D& spec, core::StrID source) {
    if (party_slots.empty()) return;
    const auto* lead = reg.try_get<systems::BaseAttributes>(party_slots[0]);
    const f64 lead_agi = lead != nullptr ? static_cast<f64>(lead->agility) : kDefaultLeadAgility;
    for (const entt::entity e : party_slots) {
        if (e == entt::null || !reg.valid(e)) continue;
        AttachPercentStatMod(reg, e, source, systems::StatKind::Defense, spec.party_def_pct);
        systems::AttachModifier(reg, e,
                                systems::StatModifier{.source_id = source,
                                                      .stat = systems::StatKind::Agility,
                                                      .op = systems::ModifierOp::Override,
                                                      .value = lead_agi});
    }
}

void ApplyMagicFormationBonuses(entt::registry& reg, Span<const entt::entity> party_slots,
                                const FormationLayout3D& spec, core::StrID source) {
    if (!party_slots.empty()) {
        AttachPercentStatMod(reg, party_slots[0], source, systems::StatKind::Intelligence, spec.front_int_pct);
    }
    if (party_slots.size() >= 2u) {
        AttachPercentStatMod(reg, party_slots[1], source, systems::StatKind::Intelligence, spec.front_int_pct);
    }
    constexpr usize kMagicBackSlotCount = 3u;
    if (party_slots.size() >= kMagicBackSlotCount) {
        AttachPercentStatMod(reg, party_slots[2], source, systems::StatKind::Intelligence, spec.slot2_int_pct);
    }
}

void ApplyBuffEffect(entt::registry& reg, entt::entity target, const SpellTimelineDef* timeline) {
    const core::StrID source = "bof3.spell.buff"_id;
    const SpellBridgeKind bridge = timeline != nullptr ? timeline->bmagic_bridge : SpellBridgeKind::None;
    switch (bridge) {
    case SpellBridgeKind::BuffCelerity:
        AttachPercentStatMod(reg, target, source, systems::StatKind::Agility, static_cast<f64>(kBuffPercentDelta));
        break;
    case SpellBridgeKind::BuffSteroids:
        AttachPercentStatMod(reg, target, source, systems::StatKind::Power, static_cast<f64>(kBuffPercentDelta));
        break;
    case SpellBridgeKind::BuffLastResort:
        AttachPercentStatMod(reg, target, source, systems::StatKind::Power, static_cast<f64>(kLastResortPowerPct));
        AttachPercentStatMod(reg, target, source, systems::StatKind::Defense, static_cast<f64>(kLastResortDefensePct));
        break;
    default:
        AttachPercentStatMod(reg, target, source, systems::StatKind::Defense, kBuffDefaultPct);
        break;
    }
    systems::MarkStatsDirty(reg, target);
    (void)systems::ResolveDirtyStats(reg);
}

void ApplyDebuffEffect(entt::registry& reg, entt::entity target) {
    const core::StrID source = "bof3.spell.debuff"_id;
    const f64 delta = static_cast<f64>(kDebuffPercentDelta);
    AttachPercentStatMod(reg, target, source, systems::StatKind::Power, delta);
    AttachPercentStatMod(reg, target, source, systems::StatKind::Defense, delta);
    AttachPercentStatMod(reg, target, source, systems::StatKind::Agility, delta);
    AttachPercentStatMod(reg, target, source, systems::StatKind::Intelligence, delta);
    systems::MarkStatsDirty(reg, target);
    (void)systems::ResolveDirtyStats(reg);
}

bool ApplyStatusEffect(entt::registry& reg, entt::entity target, const SpellTimelineDef* timeline) noexcept {
    if (timeline == nullptr || timeline->default_status_bit == 0u) return false;
    auto& st = reg.get_or_emplace<StatusAilments>(target);
    const u32 bit = u32{1u} << timeline->default_status_bit;
    st.mask |= bit;
    return true;
}

void WakeReactiveStatuses(entt::registry& reg, entt::entity target, u16 status_mask) noexcept {
    auto* st = reg.try_get<StatusAilments>(target);
    if (st == nullptr) return;
    if ((status_mask & kBattleStatusSleeping) != 0u) st->mask &= ~static_cast<u32>(kBattleStatusSleeping);
    if ((status_mask & kBattleStatusConfused) != 0u) st->mask &= ~static_cast<u32>(kBattleStatusConfused);
}

[[nodiscard]] i32 SpellCritRngBonus(sim::RngMode mode) noexcept {
    if (mode == sim::RngMode::Modern) return systems::kSpellCritModernBonusPct;
    if (mode == sim::RngMode::Lucky) return systems::kSpellCritLuckyBonusPct;
    return 0;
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

const Enemy* CombatResolver::FindEnemyDef(const GameContent* content, const FieldMap* active_field, u32 id) noexcept {
    if (active_field != nullptr) {
        for (const Enemy& e : active_field->units) {
            if (e.id == id) return &e;
        }
    }
    if (content == nullptr) return nullptr;
    for (const Enemy& e : content->enemy_catalog) {
        if (e.id == id) return &e;
    }
    for (const FieldMap& area : content->areas) {
        for (const Enemy& e : area.units) {
            if (e.id == id) return &e;
        }
    }
    return nullptr;
}

void CombatResolver::ApplyFormationBonuses(entt::registry& reg, Span<const entt::entity> party_slots, FormationId id) {
    const FormationLayout3D& spec = FormationSpec(id);
    const core::StrID formation_source = "bof3.formation"_id;
    for (const entt::entity e : party_slots) {
        if (e != entt::null && reg.valid(e)) systems::DetachModifiersBySource(reg, e, formation_source);
    }

    switch (id) {
    case FormationId::Attack:
        if (!party_slots.empty()) {
            AttachPercentStatMod(reg, party_slots[0], formation_source, systems::StatKind::Power, spec.slot0_pwr_pct);
            AttachPercentStatMod(reg, party_slots[0], formation_source, systems::StatKind::Defense, spec.slot0_def_pct);
        }
        break;
    case FormationId::Defense:
        for (const entt::entity e : party_slots) {
            AttachPercentStatMod(reg, e, formation_source, systems::StatKind::Agility, spec.party_agl_pct);
        }
        break;
    case FormationId::Chain:
        ApplyChainFormationBonuses(reg, party_slots, spec, formation_source);
        break;
    case FormationId::Magic:
        ApplyMagicFormationBonuses(reg, party_slots, spec, formation_source);
        break;
    case FormationId::Normal:
    case FormationId::Refuge:
        break;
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
    SpawnPopup(fx, reg, defender, mag, ChoosePopupKind(missed, healed, critical));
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

i32 CombatResolver::ComputePhysicalBaseDamage(const PhysicalRollContext& ctx, i32 raw_power, i32 raw_def, i32 low_roll,
                                              sim::DeterministicRng& rng) const noexcept {
    if (ctx.atk.power > kMaxRetailStat || ctx.def.defense > kMaxRetailStat) {
        const i64 wide_base = ctx.atk_flags.skip_def_reduction ? ctx.atk.power : (ctx.atk.power - ctx.def.defense / 2);
        return static_cast<i32>(std::clamp<i64>(wide_base, 1, kMaxRetailStat));
    }
    if (ctx.target_is_ally) {
        return m_damage_rules.party_base_damage(BattlePartyBaseDamageInput{
            .power = raw_power,
            .defense = raw_def,
            .party_defense = ctx.party_defense,
            .skip_reduction = ctx.atk_flags.skip_def_reduction,
            .attacker_level = static_cast<i32>(std::clamp<i64>(ctx.atk.level, 1, kMaxRetailStat)),
            .band_divisors = kRetailDamageBandDivisors,
            .random_style = static_cast<i32>(rng.Range(0u, kMaxRandomStyle)),
            .random_low = low_roll,
        });
    }
    return m_damage_rules.base_damage(BattleBaseDamageInput{
        .power = raw_power,
        .defense = raw_def,
        .skip_reduction = ctx.atk_flags.skip_def_reduction,
        .random_low = low_roll,
    });
}

[[nodiscard]] i32 FinalizePhysicalMitigation(const BattleDamage& rules, i32 dmg, bool target_is_ally,
                                             FormationId formation, u16 target_status, bool critical,
                                             bool guarding) noexcept {
    if (target_is_ally && formation == FormationId::Defense) dmg = rules.formation_damage(dmg);
    if ((target_status & kBattleStatusPoisoned) != 0u) dmg = rules.poison_reduction(dmg);
    dmg = rules.status_minimum_damage(BattleStatusDamageInput{.damage = dmg, .status = target_status});
    dmg = rules.critical_minimum_damage(BattleMinimumDamageInput{.damage = dmg, .raises = critical});
    return guarding ? std::max<i32>(1, dmg / 2) : dmg;
}

i64 CombatResolver::RollPhysicalDamage(const PhysicalRollContext& ctx, const CombatOptions& opts,
                                       sim::DeterministicRng& rng, const sim::RulePipelineRegistry* rules,
                                       bool& out_crit) const {
    out_crit = false;
    const auto low_roll = static_cast<i32>(rng.Range(0u, 1u));
    const auto raw_power = static_cast<i32>(std::clamp<i64>(ctx.atk.power, 1, kMaxRetailStat));
    const auto raw_def = static_cast<i32>(std::clamp<i64>(ctx.def.defense, 0, kMaxRetailStat));
    const i32 base_raw = ComputePhysicalBaseDamage(ctx, raw_power, raw_def, low_roll, rng);

    const i32 mult = kRetailDamageMultipliers[static_cast<usize>(rng.Range(0u, kBaseDamageRollMax))];
    i32 dmg = m_damage_rules.scale_damage(BattleScaleDamageInput{
        .damage = base_raw,
        .multiplier = mult,
        .elements = 0u,
        .element_modifier = static_cast<i32>(kPercentFull),
        .holy_rate = static_cast<i32>(kPercentFull),
    });
    dmg = m_damage_rules.family_damage(BattleFamilyDamageInput{
        .damage = dmg,
        .demon_weapon = ctx.atk_flags.demon_weapon,
        .demon_target = ctx.def_flags.demon_target,
        .dragon_weapon = ctx.atk_flags.dragon_weapon,
        .dragon_target = ctx.def_flags.dragon_target,
    });
    if (ctx.charging) dmg *= 2;

    const i32 crit_pct = std::max(kPhysicalCritBasePct, static_cast<i32>(std::llround(ctx.atk.crit_rate))) +
                         (opts.rng_mode == sim::RngMode::Lucky ? kLuckyCritBonusPct : 0);
    const auto crit_params = std::to_array<std::pair<StrView, f64>>({
        {"power", static_cast<f64>(ctx.atk.power)},
        {"defense", static_cast<f64>(ctx.def.defense)},
        {"target_is_ally", ctx.target_is_ally ? 1.0 : 0.0},
    });
    const f64 modded_crit = scripting::EvaluateBattleCrit(rules, static_cast<f64>(crit_pct), ctx.attacker, ctx.defender,
                                                          "physical", crit_params);
    if (RollPercentWithRule(static_cast<f64>(crit_pct), modded_crit, rng, !ctx.target_is_ally)) {
        const i32 crit_bonus =
            m_damage_rules.base_damage({raw_power, raw_def, true, low_roll}) / static_cast<i32>(kCritBonusDiv);
        dmg = m_damage_rules.critical_damage(BattleCriticalInput{.damage = dmg, .bonus = crit_bonus});
        out_crit = true;
    }
    dmg = FinalizePhysicalMitigation(m_damage_rules, dmg, ctx.target_is_ally, ctx.formation, ctx.target_status,
                                     out_crit, ctx.guarding);
    dmg = m_damage_rules.immune_damage(BattleImmuneInput{.damage = dmg, .immune = ctx.def_flags.damage_immune});
    if (ctx.def_flags.damage_immune) return 0;

    const i64 base_dmg = ClampDamage(static_cast<i64>(dmg), opts.vanilla_caps);
    const auto dmg_params = std::to_array<std::pair<StrView, f64>>({
        {"power", static_cast<f64>(ctx.atk.power)},
        {"defense", static_cast<f64>(ctx.def.defense)},
        {"charging", ctx.charging ? 1.0 : 0.0},
        {"guarding", ctx.guarding ? 1.0 : 0.0},
        {"critical", out_crit ? 1.0 : 0.0},
    });
    const f64 modded_dmg = scripting::EvaluateBattleDamage(rules, static_cast<f64>(base_dmg), ctx.attacker,
                                                           ctx.defender, "physical", dmg_params);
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
    i64 dmg = std::max<i64>(1, (base * elem_mod) / kPercentFull);
    i32 base_crit_chance = 0;
    if (opts.spell_crit && opts.spell_crit_base_pct > 0) {
        base_crit_chance = systems::EvalSpellCritChancePct({
            .base_pct = opts.spell_crit_base_pct,
            .caster_int = atk.intelligence,
            .target_int = def.intelligence,
            .caster_phys_crit = static_cast<i32>(std::llround(atk.crit_rate)),
            .is_party = true,
            .rng_bonus_pct = SpellCritRngBonus(opts.rng_mode),
        });
    }
    const auto crit_params = std::to_array<std::pair<StrView, f64>>({
        {"ability_id", static_cast<f64>(ability.id)},
        {"intelligence", static_cast<f64>(atk.intelligence)},
        {"element_mod", static_cast<f64>(elem_mod)},
    });
    const f64 modded_crit = scripting::EvaluateBattleCrit(rules, static_cast<f64>(base_crit_chance), attacker, defender,
                                                          "magic", crit_params);
    if (modded_crit > kMinPct && RollPercentWithRule(static_cast<f64>(base_crit_chance), modded_crit, rng, true)) {
        dmg = systems::ApplySpellCritDamage(dmg);
        out_crit = true;
    }
    const i64 base_dmg = ClampDamage(dmg, opts.vanilla_caps);
    const auto dmg_params = std::to_array<std::pair<StrView, f64>>({
        {"ability_id", static_cast<f64>(ability.id)},
        {"ability_power", static_cast<f64>(ability.power)},
        {"intelligence", static_cast<f64>(atk.intelligence)},
        {"element_mod", static_cast<f64>(elem_mod)},
        {"critical", out_crit ? 1.0 : 0.0},
    });
    const f64 modded_dmg =
        scripting::EvaluateBattleDamage(rules, static_cast<f64>(base_dmg), attacker, defender, "magic", dmg_params);
    const i64 final_dmg = static_cast<i64>(std::llround(modded_dmg));
    return ClampModdedDamage(final_dmg, modded_dmg != static_cast<f64>(base_dmg), opts.vanilla_caps);
}

bool CombatResolver::ResolveSingleAttackHit(entt::registry& reg, entt::entity actor, entt::entity target,
                                            const systems::ResolvedAttributes& atk,
                                            const systems::ResolvedAttributes& def, u32 party_defense, bool charging,
                                            bool guarding, FormationId formation, bool target_is_ally,
                                            const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                            BattleDamageFxQueue* fx, const sim::RulePipelineRegistry* rules,
                                            ActionOutcome& out) const {
    const auto* st = reg.try_get<StatusAilments>(target);
    const auto target_status = static_cast<u16>(st != nullptr ? st->mask : 0u);
    const bool status_blocks = m_damage_rules.status_blocks_hit(target_status);

    bool landed = status_blocks;
    if (!status_blocks) {
        const i32 hit_pct = static_cast<i32>(std::clamp(atk.accuracy - def.evasion, kMinHitPct, kMaxPct));
        const auto hit_params = std::to_array<std::pair<StrView, f64>>({
            {"accuracy", atk.accuracy},
            {"evasion", def.evasion},
        });
        const f64 modded_hit =
            scripting::EvaluateBattleHit(rules, static_cast<f64>(hit_pct), actor, target, hit_params);
        landed = RollPercentWithRule(static_cast<f64>(hit_pct), modded_hit, rng, !target_is_ally);
    }
    if (!landed) {
        bool fainted = false;
        ApplyDamageAndEvents(reg, actor, target, 0, false, true, bus, fx, fainted);
        return false;
    }

    if (status_blocks) WakeReactiveStatuses(reg, target, target_status);
    const auto* atk_flags_ptr = reg.try_get<CombatFlags>(actor);
    const auto* def_flags_ptr = reg.try_get<CombatFlags>(target);
    bool crit = false;
    const PhysicalRollContext roll_ctx{
        .atk = atk,
        .def = def,
        .attacker = actor,
        .defender = target,
        .party_defense = party_defense,
        .target_status = target_status,
        .charging = charging,
        .guarding = guarding,
        .formation = formation,
        .target_is_ally = target_is_ally,
        .atk_flags = atk_flags_ptr != nullptr ? *atk_flags_ptr : CombatFlags{},
        .def_flags = def_flags_ptr != nullptr ? *def_flags_ptr : CombatFlags{},
    };
    const i64 dmg = RollPhysicalDamage(roll_ctx, opts, rng, rules, crit);
    bool fainted = false;
    ApplyDamageAndEvents(reg, actor, target, dmg, crit, false, bus, fx, fainted);
    out.hit = true;
    out.critical = out.critical || crit;
    out.fainted = out.fainted || fainted;
    out.total_amount += dmg;
    ++out.hits_landed;
    return true;
}

void CombatResolver::TryResolveCounter(entt::registry& reg, entt::entity actor, entt::entity target,
                                       const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def,
                                       u32 party_defense, FormationId formation, bool target_is_ally,
                                       const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                       BattleDamageFxQueue* fx, const sim::RulePipelineRegistry* rules,
                                       ActionOutcome& out) const {
    if (out.fainted || !out.hit) return;
    const auto* def_flags = reg.try_get<CombatFlags>(target);
    if (def_flags == nullptr || !def_flags->can_counter) return;

    const auto* def_comb = reg.try_get<Combatant>(target);
    i32 chance = static_cast<i32>(def_flags->reprisal_pct);
    if (target_is_ally && formation == FormationId::Attack && def_comb != nullptr && def_comb->slot == 0u) {
        chance = std::min(static_cast<i32>(kPercentFull), chance * 2);
    }
    if (!rng.RollPercent(chance, target_is_ally)) return;

    const auto* atk_st = reg.try_get<StatusAilments>(actor);
    const auto* atk_flags = reg.try_get<CombatFlags>(actor);
    bool ccrit = false;
    const PhysicalRollContext roll_ctx{
        .atk = def,
        .def = atk,
        .attacker = target,
        .defender = actor,
        .party_defense = party_defense,
        .target_status = static_cast<u16>(atk_st != nullptr ? atk_st->mask : 0u),
        .formation = formation,
        .target_is_ally = !target_is_ally,
        .atk_flags = *def_flags,
        .def_flags = atk_flags != nullptr ? *atk_flags : CombatFlags{},
    };
    const i64 cdmg = RollPhysicalDamage(roll_ctx, opts, rng, rules, ccrit);
    bool afainted = false;
    ApplyDamageAndEvents(reg, target, actor, cdmg, ccrit, false, bus, fx, afainted);
    out.countered = true;
}

ActionOutcome CombatResolver::ResolveAttack(entt::registry& reg, entt::entity actor, entt::entity target,
                                            Span<const entt::entity> allies, FormationId formation,
                                            const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                            BattleDamageFxQueue* fx, const sim::RulePipelineRegistry* rules) {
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
    const u32 party_def = ComputePartyDefenseAvg(reg, allies, def->defense);

    for (u8 h = 0u; h < hits; ++h) {
        (void)ResolveSingleAttackHit(reg, actor, target, *atk, *def, party_def, charging, guarding, formation,
                                     target_is_ally, opts, rng, bus, fx, rules, out);
    }
    TryResolveCounter(reg, actor, target, *atk, *def, party_def, formation, target_is_ally, opts, rng, bus, fx, rules,
                      out);
    return out;
}

void CombatResolver::TryObserveOpposingCasters(entt::registry& reg, Span<const entt::entity> observers,
                                               const Ability& ability, const CombatOptions& opts,
                                               sim::DeterministicRng& rng, ActionOutcome& out) {
    for (const entt::entity obs : observers) {
        if (obs == entt::null || !reg.valid(obs)) continue;
        const auto* comb = reg.try_get<Combatant>(obs);
        const auto* vitals = reg.try_get<systems::Vitals>(obs);
        if (comb == nullptr || !comb->observing || vitals == nullptr || !vitals->Alive()) continue;
        auto& flags = reg.get_or_emplace<CombatFlags>(obs);
        flags.last_observed_skill = ability.id;
        out.observe = AttemptObserveLearn(reg, obs, ability, flags.character_id == kPecoCharId, opts, rng);
    }
}

[[nodiscard]] std::vector<GeneId> CollectTransformGenes(const entt::registry& reg, entt::entity actor,
                                                        Span<const GeneId> pending) {
    std::vector<GeneId> genes(pending.begin(), pending.end());
    if (!genes.empty()) return genes;
    const auto* form = reg.try_get<DragonForm>(actor);
    if (form != nullptr && form->gene_count > 0u) {
        for (u8 i = 0u; i < form->gene_count && i < DragonForm::kMaxGenes; ++i) {
            genes.push_back(static_cast<GeneId>(form->genes[i]));
        }
        return genes;
    }
    genes.push_back(GeneId::Flame);
    return genes;
}

[[nodiscard]] std::vector<u8> CollectLivingOtherCharIds(const entt::registry& reg, entt::entity actor,
                                                        Span<const entt::entity> allies) {
    std::vector<u8> other_ids{};
    for (const entt::entity ally : allies) {
        if (ally == actor || ally == entt::null || !reg.valid(ally)) continue;
        const auto* v = reg.try_get<systems::Vitals>(ally);
        const auto* id = reg.try_get<CharacterIdentity>(ally);
        if (v != nullptr && v->Alive() && id != nullptr) other_ids.push_back(static_cast<u8>(id->character_id));
    }
    return other_ids;
}

ActionOutcome CombatResolver::ResolveTransformAction(entt::registry& reg, entt::entity actor,
                                                     Span<const entt::entity> allies, const CombatOptions& opts,
                                                     sim::DeterministicRng& rng, sim::EventBus* bus) {
    ActionOutcome out{.executed = true};
    if (m_dragons == nullptr) return out;
    const auto* ident = reg.try_get<CharacterIdentity>(actor);
    if (ident != nullptr && ident->character_id == kReiCharId) {
        out.transformed = DragonSystem::EnterWeretiger(reg, actor, opts.vanilla_caps, bus);
        return out;
    }
    const std::vector<GeneId> genes = CollectTransformGenes(reg, actor, m_pending_genes);
    const std::vector<u8> other_ids = CollectLivingOtherCharIds(reg, actor, allies);
    (void)m_dragons->EnterDragonForm(reg, actor, genes, other_ids, &rng, opts.vanilla_caps, bus);
    m_pending_genes.clear();
    out.transformed = true;
    out.hit = true;
    return out;
}

void CombatResolver::ResolveHealOrReviveTarget(entt::registry& reg, entt::entity actor, entt::entity target,
                                               const Ability& ability, SpellDispatchKind dispatch,
                                               const systems::ResolvedAttributes& atk,
                                               const systems::ResolvedAttributes& def, const CombatOptions& opts,
                                               sim::EventBus* bus, BattleDamageFxQueue* fx, ActionOutcome& out) {
    const bool reverse = TargetIsUndead(reg, target) && opts.heal_on_undead;
    const u8 holy_rank = reverse ? 0u : kHolyNeutralRank;
    const i32 heal_amt =
        CalculateHealAmount(static_cast<u8>(std::min<u32>(ability.power, kMaxRetailElemPower)),
                            static_cast<u16>(std::min<i64>(atk.intelligence, kMaxRetailInt)), holy_rank);
    const i32 mag = std::max<i32>(1, std::abs(heal_amt));
    if (dispatch == SpellDispatchKind::Revive && !reverse) {
        if (auto* v = reg.try_get<systems::Vitals>(target); v != nullptr && !v->Alive()) {
            v->hp = std::min(def.max_hp, static_cast<i64>(mag));
        }
    }
    bool fainted = false;
    ApplyDamageAndEvents(reg, actor, target, reverse ? mag : -mag, false, false, bus, fx, fainted);
    out.undead_reversed = out.undead_reversed || reverse;
    out.healed = out.healed || !reverse;
    out.hit = true;
    out.fainted = out.fainted || fainted;
    out.total_amount += mag;
    ++out.hits_landed;
}

void CombatResolver::ResolveDamageOrDrainTarget(entt::registry& reg, entt::entity actor, entt::entity target,
                                                const Ability& ability, SpellDispatchKind dispatch,
                                                const systems::ResolvedAttributes& atk,
                                                const systems::ResolvedAttributes& def, const CombatOptions& opts,
                                                sim::DeterministicRng& rng, sim::EventBus* bus, BattleDamageFxQueue* fx,
                                                const sim::RulePipelineRegistry* rules, ActionOutcome& out) {
    bool crit = false;
    const auto* elem = reg.try_get<ElementalAffinity>(target);
    const i64 dmg = RollMagicDamage(atk, def, actor, target, ability, elem, opts, rng, rules, crit);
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
    } else if (dispatch == SpellDispatchKind::DrainAp) {
        const i64 drain = std::max<i64>(1, dmg / kApDrainDiv);
        auto* tv = reg.try_get<systems::Vitals>(target);
        if (tv == nullptr) return;
        const i64 taken = std::min(tv->ap, drain);
        tv->ap -= taken;
        if (auto* av = reg.try_get<systems::Vitals>(actor)) av->ap = std::min(atk.max_ap, av->ap + taken);
        out.ap_drained += taken;
    }
}

bool CombatResolver::ResolveSpecialSpellTarget(entt::registry& reg, const GameContent* content, entt::entity target,
                                               const SpellTimelineDef* timeline, SpellDispatchKind dispatch,
                                               Span<const entt::entity> allies, Span<const entt::entity> enemies,
                                               bool is_scripted, const CombatOptions& opts, sim::DeterministicRng& rng,
                                               const sim::RulePipelineRegistry* rules, ActionOutcome& out) const {
    switch (dispatch) {
    case SpellDispatchKind::Status:
        out.status_applied = ApplyStatusEffect(reg, target, timeline) || out.status_applied;
        out.hit = true;
        return true;
    case SpellDispatchKind::Buff:
        ApplyBuffEffect(reg, target, timeline);
        out.buff_applied = true;
        out.hit = true;
        return true;
    case SpellDispatchKind::Debuff:
        ApplyDebuffEffect(reg, target);
        out.hit = true;
        return true;
    case SpellDispatchKind::Identify: {
        const auto* tc = reg.try_get<Combatant>(target);
        const Enemy* edef = tc != nullptr ? FindEnemyDef(content, m_active_field, tc->enemy_id) : nullptr;
        out.examine = BuildExamineReport(reg, edef, target);
        out.hit = true;
        return true;
    }
    case SpellDispatchKind::Steal: {
        const auto* tc = reg.try_get<Combatant>(target);
        const Enemy* edef = tc != nullptr ? FindEnemyDef(content, m_active_field, tc->enemy_id) : nullptr;
        if (edef != nullptr) out.steal = AttemptSteal(*edef, opts, rng);
        out.hit = out.steal.succeeded;
        return true;
    }
    case SpellDispatchKind::Escape: {
        sim::PityAccumulator pity{};
        out.escape = AttemptEscape(reg, allies, enemies, 0u, is_scripted, false, opts, rng, pity, rules);
        return true;
    }
    case SpellDispatchKind::Utility:
        if (timeline != nullptr && timeline->category == SpellCategory::Heal) {
            if (auto* st = reg.try_get<StatusAilments>(target)) st->mask &= ~kSpellClearStatusMask;
        }
        out.hit = true;
        return true;
    default:
        return false;
    }
}

void CombatResolver::ResolveAbilityTarget(entt::registry& reg, const GameContent* content, entt::entity actor,
                                          entt::entity target, const Ability& ability, const SpellTimelineDef* timeline,
                                          SpellDispatchKind dispatch, const systems::ResolvedAttributes& atk,
                                          const systems::ResolvedAttributes& def, Span<const entt::entity> allies,
                                          Span<const entt::entity> enemies, bool is_scripted, const CombatOptions& opts,
                                          sim::DeterministicRng& rng, sim::EventBus* bus, BattleDamageFxQueue* fx,
                                          const sim::RulePipelineRegistry* rules, ActionOutcome& out) {
    if (dispatch == SpellDispatchKind::Heal || dispatch == SpellDispatchKind::Revive) {
        ResolveHealOrReviveTarget(reg, actor, target, ability, dispatch, atk, def, opts, bus, fx, out);
        return;
    }
    if (ResolveSpecialSpellTarget(reg, content, target, timeline, dispatch, allies, enemies, is_scripted, opts, rng,
                                  rules, out)) {
        return;
    }
    ResolveDamageOrDrainTarget(reg, actor, target, ability, dispatch, atk, def, opts, rng, bus, fx, rules, out);
}

[[nodiscard]] bool IsTransformAbility(const CommandChoice& choice, SpellDispatchKind dispatch) noexcept {
    if (dispatch == SpellDispatchKind::Transform) return true;
    return choice.kind == ActionKind::Dragon && choice.action_id == 0u;
}

[[nodiscard]] bool SpendAbilityAp(entt::registry& reg, entt::entity actor, u32 cost) noexcept {
    auto* vitals = reg.try_get<systems::Vitals>(actor);
    if (vitals == nullptr) return true;
    const auto ap_cost = static_cast<i64>(cost);
    if (vitals->ap < ap_cost) return false;
    vitals->ap -= ap_cost;
    return true;
}

[[nodiscard]] Span<const entt::entity> SelectAbilityTargets(const CommandChoice& choice,
                                                            const SpellTimelineDef* timeline, bool is_ally,
                                                            Span<const entt::entity> allies,
                                                            Span<const entt::entity> enemies) noexcept {
    const bool is_all = choice.target_all || (timeline != nullptr && timeline->target_all_default);
    if (!is_all) return Span<const entt::entity>{&choice.target, 1u};
    return is_ally ? enemies : allies;
}

[[nodiscard]] Ability ResolveAbilityDef(const GameContent* content, u32 action_id) noexcept {
    if (const Ability* ab = FindAbility(content, action_id)) return *ab;
    Ability fallback{};
    fallback.id = action_id;
    fallback.power = kFallbackAbilityPower;
    return fallback;
}

ActionOutcome CombatResolver::ResolveAbility(entt::registry& reg, const GameContent* content, entt::entity actor,
                                             const CommandChoice& choice, Span<const entt::entity> allies,
                                             Span<const entt::entity> enemies, FormationId formation,
                                             const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                             BattleDamageFxQueue* fx, const sim::RulePipelineRegistry* rules) {
    (void)formation;
    ActionOutcome out{.executed = true};
    const Ability ability = ResolveAbilityDef(content, choice.action_id);
    const SpellTimelineDef* timeline = m_spells != nullptr ? m_spells->Find(static_cast<u16>(ability.id)) : nullptr;
    const SpellDispatchKind dispatch = timeline != nullptr ? timeline->dispatch : SpellDispatchKind::Damage;
    if (IsTransformAbility(choice, dispatch)) return ResolveTransformAction(reg, actor, allies, opts, rng, bus);
    if (!SpendAbilityAp(reg, actor, ability.cost)) return out;
    if (bus != nullptr) bus->Emit<SpellCast>(SpellCast{.caster = actor, .spell_id = ability.id});

    const bool is_ally = reg.all_of<Combatant>(actor) && reg.get<Combatant>(actor).is_ally;
    TryObserveOpposingCasters(reg, is_ally ? enemies : allies, ability, opts, rng, out);

    const auto* atk = reg.try_get<systems::ResolvedAttributes>(actor);
    if (atk == nullptr) return out;
    for (const entt::entity target : SelectAbilityTargets(choice, timeline, is_ally, allies, enemies)) {
        const auto* def =
            (target != entt::null && reg.valid(target)) ? reg.try_get<systems::ResolvedAttributes>(target) : nullptr;
        if (def != nullptr) {
            ResolveAbilityTarget(reg, content, actor, target, ability, timeline, dispatch, *atk, *def, allies, enemies,
                                 false, opts, rng, bus, fx, rules, out);
        }
    }
    return out;
}

ActionOutcome CombatResolver::ResolveObserveAction(entt::registry& reg, const GameContent* content, entt::entity actor,
                                                   const CombatOptions& opts, sim::DeterministicRng& rng) {
    ActionOutcome out{.executed = true};
    const auto* flags = reg.try_get<CombatFlags>(actor);
    if (flags == nullptr || flags->last_observed_skill == 0u) return out;
    if (const Ability* ab = FindAbility(content, flags->last_observed_skill)) {
        out.observe = AttemptObserveLearn(reg, actor, *ab, flags->character_id == kPecoCharId, opts, rng);
    }
    return out;
}

ActionOutcome CombatResolver::ResolveExamineAction(const entt::registry& reg, const GameContent* content,
                                                   entt::entity target) const noexcept {
    const auto* target_comb = reg.try_get<Combatant>(target);
    const Enemy* enemy_def =
        target_comb != nullptr ? FindEnemyDef(content, m_active_field, target_comb->enemy_id) : nullptr;
    return ActionOutcome{.executed = true, .examine = BuildExamineReport(reg, enemy_def, target)};
}

ActionOutcome CombatResolver::ResolveItem(entt::registry& reg, const GameContent* content, entt::entity actor,
                                          const CommandChoice& choice, const CombatOptions& opts, sim::EventBus* bus,
                                          BattleDamageFxQueue* fx) {
    (void)opts;
    ActionOutcome out{.executed = true, .hit = true};
    const Item* item = FindItem(content, choice.action_id);
    const i64 heal = item != nullptr && item->magnitude > 0u ? static_cast<i64>(item->magnitude) : kFallbackItemHeal;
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
        learned = rng.Range(0u, kMaxByteRoll) < elig.odds_out_of_256;
    } else {
        const auto scaled = static_cast<i32>((static_cast<u32>(elig.odds_out_of_256) * static_cast<u32>(kPercentFull)) /
                                             (kMaxByteRoll + 1u));
        m_observe_pity.base_chance = std::max(kObserveMinBasePct, scaled);
        m_observe_pity.step = kObservePityStep;
        m_observe_pity.ceiling = kObservePityCeiling;
        m_observe_pity.max_misses = kObservePityMaxMisses;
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
    const i32 pct =
        std::clamp<i32>(static_cast<i32>(enemy.steal.rate) + profile.rate_bonus_pct, 1, static_cast<i32>(kPercentFull));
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
        out.chance = static_cast<u8>(kPercentFull);
        return out;
    }
    const i64 party_agi = AvgTeamAgility(reg, allies);
    const i64 enemy_agi = AvgTeamAgility(reg, enemies);
    const auto diff = static_cast<i32>(std::clamp<i64>(party_agi - enemy_agi, -kMaxAgiDiff, kMaxAgiDiff));
    const bool low_hp = TeamLowHp(reg, allies);
    const u8 base_chance64 = BattleEscapeChance(diff, attempt_number, low_hp);
    const auto esc_params = std::to_array<std::pair<StrView, f64>>({
        {"attempt", static_cast<f64>(attempt_number)},
        {"party_agi", static_cast<f64>(party_agi)},
        {"enemy_agi", static_cast<f64>(enemy_agi)},
        {"low_hp", low_hp ? 1.0 : 0.0},
        {"modern", opts.rng_mode == sim::RngMode::Original ? 0.0 : 1.0},
    });
    const f64 modded = scripting::EvaluateBattleEscape(rules, static_cast<f64>(base_chance64), esc_params);
    const bool changed = modded != static_cast<f64>(base_chance64);
    const auto chance64 =
        static_cast<u8>(std::clamp<i64>(static_cast<i64>(std::llround(modded)), 0, kMaxEscapeChance64Int));
    out.chance = chance64;
    if (changed && modded <= 0.0) return out;
    if (changed && modded >= kMaxEscapeChance64) {
        out.escaped = true;
        return out;
    }
    if (opts.rng_mode == sim::RngMode::Original) {
        out.escaped = rng.Range(0u, kMaxEscapeRoll) <= chance64;
    } else {
        const i32 pct = (static_cast<i32>(chance64) * kEscapePctScale) / static_cast<i32>(kMaxEscapeChance64Int);
        escape_pity.base_chance = std::clamp<i32>(pct, kEscapeMinBasePct, kEscapeMaxBasePct);
        escape_pity.step = kEscapePityStep;
        escape_pity.ceiling = kEscapePityCeiling;
        escape_pity.max_misses = kEscapePityMaxMisses;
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
        return ResolveAttack(reg, actor, choice.target, allies, formation, opts, rng, bus, fx, rules);
    case ActionKind::Ability:
    case ActionKind::Dragon:
        return ResolveAbility(reg, content, actor, choice, allies, enemies, formation, opts, rng, bus, fx, rules);
    case ActionKind::Item:
        return ResolveItem(reg, content, actor, choice, opts, bus, fx);
    case ActionKind::Defend:
        return ActionOutcome{.executed = true};
    case ActionKind::Observe:
        return ResolveObserveAction(reg, content, actor, opts, rng);
    case ActionKind::Charge:
        reg.get_or_emplace<CombatFlags>(actor).charging = true;
        return ActionOutcome{.executed = true};
    case ActionKind::Examine:
        return ResolveExamineAction(reg, content, choice.target);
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
        const i64 xp = static_cast<i64>(std::llround(static_cast<f64>(std::max(0, e.xp)) * trial.exp_mul));
        const i64 zenny = static_cast<i64>(std::llround(static_cast<f64>(std::max(0, e.money)) * trial.zenny_mul));
        out.total_xp = m_reward_rules.exp_added({out.total_xp, xp});
        out.total_zenny += zenny;
        if (e.drop.id != 0u && e.drop.rate > 0u) {
            const i32 pct = std::clamp<i32>(static_cast<i32>(e.drop.rate) + trial.rate_bonus_pct, 1,
                                            static_cast<i32>(kPercentFull));
            if (rng.RollPercent(pct, true)) out.drops.push_back({e.drop.id, e.drop.category});
        }
    }
    const auto reward_params = std::to_array<std::pair<StrView, f64>>({
        {"enemy_count", static_cast<f64>(defeated_enemies.size())},
        {"dragon_trial", static_cast<f64>(opts.dragon_trial)},
    });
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
            const auto* vitals = reg.try_get<systems::Vitals>(member);
            const bool blocked = vitals != nullptr && !vitals->Alive();
            if (!m_reward_rules.exp_recipient({.blocked = blocked, .action_flags = 0u})) continue;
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
