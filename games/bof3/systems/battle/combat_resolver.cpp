#include "combat_resolver.hpp"

#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/events.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace bof3::battle {
using namespace ::core::literals;
namespace {

constexpr i64 kVanillaDamageCap = 9999;
constexpr i32 kPhysicalCritBasePct = 6;
constexpr i32 kLuckyCritBonusPct = 3;
constexpr i32 kMaxRetailStat = 32767;
constexpr i64 kMaxRetailInt = 65535;
constexpr i32 kCritBonusDiv = 4;
constexpr usize kHolyResistIndex = 5u;
constexpr i32 kPercentFullI32 = 100;
constexpr i64 kPercentFull = 100;
constexpr u8 kPercentFullU8 = 100u;
constexpr i64 kMagicScaleUnit = 100;
constexpr i64 kMagicRateDivisor = 10000;
constexpr i64 kMagicDefDivisor = 5;
constexpr i64 kMagicDefMinPct = 50;
constexpr i64 kStatusThresholdBase = 50;
constexpr i64 kStatusThresholdMax = 100;
constexpr i64 kStatusRateBase = 100;
constexpr i64 kStatusRateMin = 25;
constexpr i64 kDefaultAgility = 10;
constexpr f64 kDefaultAgilityF64 = 10.0;
constexpr u8 kDefaultEscapeGuaranteedAttempt = 3u;
constexpr i64 kLowHpThresholdDiv = 4;
constexpr i64 kMaxAgiDiff = 1000;
constexpr u64 kMaxEscapeRoll = 63u;
constexpr i32 kMaxRandomStyle = 1;

constexpr auto kRetailDamageBandDivisors =
    std::to_array<u8>({0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x0Eu, 0x0Fu, 0x10u, 0x12u, 0x14u});
constexpr auto kRetailPhysicalMultipliers = std::to_array<i32>({218, 230, 243, 256, 269, 282, 294, 307});
constexpr auto kRetailMagicRates = std::to_array<i64>({85, 90, 95, 100, 105, 110, 115, 120});
constexpr auto kRetailStatusResistRates = std::to_array<i64>({150, 150, 100, 75, 50, 25, 0, 0});

constexpr std::array<FormationLayout3D, kFormationCount> kFormations{{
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

[[nodiscard]] i64 ClampDamage(i64 dmg, bool vanilla_caps) noexcept {
    if (dmg == 0) return 0;
    if (dmg < 0) return vanilla_caps ? std::max(dmg, -kVanillaDamageCap) : dmg;
    return vanilla_caps ? std::min(dmg, kVanillaDamageCap) : dmg;
}

[[nodiscard]] i32 ElementModPercent(u16 elements, const ElementalAffinity* aff) noexcept {
    if (aff == nullptr || (elements & kBattleElementMask) == 0u) return kPercentFullI32;
    std::array<u8, kElementRankCount> ranks{};
    ranks.fill(kDefaultElementRank);
    for (usize i = 0u; i < kElementRankCount; ++i) ranks[i] = aff->resistance[i];
    return ElementDamagePercent(ranks, elements);
}

void AttachPercentStatMod(BattleRoster& roster, BattlerId id, ::core::StrID source, party::StatKind stat, f64 pct) {
    if (!roster.Contains(id) || pct == 0.0) return;
    AttachModifier(
        roster, id,
        party::StatModifier{.source_id = source, .stat = stat, .op = party::ModifierOp::PercentAdd, .value = pct});
}

void ApplyChainFormation(BattleRoster& roster, Span<const BattlerId> party_slots, const FormationLayout3D& spec,
                         ::core::StrID source) {
    if (party_slots.empty()) return;
    const BattleActor* lead = roster.Find(party_slots[0]);
    const f64 lead_agi = lead != nullptr ? static_cast<f64>(lead->base.agility) : kDefaultAgilityF64;
    for (const BattlerId id : party_slots) {
        AttachPercentStatMod(roster, id, source, party::StatKind::Defense, spec.party_def_pct);
        AttachModifier(roster, id,
                       party::StatModifier{.source_id = source,
                                           .stat = party::StatKind::Agility,
                                           .op = party::ModifierOp::Override,
                                           .value = lead_agi});
    }
}

void ApplyMagicFormation(BattleRoster& roster, Span<const BattlerId> party_slots, const FormationLayout3D& spec,
                         ::core::StrID source) {
    if (!party_slots.empty()) {
        AttachPercentStatMod(roster, party_slots[0], source, party::StatKind::Intelligence, spec.front_int_pct);
    }
    if (party_slots.size() >= 2u) {
        AttachPercentStatMod(roster, party_slots[1], source, party::StatKind::Intelligence, spec.front_int_pct);
    }
    for (usize i = 2u; i < party_slots.size(); ++i) {
        AttachPercentStatMod(roster, party_slots[i], source, party::StatKind::Intelligence, spec.slot2_int_pct);
    }
}

[[nodiscard]] i64 AvgTeamAgility(const BattleRoster& roster, Span<const BattlerId> team) noexcept {
    i64 sum = 0;
    i64 count = 0;
    for (const BattlerId id : team) {
        const BattleActor* actor = roster.Find(id);
        if (actor == nullptr || !actor->vitals.Alive()) continue;
        sum += actor->stats.agility;
        ++count;
    }
    return count > 0 ? (sum / count) : kDefaultAgility;
}

[[nodiscard]] bool TeamLowHp(const BattleRoster& roster, Span<const BattlerId> team) noexcept {
    return std::ranges::any_of(team, [&roster](BattlerId id) {
        const BattleActor* actor = roster.Find(id);
        return actor != nullptr && actor->vitals.Alive() &&
               actor->vitals.hp * kLowHpThresholdDiv <= actor->stats.max_hp;
    });
}

} // namespace

const FormationLayout3D& CombatResolver::FormationSpec(FormationId id) noexcept {
    const usize idx = ::core::ToIndex(id);
    return kFormations[idx < kFormationCount ? idx : 0u];
}

StrView CombatResolver::FormationName(FormationId id) noexcept {
    constexpr std::array<StrView, kFormationCount> kNames{"Normal", "Attack", "Defense", "Chain", "Magic", "Refuge"};
    const usize idx = ::core::ToIndex(id);
    return idx < kNames.size() ? kNames[idx] : "Normal";
}

void CombatResolver::ApplyFormationBonuses(BattleRoster& roster, Span<const BattlerId> party_slots, FormationId id) {
    const FormationLayout3D& spec = FormationSpec(id);
    const ::core::StrID source = "bof3.formation"_id;
    for (const BattlerId slot_id : party_slots) {
        (void)DetachModifiersBySource(roster, slot_id, source);
    }
    if (id == FormationId::Attack && !party_slots.empty()) {
        AttachPercentStatMod(roster, party_slots[0], source, party::StatKind::Power, spec.slot0_pwr_pct);
        AttachPercentStatMod(roster, party_slots[0], source, party::StatKind::Defense, spec.slot0_def_pct);
    } else if (id == FormationId::Defense) {
        for (const BattlerId slot_id : party_slots) {
            AttachPercentStatMod(roster, slot_id, source, party::StatKind::Agility, spec.party_agl_pct);
        }
    } else if (id == FormationId::Chain) {
        ApplyChainFormation(roster, party_slots, spec, source);
    } else if (id == FormationId::Magic) {
        ApplyMagicFormation(roster, party_slots, spec, source);
    }
    (void)roster.ResolveAllDirtyStats();
}

ItemEffectKind CombatResolver::ClassifyBattleItem(const Item& item) noexcept {
    if ((item.flags & kItemFlagOffensive) != 0u || item.effect >= kItemEffectOffensiveMin ||
        (item.elements & kBattleElementMask) != 0u) {
        return ItemEffectKind::OffensiveDamage;
    }
    if ((item.flags & kItemFlagRevive) != 0u) return ItemEffectKind::Revive;
    if ((item.flags & kItemFlagHealAp) != 0u) return ItemEffectKind::HealAp;
    if ((item.flags & kItemFlagCureStatus) != 0u) return ItemEffectKind::CureStatus;
    if ((item.flags & kItemFlagBuff) != 0u) return ItemEffectKind::Buff;
    if ((item.flags & kItemFlagDebuff) != 0u) return ItemEffectKind::Debuff;
    return ItemEffectKind::HealHp;
}

i64 CombatResolver::DivideExperienceAmongSurvivors(i64 total_xp, usize survivor_count) noexcept {
    if (total_xp <= 0 || survivor_count == 0u) return 0;
    const auto count = static_cast<i64>(survivor_count);
    return (total_xp + count - 1) / count;
}

bool CombatResolver::TargetIsUndead(const BattleRoster& roster, BattlerId target) noexcept {
    const BattleActor* actor = roster.Find(target);
    if (actor == nullptr) return false;
    return actor->flags.undead || actor->affinity.resistance[kHolyResistIndex] == 0u;
}

const Enemy* CombatResolver::FindEnemyDef(const GameContent* content, u32 id) const noexcept {
    if (m_active_field != nullptr) {
        for (const Enemy& e : m_active_field->units) {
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

void CombatResolver::ApplyDamageAndEvents(BattleRoster& roster, BattlerId attacker, BattlerId defender,
                                          i64 signed_delta, bool critical, bool missed, sim::EventBus* bus,
                                          bool& out_fainted) noexcept {
    out_fainted = false;
    const bool healed = signed_delta < 0;
    const i64 mag = signed_delta < 0 ? -signed_delta : signed_delta;
    BattleActor* def = roster.Find(defender);
    if (!missed && def != nullptr) {
        const i64 max_hp = def->stats.max_hp > 0 ? def->stats.max_hp : def->vitals.hp;
        if (healed) {
            def->vitals.hp = std::min(max_hp, def->vitals.hp + mag);
        } else {
            const bool was_alive = def->vitals.Alive();
            def->vitals.hp = std::max<i64>(0, def->vitals.hp - mag);
            if (was_alive && !def->vitals.Alive()) out_fainted = true;
        }
    }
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
            const bool is_ally = def != nullptr && def->combatant.is_ally;
            bus->Emit<CombatantFainted>(CombatantFainted{.actor = defender, .is_ally = is_ally});
        }
    }
}

namespace {

[[nodiscard]] i32 ResolvePhysicalCritChance(const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
                                            bool target_is_ally, const CombatOptions& opts) noexcept {
    const i32 base_crit = std::max(kPhysicalCritBasePct, ::core::math::RoundI32(atk.crit_rate));
    const i32 rng_bonus = opts.rng_mode == sim::RngMode::Lucky ? kLuckyCritBonusPct : 0;
    if (opts.scaling != nullptr && opts.scaling->IsActive()) {
        return extras::EvaluateUnifiedPhysicalCritPct(*opts.scaling, base_crit, atk.agility, def.agility,
                                                      !target_is_ally, opts.party_avg_level, rng_bonus);
    }
    return base_crit + rng_bonus;
}

[[nodiscard]] i64 ApplyPhysicalScalingPlan(i64 dmg, const party::ResolvedAttributes& atk,
                                           const party::ResolvedAttributes& def, bool target_is_ally,
                                           const CombatOptions& opts) noexcept {
    if (dmg <= 0 || opts.scaling == nullptr || !opts.scaling->IsActive()) return dmg;
    constexpr i32 kDefaultSkillPwrScaling = 100;
    sim::scaling::AbilityScaleRequest req{};
    req.value = dmg;
    req.category = sim::scaling::AbilityScaleCategory::PhysicalAttack;
    req.attacker.power = atk.power;
    req.attacker.agility = atk.agility;
    req.attacker.intelligence = atk.intelligence;
    req.defender.defense = def.defense;
    req.defender.agility = def.agility;
    req.defender.intelligence = def.intelligence;
    req.primary_axis = sim::scaling::AbilityStatAxis::Power;
    req.skill_pwr_scaling = kDefaultSkillPwrScaling;
    req.enemy_base_level = ::core::SaturateCast<i32>(std::max<i64>(1, atk.level));
    req.enemy_effective_level = req.enemy_base_level;
    req.is_party = !target_is_ally;
    req.party_avg_level = opts.party_avg_level;
    return std::max<i64>(1, extras::ScaleBattleAbilityDamage(*opts.scaling, req));
}

[[nodiscard]] i64 RollPhysicalDamageUnlocked(const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
                                             bool charging, bool guarding, FormationId formation, bool target_is_ally,
                                             const CombatFlags& atk_flags, const CombatFlags& def_flags,
                                             const CombatOptions& opts, sim::DeterministicRng& rng,
                                             bool& out_crit) noexcept {
    constexpr i64 kMultDenom = 256;
    constexpr i64 kDefenseMitigationDiv = 2;
    const i64 pwr = std::max<i64>(1, atk.power);
    const i64 def_val = atk_flags.skip_def_reduction ? 0 : std::max<i64>(0, def.defense / kDefenseMitigationDiv);
    i64 dmg = std::max<i64>(1, pwr - def_val);
    const i64 mult = kRetailPhysicalMultipliers[rng.Index(kRetailPhysicalMultipliers.size())];
    dmg = std::max<i64>(1, (dmg * mult) / kMultDenom);
    if (charging) dmg *= 2;
    const i32 crit_pct = ResolvePhysicalCritChance(atk, def, target_is_ally, opts);
    if (rng.RollPercent(crit_pct, !target_is_ally)) {
        dmg += std::max<i64>(1, pwr / kCritBonusDiv);
        out_crit = true;
    }
    if (target_is_ally && formation == FormationId::Defense) dmg -= dmg / kCritBonusDiv;
    if (guarding) dmg = std::max<i64>(1, dmg / 2);
    if (def_flags.damage_immune) return 0;
    return ApplyPhysicalScalingPlan(std::max<i64>(1, dmg), atk, def, target_is_ally, opts);
}

[[nodiscard]] i32 ApplyPhysicalMitigation(const BattleDamage& rules, i32 dmg, FormationId formation,
                                          bool target_is_ally, u16 target_status, bool guarding) noexcept {
    if (target_is_ally && formation == FormationId::Defense) dmg = rules.formation_damage(dmg);
    if ((target_status & kBattleStatusPoisoned) != 0u) dmg = rules.poison_reduction(dmg);
    dmg = rules.status_minimum_damage(BattleStatusDamageInput{.damage = dmg, .status = target_status});
    if (guarding) dmg = std::max<i32>(1, dmg / 2);
    return dmg;
}

[[nodiscard]] i64 ApplyFocusPowerModifier(i64 base_power, bool target_is_ally, const CombatFlags& atk_flags,
                                          const CombatOptions& opts) noexcept {
    if (!atk_flags.power_boost || atk_flags.focus_counter == 0u) return base_power;
    const i64 bonus = (base_power * static_cast<i64>(atk_flags.focus_counter)) / 2;
    const bool fix_enemy_focus = opts.fixes != nullptr && opts.fixes->fix_enemy_focus_stack;
    // Retail bug in Battle_CalcDamage: enemy Focus overwrites power instead of adding.
    if (target_is_ally && !fix_enemy_focus) return std::max<i64>(1, bonus);
    return base_power + bonus;
}

[[nodiscard]] i32 RollRetailBasePhysicalDamage(const BattleDamage& damage_rules, i32 raw_power, i32 raw_def,
                                               u32 party_defense, i64 attacker_level, bool target_is_ally,
                                               const CombatFlags& atk_flags, const CombatOptions& opts,
                                               sim::DeterministicRng& rng, i32 low_roll) noexcept {
    if (target_is_ally) {
        return damage_rules.party_base_damage(BattlePartyBaseDamageInput{
            .power = raw_power,
            .defense = raw_def,
            .party_defense = party_defense,
            .skip_reduction = atk_flags.skip_def_reduction,
            .attacker_level = ::core::ClampTo<i32>(attacker_level, i64{1}, i64{kMaxRetailStat}),
            .band_divisors = kRetailDamageBandDivisors,
            .random_style = rng.RangeI32(0, kMaxRandomStyle),
            .random_low = low_roll,
            .fix_enemy_chip_band = opts.fixes != nullptr && opts.fixes->fix_enemy_chip_band,
        });
    }
    return damage_rules.base_damage(BattleBaseDamageInput{
        .power = raw_power,
        .defense = raw_def,
        .skip_reduction = atk_flags.skip_def_reduction,
        .random_low = low_roll,
    });
}

} // namespace

i64 CombatResolver::RollPhysicalDamage(const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
                                       u32 party_defense, u16 target_status, bool charging, bool guarding,
                                       FormationId formation, bool target_is_ally, const CombatFlags& atk_flags,
                                       const CombatFlags& def_flags, const CombatOptions& opts,
                                       sim::DeterministicRng& rng, bool& out_crit) const noexcept {
    out_crit = false;
    const i32 low_roll = rng.RangeI32(0, 1);
    if (!opts.vanilla_caps &&
        (atk.power > kMaxRetailStat || def.defense > kMaxRetailStat || atk.level > kMaxRetailStat)) {
        return RollPhysicalDamageUnlocked(atk, def, charging, guarding, formation, target_is_ally, atk_flags, def_flags,
                                          opts, rng, out_crit);
    }

    const i64 effective_power = ApplyFocusPowerModifier(atk.power, target_is_ally, atk_flags, opts);
    const i32 raw_power = ::core::ClampTo<i32>(effective_power, i64{1}, i64{kMaxRetailStat});
    const i32 raw_def = ::core::ClampTo<i32>(def.defense, i64{0}, i64{kMaxRetailStat});
    const BattleDamage& damage_rules = m_formulas.damage;
    const i32 base_raw = RollRetailBasePhysicalDamage(damage_rules, raw_power, raw_def, party_defense, atk.level,
                                                      target_is_ally, atk_flags, opts, rng, low_roll);

    const i32 mult = kRetailPhysicalMultipliers[rng.Index(kRetailPhysicalMultipliers.size())];
    i32 dmg = damage_rules.scale_damage(BattleScaleDamageInput{
        .damage = base_raw,
        .multiplier = mult,
        .elements = 0u,
        .element_modifier = kPercentFullI32,
        .holy_rate = kPercentFullI32,
    });
    dmg = damage_rules.family_damage(BattleFamilyDamageInput{
        .damage = dmg,
        .demon_weapon = atk_flags.demon_weapon,
        .demon_target = def_flags.demon_target,
        .dragon_weapon = atk_flags.dragon_weapon,
        .dragon_target = def_flags.dragon_target,
    });
    if (charging) dmg *= 2;

    const i32 pre_crit_dmg = dmg;
    const i32 crit_pct = ResolvePhysicalCritChance(atk, def, target_is_ally, opts);
    if (rng.RollPercent(crit_pct, !target_is_ally)) {
        const i32 crit_bonus = damage_rules.base_damage({raw_power, raw_def, true, low_roll}) / kCritBonusDiv;
        dmg = damage_rules.critical_damage(BattleCriticalInput{.damage = dmg, .bonus = crit_bonus});
        out_crit = true;
    }

    dmg = ApplyPhysicalMitigation(damage_rules, dmg, formation, target_is_ally, target_status, guarding);
    dmg = damage_rules.critical_minimum_damage(BattleMinimumDamageInput{.damage = dmg, .raises = out_crit});
    if (out_crit && !def_flags.damage_immune && opts.fixes != nullptr && opts.fixes->fix_crit_defense_bypass) {
        const i32 non_crit = std::max<i32>(
            1, ApplyPhysicalMitigation(damage_rules, pre_crit_dmg, formation, target_is_ally, target_status, guarding));
        dmg = std::max<i32>(dmg, non_crit + 1);
    }
    dmg = damage_rules.immune_damage(BattleImmuneInput{.damage = dmg, .immune = def_flags.damage_immune});
    if (def_flags.damage_immune) return 0;

    if (m_formulas.normal_damage_modifier.Active()) {
        dmg = m_formulas.normal_damage_modifier.Modulate(dmg);
    }
    const i64 scaled = ApplyPhysicalScalingPlan(std::max<i64>(1, dmg), atk, def, target_is_ally, opts);
    return ClampDamage(scaled, opts.vanilla_caps);
}

i64 CombatResolver::RollMagicDamage(i64 base_power, i64 caster_int, i64 target_int, u16 elements,
                                    const ElementalAffinity* affinity, FormationId formation, bool target_is_ally,
                                    bool guarding, bool damage_immune, const CombatOptions& opts,
                                    sim::DeterministicRng& rng) noexcept {
    if (damage_immune) return 0;
    const bool fix_mdef = opts.fixes != nullptr && opts.fixes->fix_magic_defense_overflow;
    const i64 clamped_power = std::max<i64>(1, base_power);
    const i64 eff_caster_int =
        opts.vanilla_caps ? std::clamp<i64>(caster_int, 0, kMaxRetailInt) : std::max<i64>(0, caster_int);
    const i64 eff_target_int =
        opts.vanilla_caps ? std::clamp<i64>(target_int, 0, kMaxRetailInt) : std::max<i64>(0, target_int);

    const f64 scaled = static_cast<f64>(clamped_power) * static_cast<f64>(eff_caster_int + kMagicScaleUnit);
    i64 damage = ::core::math::RoundI64(scaled);

    const i64 mdef_mult = std::max<i64>(kMagicDefMinPct, kPercentFull - (eff_target_int / kMagicDefDivisor));
    damage = (damage * mdef_mult) / kPercentFull;

    const i32 elem_mod = ElementModPercent(elements, affinity);
    damage = (damage * elem_mod) / kPercentFull;

    const i64 rate = kRetailMagicRates[rng.Index(kRetailMagicRates.size())];
    damage = (damage * rate) / kMagicRateDivisor;

    if (target_is_ally && formation == FormationId::Defense && damage > 0) damage -= damage >> 2;
    if (guarding && damage > 0) damage /= 2;
    if (elem_mod > 0 && damage == 0) damage = 1;
    if (fix_mdef && elem_mod < 0 && damage >= 0) damage = -1;
    return ClampDamage(damage, opts.vanilla_caps);
}

bool CombatResolver::RollStatusHit(i64 caster_int, i64 target_int, u8 status_resist_rank,
                                   sim::DeterministicRng& rng) noexcept {
    const i64 threshold =
        std::min<i64>(kStatusThresholdMax, (std::max<i64>(0, caster_int) / kMagicDefDivisor) + kStatusThresholdBase);
    const i64 rate = std::max<i64>(kStatusRateMin, kStatusRateBase - (std::max<i64>(0, target_int) / kMagicDefDivisor));
    const usize rank = std::min<usize>(status_resist_rank, kRetailStatusResistRates.size() - 1u);
    const i64 resist = kRetailStatusResistRates[rank];
    if (resist <= 0) return false;
    const i32 pct = ::core::ClampTo<i32>((threshold * rate * resist) / kMagicRateDivisor, i64{0}, kPercentFull);
    return rng.RollPercent(pct, false);
}

EscapeOutcome CombatResolver::AttemptEscape(const BattleRoster& roster, Span<const BattlerId> allies,
                                            Span<const BattlerId> enemies, u8 attempt_number, bool is_scripted,
                                            bool preemptive, const CombatOptions& opts, sim::DeterministicRng& rng,
                                            const CombatFormulas* formulas) noexcept {
    EscapeOutcome out{.attempted = true};
    if (is_scripted) return out;
    if (attempt_number >= kDefaultEscapeGuaranteedAttempt || preemptive) {
        out.escaped = true;
        out.chance = kPercentFullU8;
        return out;
    }
    const i64 party_agi = AvgTeamAgility(roster, allies);
    const i64 enemy_agi = AvgTeamAgility(roster, enemies);
    const i32 diff = ::core::ClampTo<i32>(party_agi - enemy_agi, -kMaxAgiDiff, kMaxAgiDiff);
    const bool low_hp = TeamLowHp(roster, allies);
    const u8 eff_attempt = (opts.fixes != nullptr && opts.fixes->fix_escape_attempt_overflow && attempt_number >= 2u)
                               ? 2u
                               : attempt_number;
    u8 chance64 = 0u;
    if (formulas != nullptr) {
        constexpr auto kThresholds = std::to_array<u8>({32u, 36u, 40u, 44u, 48u, 52u});
        const u32 base = formulas->escape_base(diff, kThresholds);
        const u32 points = formulas->escape_bonuses.has_value()
                               ? (base + formulas->escape_bonuses->Bonus(eff_attempt, low_hp))
                               : formulas->escape_points(base, eff_attempt, low_hp);
        chance64 = static_cast<u8>(std::min(points, detail::combat::kEscapeChanceLimit));
    } else {
        chance64 = BattleEscapeChance(diff, eff_attempt, low_hp);
    }
    out.chance = chance64;
    out.escaped = rng.Range(0u, kMaxEscapeRoll) <= chance64;
    return out;
}

ItemCancelOutcome CancelQueuedTurnItem(const PendingTurnItemRollback& pending, bool fix_item_rollback) noexcept {
    if (!pending.swapped_equip_mid_turn || fix_item_rollback) {
        return ItemCancelOutcome{
            .restored_item_count = pending.reserved_count,
            .active_equip_id = pending.post_swap_equip_id,
            .equip_preserved = true,
        };
    }
    return ItemCancelOutcome{
        .restored_item_count = pending.reserved_count,
        .active_equip_id = pending.pre_swap_equip_id,
        .equip_preserved = false,
    };
}

ExamineReport CombatResolver::BuildExamineReport(const BattleRoster& roster, const GameContent* content,
                                                 BattlerId target) const noexcept {
    ExamineReport r{};
    const BattleActor* actor = roster.Find(target);
    if (actor == nullptr) return r;
    r.valid = true;
    r.target = target;
    core::CatalogView fallback_view{};
    if (m_catalog == nullptr && content != nullptr) {
        fallback_view = core::CatalogView{*content};
    }
    const core::CatalogView& view = m_catalog != nullptr ? *m_catalog : fallback_view;
    const Enemy* enemy_def = FindEnemyDef(content, actor->combatant.enemy_id);
    if (enemy_def != nullptr) {
        const Enemy merged = view.OverlayEnemy(*enemy_def);
        r.name = merged.name;
        r.level = static_cast<i64>(merged.level);
        r.drop = merged.drop;
        r.steal = merged.steal;
    } else if (const auto resolved = view.ResolveEnemy(actor->combatant.enemy_id)) {
        r.name = resolved->name;
        r.level = static_cast<i64>(resolved->level);
        r.drop = resolved->drop;
        r.steal = resolved->steal;
    }
    r.hp = actor->vitals.hp;
    r.ap = actor->vitals.ap;
    r.max_hp = actor->stats.max_hp;
    r.max_ap = actor->stats.max_ap;
    if (r.level <= 1) r.level = actor->stats.level;
    r.resistances = actor->affinity.resistance;
    return r;
}

i64 CombatResolver::ApplyPoisonTick(BattleRoster& roster, BattlerId actor, sim::EventBus* bus) noexcept {
    static constexpr CombatFormulas kDefaultFormulas{};
    return ApplyPoisonTick(roster, actor, kDefaultFormulas, bus);
}

i64 CombatResolver::ApplyPoisonTick(BattleRoster& roster, BattlerId actor, const CombatFormulas& formulas,
                                    sim::EventBus* bus) noexcept {
    BattleActor* target = roster.Find(actor);
    if (target == nullptr || !target->vitals.Alive()) return 0;
    const i64 raw = formulas.poison_damage != nullptr ? formulas.poison_damage(target->vitals.hp)
                                                      : BattlePoisonDamage(target->vitals.hp);
    const i64 dmg = std::max<i64>(1, raw);
    target->vitals.hp = std::max<i64>(0, target->vitals.hp - dmg);
    if (bus != nullptr) {
        bus->Emit<DamageDealt>(DamageDealt{.attacker = kInvalidBattlerId, .defender = actor, .amount = dmg});
        if (!target->vitals.Alive()) {
            bus->Emit<CombatantFainted>(CombatantFainted{.actor = actor, .is_ally = target->combatant.is_ally});
        }
    }
    return dmg;
}

namespace {

constexpr u16 kSleepParalyzeCureMask =
    static_cast<u16>(kBattleStatusBlind | kBattleStatusSilenced | kBattleStatusConfused);
constexpr u16 kEggCureOnApplyMask =
    static_cast<u16>(kBattleStatusParalyzed | kBattleStatusBlind | kBattleStatusSilenced | kBattleStatusConfused |
                     kBattleStatusSleeping);
constexpr u32 kAccessorySleepWard = 6u;
constexpr u32 kAccessoryConfuseWard = 8u;
constexpr u32 kAccessoryBlindWard = 9u;
constexpr u32 kHelmetBlindWard = 0x2Bu;
constexpr auto kPilferOddsScale = std::to_array<i32>({0, 1, 3, 6, 12, 16, 32, 32});
constexpr u32 kPilferByteMask = 0xFFu;
constexpr u16 kBlockedLearnerStatusMask = static_cast<u16>(kBattleStatusParalyzed | kBattleStatusSleeping |
                                                           kBattleStatusPetrified | kBattleStatusEgg | kBattleStatusKo);
constexpr i64 kInfluenceMinEnemyInt = 2;
constexpr u64 kStatusChanceRollMax = 99u;
constexpr u64 kStatusResistRollMax = 9999u;
constexpr usize kStatusResistSlot = 6u;

[[nodiscard]] bool HasAccessory(const BattleActor& actor, u32 acc_id) noexcept {
    return actor.combatant.is_ally && (actor.equipment.Get(party::EquipSlot::Acc1) == acc_id ||
                                       actor.equipment.Get(party::EquipSlot::Acc2) == acc_id);
}

[[nodiscard]] bool IsLearnerEligible(const BattleActor& actor, BattlerId enemy_caster) noexcept {
    if (!actor.combatant.is_ally || !actor.vitals.Alive() || actor.combatant.escaped) return false;
    if ((actor.ailments.mask & kBlockedLearnerStatusMask) != 0u) return false;
    return actor.flags.examining && actor.flags.examine_target == enemy_caster;
}

[[nodiscard]] bool IsSkillAlreadyKnown(Span<const u32> learned_skills, u32 ability_id) noexcept {
    return std::ranges::find(learned_skills, ability_id) != learned_skills.end();
}

[[nodiscard]] bool RollLearnCandidate(const BattleActor& actor, u8 learn_difficulty, bool learnable,
                                      sim::DeterministicRng& rng) noexcept {
    if (!learnable) {
        return rng.RangeU32(0u, 1u) == 0u;
    }
    const usize tier = std::min<usize>(learn_difficulty, kBattleLearnOdds.size() - 1u);
    const bool is_peco = actor.identity.character_id == kCharacterIdPeco;
    const u8 odds = is_peco ? kBattleLearnOddsPeco[tier] : kBattleLearnOdds[tier];
    return odds > 0u && rng.RangeU32(0u, static_cast<u32>(odds) - 1u) == 0u;
}

void StageControlStatuses(BattleActor& actor, u16 status_mask, u16 current, u16& pending, u16& cured) noexcept {
    if ((status_mask & kBattleStatusSleeping) != 0u && !HasAccessory(actor, kAccessorySleepWard) &&
        (current & (kBattleStatusEgg | kBattleStatusSleeping)) == 0u) {
        cured |= kSleepParalyzeCureMask;
        pending |= kBattleStatusSleeping;
    }
    if ((status_mask & kBattleStatusConfused) != 0u && !HasAccessory(actor, kAccessoryConfuseWard) &&
        (current & (kBattleStatusEgg | kBattleStatusSleeping | kBattleStatusConfused | kBattleStatusParalyzed)) == 0u) {
        pending |= kBattleStatusConfused;
    }
    if ((status_mask & kBattleStatusParalyzed) != 0u && (current & (kBattleStatusEgg | kBattleStatusParalyzed)) == 0u) {
        cured |= kSleepParalyzeCureMask;
        pending |= kBattleStatusParalyzed;
    }
    if ((status_mask & kBattleStatusEgg) != 0u && (current & kBattleStatusEgg) == 0u) {
        cured |= kEggCureOnApplyMask;
        pending |= kBattleStatusEgg;
        actor.flags.egg_counter = 0u;
    }
}

void StageMinorStatuses(const BattleActor& actor, u16 status_mask, u16 current, u16& pending) noexcept {
    const u16 simple_bits = static_cast<u16>(kBattleStatusPoisoned | kBattleStatusRegenHalf);
    pending |= static_cast<u16>((status_mask & simple_bits) & static_cast<u16>(~current));
    if ((status_mask & kBattleStatusBlind) != 0u && !HasAccessory(actor, kAccessoryBlindWard) &&
        actor.equipment.Get(party::EquipSlot::Helm) != kHelmetBlindWard &&
        (current & (kBattleStatusEgg | kBattleStatusBlind | kBattleStatusParalyzed)) == 0u) {
        pending |= kBattleStatusBlind;
    }
    if ((status_mask & kBattleStatusSilenced) != 0u &&
        (current & (kBattleStatusEgg | kBattleStatusSilenced | kBattleStatusParalyzed)) == 0u) {
        pending |= kBattleStatusSilenced;
    }
}

} // namespace

bool CombatResolver::ApplyStatusWithExclusion(BattleRoster& roster, BattlerId target, u16 status_mask) noexcept {
    BattleActor* actor = roster.Find(target);
    if (actor == nullptr || !actor->vitals.Alive()) return false;

    const u16 current = static_cast<u16>(actor->ailments.mask);
    u16 pending = 0u;
    u16 cured = 0u;
    StageMinorStatuses(*actor, status_mask, current, pending);
    StageControlStatuses(*actor, status_mask, current, pending, cured);
    if (pending == 0u) return false;

    actor->ailments.mask = static_cast<u32>((current & static_cast<u16>(~cured)) | pending);
    for (usize bit = 0u; bit < StatusAilments::kSlotCount; ++bit) {
        if ((pending & static_cast<u16>(1u << bit)) != 0u) {
            actor->ailments.turns[bit] = 0u;
        }
    }
    return true;
}

i32 CombatResolver::PilferAgiScale(i64 agi_diff) noexcept {
    constexpr i64 kTier8Min = 49;
    constexpr i64 kTier7Min = 29;
    constexpr i64 kTier6Min = 19;
    constexpr i64 kTier5Min = 9;
    constexpr i64 kTier4Min = -10;
    constexpr i64 kTier3Min = -20;
    constexpr i64 kTier2Min = -30;
    constexpr i64 kTier1Min = -50;
    constexpr i32 kScaleTier8 = 12;
    constexpr i32 kScaleTier7 = 11;
    constexpr i32 kScaleTier6 = 10;
    constexpr i32 kScaleTier5 = 9;
    constexpr i32 kScaleTier4 = 8;
    constexpr i32 kScaleTier3 = 7;
    constexpr i32 kScaleTier2 = 6;
    constexpr i32 kScaleTier1 = 5;
    constexpr i32 kScaleTier0 = 4;

    if (agi_diff >= kTier8Min) return kScaleTier8;
    if (agi_diff >= kTier7Min) return kScaleTier7;
    if (agi_diff >= kTier6Min) return kScaleTier6;
    if (agi_diff >= kTier5Min) return kScaleTier5;
    if (agi_diff >= kTier4Min) return kScaleTier4;
    if (agi_diff >= kTier3Min) return kScaleTier3;
    if (agi_diff >= kTier2Min) return kScaleTier2;
    if (agi_diff >= kTier1Min) return kScaleTier1;
    return kScaleTier0;
}

bool CombatResolver::RollPilferSuccess(i64 attacker_agi, i64 defender_agi, u8 steal_rate_rank,
                                       sim::DeterministicRng& rng) noexcept {
    if (steal_rate_rank == 0u) return false;
    const usize idx = std::min<usize>(steal_rate_rank, kPilferOddsScale.size() - 1u);
    const i32 threshold = kPilferOddsScale[idx] * PilferAgiScale(attacker_agi - defender_agi);
    if (threshold <= 0) return false;
    const i32 roll = static_cast<i32>(rng.NextU32() & kPilferByteMask);
    return roll < threshold;
}

BattlerId CombatResolver::ResolveInfluenceTarget(const BattleRoster& roster, const InfluenceState& influence,
                                                 BattlerId acting, BattlerId chosen_target, bool is_aoe,
                                                 bool self_only) noexcept {
    if (!influence.active || !influence.target.Valid() || influence.target == acting) return chosen_target;
    const BattleActor* inf_target = roster.Find(influence.target);
    if (inf_target == nullptr || !inf_target->vitals.Alive()) return chosen_target;

    const BattleActor* actor = roster.Find(acting);
    if (actor == nullptr) return chosen_target;
    if (actor->combatant.is_ally) return influence.target;

    const bool enemy_susceptible = actor->stats.intelligence < kInfluenceMinEnemyInt ||
                                   (actor->ailments.mask & kBattleStatusConfused) != 0u || actor->flags.berserk_charge;
    if (!enemy_susceptible || is_aoe || self_only) return chosen_target;
    return influence.target;
}

BattlerId CombatResolver::PickWeretigerTarget(const BattleRoster& roster, BattlerId actor, Span<const BattlerId> allies,
                                              Span<const BattlerId> enemies, sim::DeterministicRng& rng) {
    const BattleActor* acting = roster.Find(actor);
    const u8 charge =
        acting != nullptr ? std::min<u8>(acting->flags.weretiger_turns, kMaxWeretigerPartyAttackWeight) : 0u;

    ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> other_allies{};
    for (const BattlerId id : allies) {
        if (id == actor) continue;
        if (const BattleActor* a = roster.Find(id); a != nullptr && a->vitals.Alive()) other_allies.push_back(id);
    }
    if (!other_allies.empty() && rng.RangeU32(0u, kWeretigerTargetRollMod - 1u) < charge) {
        return other_allies[rng.Index(other_allies.size())];
    }

    ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> living_enemies{};
    for (const BattlerId id : enemies) {
        if (const BattleActor* e = roster.Find(id); e != nullptr && e->vitals.Alive()) living_enemies.push_back(id);
    }
    if (!living_enemies.empty()) {
        return living_enemies[rng.Index(living_enemies.size())];
    }
    return kInvalidBattlerId;
}

SkillLearnOutcome CombatResolver::PickSkillLearner(BattleRoster& roster, BattlerId enemy_caster, u32 ability_id,
                                                   u8 learn_difficulty, bool learnable, BattlerId direct_target,
                                                   bool target_all, Span<const BattlerId> allies,
                                                   Span<const u32> party_learned_skills, sim::DeterministicRng& rng) {
    SkillLearnOutcome out{.ability_id = ability_id};
    if (ability_id == 0u || (learnable && IsSkillAlreadyKnown(party_learned_skills, ability_id))) return out;

    if (!target_all && direct_target.Valid()) {
        if (BattleActor* direct = roster.Find(direct_target);
            direct != nullptr && IsLearnerEligible(*direct, enemy_caster) &&
            RollLearnCandidate(*direct, learn_difficulty, learnable, rng)) {
            direct->flags.learning_pending = true;
            out.picked = true;
            out.learner = direct_target;
            return out;
        }
    }

    ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> candidates{};
    for (const BattlerId aid : allies) {
        const BattleActor* member = roster.Find(aid);
        if (member == nullptr || !IsLearnerEligible(*member, enemy_caster)) continue;
        if (RollLearnCandidate(*member, learn_difficulty, learnable, rng)) {
            candidates.push_back(aid);
        }
    }
    if (candidates.empty()) return out;

    const BattlerId picked = candidates[rng.Index(candidates.size())];
    if (BattleActor* winner = roster.Find(picked)) {
        winner->flags.learning_pending = true;
        out.picked = true;
        out.learner = picked;
    }
    return out;
}

SkillLearnOutcome CombatResolver::LearnPendingSkills(BattleRoster& roster, Span<const BattlerId> allies, u32 ability_id,
                                                     bool learnable, party::PartyRoster* party_roster,
                                                     std::vector<u32>* party_learned_skills) {
    SkillLearnOutcome out{.ability_id = ability_id};
    for (const BattlerId aid : allies) {
        BattleActor* member = roster.Find(aid);
        if (member == nullptr || !member->flags.learning_pending) continue;
        member->flags.learning_pending = false;
        if (!member->vitals.Alive() || (member->ailments.mask & kBlockedLearnerStatusMask) != 0u) continue;
        out.picked = true;
        out.learner = aid;
        if (!learnable) {
            out.cant_learn_notice = true;
            continue;
        }
        const bool already_known =
            party_learned_skills != nullptr && IsSkillAlreadyKnown(*party_learned_skills, ability_id);
        if (already_known) continue;
        if (party_roster != nullptr && member->source_character.has_value()) {
            if (party::Character* ch = party_roster->Find(*member->source_character)) {
                (void)ch->progression.AddEnemySkill(ability_id);
            }
        }
        if (party_learned_skills != nullptr) {
            party_learned_skills->push_back(ability_id);
        }
        out.learned = true;
    }
    return out;
}

RoundEnd::DragonUpkeepOrderOutcome CombatResolver::StepDragonUpkeep(BattleRoster& roster, BattlerId actor, i64 ap_regen,
                                                                    const CombatOptions& opts,
                                                                    party::PartyRoster* party_roster) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr || !member->active_dragon.active) return {};
    const bool fix_order = opts.fixes != nullptr && opts.fixes->fix_dragon_upkeep_order;
    const auto res =
        RoundEnd::StepDragonUpkeepAndRegen(member->vitals.ap, member->stats.max_ap,
                                           static_cast<i64>(member->active_dragon.ap_per_turn), ap_regen, fix_order);
    member->vitals.ap = res.ap_after;
    if (res.dragon_reverted) {
        member->active_dragon.saved_base.ApplyTo(member->base);
        member->active_dragon.active = false;
        member->active_dragon.berserk = false;
        member->active_dragon.controlled = true;
        member->active_dragon.ap_per_turn = 0u;
        member->dragon_form.active = false;
        member->dirty_stats = true;
        (void)roster.RecomputeStats(actor);
        if (party_roster != nullptr && member->source_character.has_value()) {
            if (party::Character* ch = party_roster->Find(*member->source_character)) {
                (void)party::DragonCatalog::Revert(*ch);
            }
        }
    }
    return res;
}

bool CombatResolver::StepRoundEndEggHatch(BattleRoster& roster, BattlerId actor) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr || !member->vitals.Alive() || (member->ailments.mask & kBattleStatusEgg) == 0u) {
        return false;
    }
    ++member->flags.egg_counter;
    if (member->flags.egg_counter < RoundEnd::kEggHatchTurns) return false;
    member->flags.egg_counter = 0u;
    member->vitals.hp = member->stats.max_hp;
    member->vitals.ap = member->stats.max_ap;
    member->ailments.mask &= ~static_cast<u32>(RoundEnd::kEggCureMask);
    return true;
}

bool CombatResolver::StepRoundEndBerserkCharge(BattleRoster& roster, BattlerId actor, sim::EventBus* bus) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr || !member->vitals.Alive() || !member->flags.berserk_charge) return false;
    ++member->flags.charge_counter;
    if (member->flags.charge_counter < RoundEnd::kChargeKoTurns) return false;
    member->flags.charge_counter = 0u;
    member->flags.berserk_charge = false;
    member->dirty_stats = true;
    (void)roster.RecomputeStats(actor);
    bool fainted = false;
    ApplyDamageAndEvents(roster, kInvalidBattlerId, actor, member->vitals.hp, false, false, bus, fainted);
    return fainted;
}

u32 CombatResolver::TickRoundEndStatusRecovery(BattleRoster& roster, BattlerId actor, sim::DeterministicRng& rng,
                                               const StatusFade& fade_rules) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr || !member->vitals.Alive() || member->ailments.mask == 0u) return 0u;
    constexpr std::array<u16, 2> kAutoStatuses{kBattleStatusSleeping, kBattleStatusConfused};
    const u32 resist = member->affinity.resistance[kStatusResistSlot];
    u32 recovered_mask = 0u;
    for (const u16 bit : kAutoStatuses) {
        if ((member->ailments.mask & bit) == 0u) continue;
        const auto slot = static_cast<usize>(std::countr_zero(static_cast<u32>(bit)));
        if (slot >= StatusAilments::kSlotCount) continue;
        const u8 counter = member->ailments.turns[slot];
        const i32 chance_roll = static_cast<i32>(rng.Range(0u, kStatusChanceRollMax));
        const i32 resist_roll = static_cast<i32>(rng.Range(0u, kStatusResistRollMax));
        const bool recovered = fade_rules.RollRecovery(counter, resist, chance_roll, resist_roll);
        const auto rec =
            RoundEnd::RecoverStatusDefault(static_cast<u16>(member->ailments.mask), counter, bit, recovered);
        member->ailments.mask = rec.status;
        member->ailments.turns[slot] = rec.counter;
        if (rec.recovered) recovered_mask |= bit;
    }
    return recovered_mask;
}

void CombatResolver::ResetFocusAndMeditation(BattleRoster& roster, BattlerId actor, ActionKind kind,
                                             u32 action_id) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr) return;
    const bool is_focus = (kind == ActionKind::Ability && action_id == kAbilityFocus);
    const bool is_meditation = (kind == ActionKind::Ability && action_id == kAbilityMeditation);
    if (!is_focus && member->flags.power_boost) {
        member->flags.focus_counter = 0u;
        member->flags.power_boost = false;
    }
    if (!is_meditation && member->flags.meditation) {
        member->flags.meditation_counter = 0u;
        member->flags.meditation = false;
    }
}

} // namespace bof3::battle
