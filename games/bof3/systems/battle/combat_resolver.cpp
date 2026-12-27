#include "combat_resolver.hpp"

#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::battle {
using namespace core::literals;
namespace {

constexpr i64 kVanillaDamageCap = 9999;
constexpr i32 kPhysicalCritBasePct = 6;
constexpr i32 kLuckyCritBonusPct = 3;
constexpr i32 kMaxRetailStat = 32767;
constexpr i64 kMaxRetailInt = 65535;
constexpr i64 kCritBonusDiv = 4;
constexpr usize kHolyResistIndex = 5u;
constexpr i64 kPercentFull = 100;
constexpr i64 kMagicScaleUnit = 100;
constexpr i64 kMagicRateDivisor = 10000;
constexpr i64 kMagicDefDivisor = 5;
constexpr i64 kMagicDefMinPct = 50;
constexpr i64 kStatusThresholdBase = 50;
constexpr i64 kStatusThresholdMax = 100;
constexpr i64 kStatusRateBase = 100;
constexpr i64 kStatusRateMin = 25;
constexpr i64 kDefaultAgility = 10;
constexpr u8 kDefaultEscapeGuaranteedAttempt = 3u;
constexpr i64 kLowHpThresholdDiv = 4;
constexpr i64 kMaxAgiDiff = 1000;
constexpr u64 kMaxEscapeRoll = 63u;
constexpr u64 kBaseDamageRollMax = 7u;
constexpr u64 kMaxRandomStyle = 1u;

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
    if (aff == nullptr || (elements & kBattleElementMask) == 0u) return static_cast<i32>(kPercentFull);
    std::array<u8, kElementRankCount> ranks{};
    ranks.fill(kDefaultElementRank);
    for (usize i = 0u; i < kElementRankCount; ++i) ranks[i] = aff->resistance[i];
    return ElementDamagePercent(ranks, elements);
}

void AttachPercentStatMod(sim::EntityStore& reg, sim::Entity e, core::StrID source, party::StatKind stat, f64 pct) {
    if (e == sim::kNullEntity || !reg.valid(e) || pct == 0.0) return;
    party::AttachModifier(
        reg, e,
        party::StatModifier{.source_id = source, .stat = stat, .op = party::ModifierOp::PercentAdd, .value = pct});
}

void ApplyChainFormation(sim::EntityStore& reg, Span<const sim::Entity> party_slots, const FormationLayout3D& spec,
                         core::StrID source) {
    if (party_slots.empty()) return;
    const auto* lead = reg.try_get<party::BaseAttributes>(party_slots[0]);
    const f64 lead_agi = lead != nullptr ? static_cast<f64>(lead->agility) : static_cast<f64>(kDefaultAgility);
    for (const sim::Entity e : party_slots) {
        AttachPercentStatMod(reg, e, source, party::StatKind::Defense, spec.party_def_pct);
        party::AttachModifier(reg, e,
                              party::StatModifier{.source_id = source,
                                                  .stat = party::StatKind::Agility,
                                                  .op = party::ModifierOp::Override,
                                                  .value = lead_agi});
    }
}

void ApplyMagicFormation(sim::EntityStore& reg, Span<const sim::Entity> party_slots, const FormationLayout3D& spec,
                         core::StrID source) {
    if (!party_slots.empty()) {
        AttachPercentStatMod(reg, party_slots[0], source, party::StatKind::Intelligence, spec.front_int_pct);
    }
    if (party_slots.size() >= 2u) {
        AttachPercentStatMod(reg, party_slots[1], source, party::StatKind::Intelligence, spec.front_int_pct);
    }
    for (usize i = 2u; i < party_slots.size(); ++i) {
        AttachPercentStatMod(reg, party_slots[i], source, party::StatKind::Intelligence, spec.slot2_int_pct);
    }
}

[[nodiscard]] i64 AvgTeamAgility(const sim::EntityStore& reg, Span<const sim::Entity> team) noexcept {
    i64 sum = 0;
    i64 count = 0;
    for (const sim::Entity e : team) {
        if (e == sim::kNullEntity || !reg.valid(e)) continue;
        const auto* v = reg.try_get<party::Vitals>(e);
        if (v == nullptr || !v->Alive()) continue;
        const auto* r = reg.try_get<party::ResolvedAttributes>(e);
        sum += r != nullptr ? r->agility : kDefaultAgility;
        ++count;
    }
    return count > 0 ? (sum / count) : kDefaultAgility;
}

[[nodiscard]] bool TeamLowHp(const sim::EntityStore& reg, Span<const sim::Entity> team) noexcept {
    return std::ranges::any_of(team, [&reg](sim::Entity e) {
        if (e == sim::kNullEntity || !reg.valid(e)) return false;
        const auto* v = reg.try_get<party::Vitals>(e);
        const auto* r = reg.try_get<party::ResolvedAttributes>(e);
        return v != nullptr && r != nullptr && v->Alive() && v->hp * kLowHpThresholdDiv <= r->max_hp;
    });
}

} // namespace

const FormationLayout3D& CombatResolver::FormationSpec(FormationId id) noexcept {
    const auto idx = static_cast<usize>(id);
    return kFormations[idx < kFormationCount ? idx : 0u];
}

StrView CombatResolver::FormationName(FormationId id) noexcept {
    constexpr std::array<StrView, kFormationCount> kNames{"Normal", "Attack", "Defense", "Chain", "Magic", "Refuge"};
    const auto idx = static_cast<usize>(id);
    return idx < kNames.size() ? kNames[idx] : "Normal";
}

void CombatResolver::ApplyFormationBonuses(sim::EntityStore& reg, Span<const sim::Entity> party_slots, FormationId id) {
    const FormationLayout3D& spec = FormationSpec(id);
    const core::StrID source = "bof3.formation"_id;
    for (const sim::Entity e : party_slots) {
        if (e != sim::kNullEntity && reg.valid(e)) party::DetachModifiersBySource(reg, e, source);
    }
    if (id == FormationId::Attack && !party_slots.empty()) {
        AttachPercentStatMod(reg, party_slots[0], source, party::StatKind::Power, spec.slot0_pwr_pct);
        AttachPercentStatMod(reg, party_slots[0], source, party::StatKind::Defense, spec.slot0_def_pct);
    } else if (id == FormationId::Defense) {
        for (const sim::Entity e : party_slots) {
            AttachPercentStatMod(reg, e, source, party::StatKind::Agility, spec.party_agl_pct);
        }
    } else if (id == FormationId::Chain) {
        ApplyChainFormation(reg, party_slots, spec, source);
    } else if (id == FormationId::Magic) {
        ApplyMagicFormation(reg, party_slots, spec, source);
    }
    (void)party::ResolveDirtyStats(reg);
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

bool CombatResolver::TargetIsUndead(const sim::EntityStore& reg, sim::Entity target) noexcept {
    if (const auto* flags = reg.try_get<CombatFlags>(target)) return flags->undead;
    if (const auto* aff = reg.try_get<ElementalAffinity>(target)) {
        return aff->resistance[kHolyResistIndex] == 0u;
    }
    return false;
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

void CombatResolver::ApplyDamageAndEvents(sim::EntityStore& reg, sim::Entity attacker, sim::Entity defender,
                                          i64 signed_delta, bool critical, bool missed, sim::EventBus* bus,
                                          bool& out_fainted) noexcept {
    out_fainted = false;
    const bool healed = signed_delta < 0;
    const i64 mag = signed_delta < 0 ? -signed_delta : signed_delta;
    if (!missed) {
        if (auto* vitals = reg.try_get<party::Vitals>(defender)) {
            const auto* stats = reg.try_get<party::ResolvedAttributes>(defender);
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

namespace {

[[nodiscard]] i32 ResolvePhysicalCritChance(const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
                                            bool target_is_ally, const CombatOptions& opts) noexcept {
    const i32 base_crit = std::max(kPhysicalCritBasePct, static_cast<i32>(std::llround(atk.crit_rate)));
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
    req.enemy_base_level = static_cast<i32>(std::max<i64>(1, atk.level));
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
    const i64 mult = kRetailPhysicalMultipliers[static_cast<usize>(rng.Range(0u, kBaseDamageRollMax))];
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

} // namespace

i64 CombatResolver::RollPhysicalDamage(const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
                                       u32 party_defense, u16 target_status, bool charging, bool guarding,
                                       FormationId formation, bool target_is_ally, const CombatFlags& atk_flags,
                                       const CombatFlags& def_flags, const CombatOptions& opts,
                                       sim::DeterministicRng& rng, bool& out_crit) const noexcept {
    out_crit = false;
    const auto low_roll = static_cast<i32>(rng.Range(0u, 1u));
    if (!opts.vanilla_caps &&
        (atk.power > kMaxRetailStat || def.defense > kMaxRetailStat || atk.level > kMaxRetailStat)) {
        return RollPhysicalDamageUnlocked(atk, def, charging, guarding, formation, target_is_ally, atk_flags, def_flags,
                                          opts, rng, out_crit);
    }

    const auto raw_power = static_cast<i32>(std::clamp<i64>(atk.power, 1, kMaxRetailStat));
    const auto raw_def = static_cast<i32>(std::clamp<i64>(def.defense, 0, kMaxRetailStat));

    i32 base_raw = 0;
    if (target_is_ally) {
        base_raw = m_damage_rules.party_base_damage(BattlePartyBaseDamageInput{
            .power = raw_power,
            .defense = raw_def,
            .party_defense = party_defense,
            .skip_reduction = atk_flags.skip_def_reduction,
            .attacker_level = static_cast<i32>(std::clamp<i64>(atk.level, 1, kMaxRetailStat)),
            .band_divisors = kRetailDamageBandDivisors,
            .random_style = static_cast<i32>(rng.Range(0u, kMaxRandomStyle)),
            .random_low = low_roll,
        });
    } else {
        base_raw = m_damage_rules.base_damage(BattleBaseDamageInput{
            .power = raw_power,
            .defense = raw_def,
            .skip_reduction = atk_flags.skip_def_reduction,
            .random_low = low_roll,
        });
    }

    const i32 mult = kRetailPhysicalMultipliers[static_cast<usize>(rng.Range(0u, kBaseDamageRollMax))];
    i32 dmg = m_damage_rules.scale_damage(BattleScaleDamageInput{
        .damage = base_raw,
        .multiplier = mult,
        .elements = 0u,
        .element_modifier = static_cast<i32>(kPercentFull),
        .holy_rate = static_cast<i32>(kPercentFull),
    });
    dmg = m_damage_rules.family_damage(BattleFamilyDamageInput{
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
        const i32 crit_bonus =
            m_damage_rules.base_damage({raw_power, raw_def, true, low_roll}) / static_cast<i32>(kCritBonusDiv);
        dmg = m_damage_rules.critical_damage(BattleCriticalInput{.damage = dmg, .bonus = crit_bonus});
        out_crit = true;
    }

    dmg = ApplyPhysicalMitigation(m_damage_rules, dmg, formation, target_is_ally, target_status, guarding);
    dmg = m_damage_rules.critical_minimum_damage(BattleMinimumDamageInput{.damage = dmg, .raises = out_crit});
    if (out_crit && !def_flags.damage_immune && opts.fixes != nullptr && opts.fixes->fix_crit_defense_bypass) {
        const i32 non_crit =
            ApplyPhysicalMitigation(m_damage_rules, pre_crit_dmg, formation, target_is_ally, target_status, guarding);
        dmg = std::max<i32>(dmg, non_crit + 1);
    }
    dmg = m_damage_rules.immune_damage(BattleImmuneInput{.damage = dmg, .immune = def_flags.damage_immune});
    if (def_flags.damage_immune) return 0;

    const i64 scaled =
        ApplyPhysicalScalingPlan(std::max<i64>(1, static_cast<i64>(dmg)), atk, def, target_is_ally, opts);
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
    i64 damage = static_cast<i64>(std::llround(scaled));

    const i64 mdef_mult = std::max<i64>(kMagicDefMinPct, kPercentFull - (eff_target_int / kMagicDefDivisor));
    damage = (damage * mdef_mult) / kPercentFull;

    const i32 elem_mod = ElementModPercent(elements, affinity);
    damage = (damage * static_cast<i64>(elem_mod)) / kPercentFull;

    const i64 rate = kRetailMagicRates[static_cast<usize>(rng.Range(0u, kBaseDamageRollMax))];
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
    const i64 pct = std::clamp<i64>((threshold * rate * resist) / kMagicRateDivisor, 0, kPercentFull);
    return rng.RollPercent(static_cast<i32>(pct), false);
}

EscapeOutcome CombatResolver::AttemptEscape(const sim::EntityStore& reg, Span<const sim::Entity> allies,
                                            Span<const sim::Entity> enemies, u8 attempt_number, bool is_scripted,
                                            bool preemptive, const CombatOptions& opts,
                                            sim::DeterministicRng& rng) noexcept {
    EscapeOutcome out{.attempted = true};
    if (is_scripted) return out;
    if (attempt_number >= kDefaultEscapeGuaranteedAttempt || preemptive) {
        out.escaped = true;
        out.chance = static_cast<u8>(kPercentFull);
        return out;
    }
    const i64 party_agi = AvgTeamAgility(reg, allies);
    const i64 enemy_agi = AvgTeamAgility(reg, enemies);
    const auto diff = static_cast<i32>(std::clamp<i64>(party_agi - enemy_agi, -kMaxAgiDiff, kMaxAgiDiff));
    const bool low_hp = TeamLowHp(reg, allies);
    const u8 eff_attempt = (opts.fixes != nullptr && opts.fixes->fix_escape_attempt_overflow && attempt_number >= 2u)
                               ? 2u
                               : attempt_number;
    const u8 chance64 = BattleEscapeChance(diff, eff_attempt, low_hp);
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

ExamineReport CombatResolver::BuildExamineReport(const sim::EntityStore& reg, const GameContent* content,
                                                 sim::Entity target) const noexcept {
    ExamineReport r{};
    if (target == sim::kNullEntity || !reg.valid(target)) return r;
    r.valid = true;
    r.target = target;
    const auto* comb = reg.try_get<Combatant>(target);
    const Enemy* enemy_def = comb != nullptr ? FindEnemyDef(content, comb->enemy_id) : nullptr;
    if (enemy_def != nullptr) {
        r.name = enemy_def->name;
        r.level = static_cast<i64>(enemy_def->level);
        r.drop = enemy_def->drop;
        r.steal = enemy_def->steal;
    }
    if (const auto* v = reg.try_get<party::Vitals>(target)) {
        r.hp = v->hp;
        r.ap = v->ap;
    }
    if (const auto* stats = reg.try_get<party::ResolvedAttributes>(target)) {
        r.max_hp = stats->max_hp;
        r.max_ap = stats->max_ap;
        if (r.level <= 1) r.level = stats->level;
    }
    if (const auto* aff = reg.try_get<ElementalAffinity>(target)) r.resistances = aff->resistance;
    return r;
}

i64 CombatResolver::ApplyPoisonTick(sim::EntityStore& reg, sim::Entity actor, sim::EventBus* bus) noexcept {
    if (actor == sim::kNullEntity || !reg.valid(actor)) return 0;
    auto* vitals = reg.try_get<party::Vitals>(actor);
    if (vitals == nullptr || !vitals->Alive()) return 0;
    const i64 dmg = std::max<i64>(1, BattlePoisonDamage(vitals->hp));
    vitals->hp = std::max<i64>(0, vitals->hp - dmg);
    if (bus != nullptr) {
        bus->Emit<DamageDealt>(DamageDealt{.attacker = sim::kNullEntity, .defender = actor, .amount = dmg});
        if (!vitals->Alive()) {
            const bool is_ally = reg.all_of<Combatant>(actor) && reg.get<Combatant>(actor).is_ally;
            bus->Emit<CombatantFainted>(CombatantFainted{.actor = actor, .is_ally = is_ally});
        }
    }
    return dmg;
}

} // namespace bof3::battle
