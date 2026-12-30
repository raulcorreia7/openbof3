#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>

#include "combat_resolver_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace bof3::battle {
using namespace ::core::literals;
namespace {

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
constexpr u32 kPilferByteMask = 0xFFu;

constexpr auto kRetailDamageBandDivisors =
    std::to_array<u8>({0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x0Eu, 0x0Fu, 0x10u, 0x12u, 0x14u});
constexpr auto kRetailPhysicalMultipliers = std::to_array<i32>({218, 230, 243, 256, 269, 282, 294, 307});
constexpr auto kRetailMagicRates = std::to_array<i64>({85, 90, 95, 100, 105, 110, 115, 120});
constexpr auto kRetailStatusResistRates = std::to_array<i64>({150, 150, 100, 75, 50, 25, 0, 0});
constexpr auto kPilferOddsScale = std::to_array<i32>({0, 1, 3, 6, 12, 16, 32, 32});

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
        if (actor == nullptr || !actor->vitals.Alive() || actor->combatant.escaped || actor->flags.fused_into_dragon)
            continue;
        sum = SaturatingAdd(sum, actor->stats.agility);
        ++count;
    }
    return count > 0 ? (sum / count) : kDefaultAgility;
}

[[nodiscard]] bool TeamLowHp(const BattleRoster& roster, Span<const BattlerId> team) noexcept {
    return std::ranges::any_of(team, [&roster](BattlerId id) {
        const BattleActor* actor = roster.Find(id);
        return actor != nullptr && actor->vitals.Alive() && !actor->combatant.escaped &&
               !actor->flags.fused_into_dragon && actor->vitals.hp <= actor->stats.max_hp / kLowHpThresholdDiv;
    });
}

[[nodiscard]] i32 ResolvePhysicalCritChance(const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
                                            bool target_is_ally, const CombatOptions& opts) noexcept {
    const i32 base_crit = std::clamp(::core::math::RoundI32(atk.crit_rate), 0, kPercentFullI32);
    const i32 rng_bonus = opts.rng_mode == sim::RngMode::Lucky ? kLuckyCritBonusPct : 0;
    i32 crit_pct = base_crit + rng_bonus;
    if (opts.scaling != nullptr && opts.scaling->IsActive()) {
        crit_pct = extras::EvaluateUnifiedPhysicalCritPct(*opts.scaling, base_crit, atk.agility, def.agility,
                                                          !target_is_ally, opts.party_avg_level, rng_bonus);
    }
    if (opts.rules != nullptr) {
        const std::array<std::pair<StrView, f64>, 2u> params{{
            {"agility", static_cast<f64>(atk.agility)},
            {"target_agility", static_cast<f64>(def.agility)},
        }};
        const auto ruled = bof3::core::EvaluateLuauRule(opts.rules, "battle.crit"_id, static_cast<f64>(crit_pct),
                                                        target_is_ally ? "enemy" : "party", params);
        if (ruled.cancelled) return 0;
        crit_pct = ::core::ClampTo<i32>(::core::math::RoundI32(ruled.value), 0, kPercentFullI32);
    }
    return crit_pct;
}

[[nodiscard]] i64 ApplyDamageRulePipelines(const sim::RulePipelineRegistry* rules, i64 damage, StrView tag,
                                           Span<const std::pair<StrView, f64>> params = {}) noexcept {
    if (rules == nullptr) return damage;
    f64 val = static_cast<f64>(damage);
    const auto dmg_res = bof3::core::EvaluateLuauRule(rules, "battle.damage"_id, val, tag, params);
    if (!dmg_res.cancelled) val = dmg_res.value;
    const auto cap_res = bof3::core::EvaluateLuauRule(rules, "bof3.damage_limit"_id, val, tag);
    if (!cap_res.cancelled) val = cap_res.value;
    const f64 clamped = std::clamp<f64>(val, static_cast<f64>(std::numeric_limits<i64>::min() / 2),
                                        static_cast<f64>(std::numeric_limits<i64>::max() / 2));
    return static_cast<i64>(std::llround(clamped));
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
                                             const CombatOptions& opts, sim::DeterministicRng& rng, bool& out_crit,
                                             u32 party_defense, u16 target_status, i32 low_roll) noexcept {
    constexpr i64 kMultDenom = 256;
    const i64 power = std::max<i64>(1, atk.power);
    const i64 defense = target_is_ally ? party_defense : std::max<i64>(0, def.defense);
    const i64 base = atk_flags.skip_def_reduction ? power : power - defense;
    i64 dmg = SaturatingAdd(std::max<i64>(0, base), low_roll);
    if (target_is_ally) {
        const auto band = opts.fixes && opts.fixes->fix_enemy_chip_band && base < 0
                              ? std::min(static_cast<usize>(-base / 5), kRetailDamageBandDivisors.size() - 1u)
                              : 0u;
        const i64 divisor = kRetailDamageBandDivisors[band];
        const i64 style = rng.RangeI32(0, kMaxRandomStyle) + 2;
        const i64 level = std::max<i64>(1, atk.level);
        dmg = SaturatingAdd(dmg, level / divisor * style + level % divisor * style / divisor);
    }
    const i64 mult = kRetailPhysicalMultipliers[rng.Index(kRetailPhysicalMultipliers.size())];
    dmg = SaturatingAdd(SaturatingMul(dmg / kMultDenom, mult), (dmg % kMultDenom * mult + kMultDenom / 2) / kMultDenom);
    if (atk_flags.demon_weapon && def_flags.demon_target) dmg = SaturatingMul(dmg, 2);
    if (atk_flags.dragon_weapon && def_flags.dragon_target) dmg = SaturatingMul(dmg, 2);
    if (charging) dmg = SaturatingMul(dmg, 2);
    const i32 crit_pct = ResolvePhysicalCritChance(atk, def, target_is_ally, opts);
    if (rng.RollPercent(crit_pct, !target_is_ally)) {
        dmg = SaturatingAdd(SaturatingMul(dmg, 2), SaturatingAdd(power, low_roll) / kCritBonusDiv);
        out_crit = true;
    }
    if (target_is_ally && formation == FormationId::Defense) dmg -= dmg / kCritBonusDiv;
    if ((target_status & kBattleStatusPoisoned) != 0u) dmg -= dmg / kCritBonusDiv;
    if (guarding) dmg = std::max<i64>(1, dmg / 2);
    if (def_flags.damage_immune) return 0;
    const i64 base_out = ApplyPhysicalScalingPlan(std::max<i64>(1, dmg), atk, def, target_is_ally, opts);
    return ApplyDamageRulePipelines(opts.rules, base_out, "physical");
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
    const i64 stacks = atk_flags.focus_counter;
    const i64 bonus = SaturatingAdd(SaturatingMul(base_power / 2, stacks), base_power % 2 * stacks / 2);
    const bool fix_enemy_focus = opts.fixes != nullptr && opts.fixes->fix_enemy_focus_stack;
    // Retail bug in Battle_CalcDamage: enemy Focus overwrites power instead of adding.
    if (target_is_ally && !fix_enemy_focus) return std::max<i64>(1, bonus);
    return SaturatingAdd(base_power, bonus);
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
    if ((item.flags & kItemFlagBuff) != 0u) return ItemEffectKind::Buff;
    if ((item.flags & kItemFlagDebuff) != 0u) return ItemEffectKind::Debuff;
    if ((item.flags & kItemFlagOffensive) != 0u || item.effect >= kItemEffectOffensiveMin ||
        (item.elements & kBattleElementMask) != 0u) {
        return ItemEffectKind::OffensiveDamage;
    }
    if ((item.flags & kItemFlagRevive) != 0u) return ItemEffectKind::Revive;
    if ((item.flags & kItemFlagHealAp) != 0u) return ItemEffectKind::HealAp;
    if ((item.flags & kItemFlagCureStatus) != 0u) return ItemEffectKind::CureStatus;
    return ItemEffectKind::HealHp;
}

i64 CombatResolver::DivideExperienceAmongSurvivors(i64 total_xp, usize survivor_count) noexcept {
    if (total_xp <= 0 || survivor_count == 0u) return 0;
    const auto count = static_cast<i64>(survivor_count);
    return total_xp / count + (total_xp % count != 0);
}

bool CombatResolver::TargetIsUndead(const BattleRoster& roster, BattlerId target) noexcept {
    const BattleActor* actor = roster.Find(target);
    if (actor == nullptr) return false;
    return actor->flags.undead || actor->affinity.resistance[kHolyResistIndex] == 0u;
}

void CombatResolver::ApplyDamageAndEvents(BattleRoster& roster, BattlerId attacker, BattlerId defender,
                                          i64 signed_delta, bool critical, bool missed, sim::EventBus* bus,
                                          bool& out_fainted) {
    out_fainted = false;
    const auto* recipient = roster.Find(defender);
    if (signed_delta > 0 && recipient && recipient->flags.boss_immune) signed_delta = 0;
    const bool healed = signed_delta < 0;
    const i64 mag = healed ? SaturatingMul(signed_delta, -1) : signed_delta;
    BattleActor* def = roster.Find(defender);
    if (!missed && def != nullptr) {
        const i64 max_hp = def->stats.max_hp > 0 ? def->stats.max_hp : def->vitals.hp;
        if (healed) {
            def->vitals.hp = std::min(max_hp, SaturatingAdd(def->vitals.hp, mag));
        } else {
            const bool was_alive = def->vitals.Alive();
            def->vitals.hp = std::max<i64>(0, def->vitals.hp - mag);
            if (was_alive && !def->vitals.Alive() && def->active_dragon.active) {
                (void)StepDragonUpkeep(roster, defender, 0, {});
            }
            out_fainted = was_alive && !def->vitals.Alive();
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

i64 CombatResolver::RollPhysicalDamage(const party::ResolvedAttributes& atk, const party::ResolvedAttributes& def,
                                       u32 party_defense, u16 target_status, bool charging, bool guarding,
                                       FormationId formation, bool target_is_ally, const CombatFlags& atk_flags,
                                       const CombatFlags& def_flags, const CombatOptions& opts,
                                       sim::DeterministicRng& rng, bool& out_crit) const noexcept {
    out_crit = false;
    const i32 low_roll = rng.RangeI32(0, 1);
    const i64 effective_power = ApplyFocusPowerModifier(atk.power, target_is_ally, atk_flags, opts);
    if (!opts.vanilla_caps && (effective_power > kMaxRetailStat || def.defense > kMaxRetailStat ||
                               atk.level > kMaxRetailStat || party_defense > kMaxRetailInt)) {
        auto boosted = atk;
        boosted.power = effective_power;
        return RollPhysicalDamageUnlocked(boosted, def, charging, guarding, formation, target_is_ally, atk_flags,
                                          def_flags, opts, rng, out_crit, party_defense, target_status, low_roll);
    }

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
    i64 scaled = ApplyPhysicalScalingPlan(std::max<i64>(1, dmg), atk, def, target_is_ally, opts);
    if (!m_formulas.normal_damage_modifier.Active()) {
        scaled = ApplyDamageRulePipelines(opts.rules, scaled, "physical");
    }
    return extras::VanillaCaps{.enabled = opts.vanilla_caps}.ClampDamage(scaled);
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

    i64 damage = SaturatingMul(clamped_power, SaturatingAdd(eff_caster_int, kMagicScaleUnit));
    const auto scale = [](i64 amount, i64 factor, i64 divisor) {
        return SaturatingAdd(SaturatingMul(amount / divisor, factor), amount % divisor * factor / divisor);
    };

    const i64 mdef_mult = std::max<i64>(kMagicDefMinPct, kPercentFull - (eff_target_int / kMagicDefDivisor));
    damage = scale(damage, mdef_mult, kPercentFull);

    const i32 elem_mod = ElementModPercent(elements, affinity);
    damage = scale(damage, elem_mod, kPercentFull);

    const i64 rate = kRetailMagicRates[rng.Index(kRetailMagicRates.size())];
    damage = scale(damage, rate, kMagicRateDivisor);

    if (target_is_ally && formation == FormationId::Defense && damage > 0) damage -= damage >> 2;
    if (guarding && damage > 0) damage /= 2;
    if (elem_mod > 0 && damage == 0) damage = 1;
    if (fix_mdef && elem_mod < 0 && damage >= 0) damage = -1;
    if (opts.rules != nullptr) {
        const std::array<std::pair<StrView, f64>, 2u> params{{
            {"elements", static_cast<f64>(elements)},
            {"target_is_ally", target_is_ally ? 1.0 : 0.0},
        }};
        damage = ApplyDamageRulePipelines(opts.rules, damage, "magic", params);
    }
    return extras::VanillaCaps{.enabled = opts.vanilla_caps}.ClampDamage(damage);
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

i32 CombatResolver::PilferAgiScale(i64 agi_diff) noexcept {
    constexpr std::array<std::pair<i64, i32>, 8u> kTiers{{
        {49, 12},
        {29, 11},
        {19, 10},
        {9, 9},
        {-10, 8},
        {-20, 7},
        {-30, 6},
        {-50, 5},
    }};
    constexpr i32 kPilferMinAgiScale = 4;
    for (const auto& [min_diff, scale] : kTiers) {
        if (agi_diff >= min_diff) return scale;
    }
    return kPilferMinAgiScale;
}

bool CombatResolver::RollPilferSuccess(i64 attacker_agi, i64 defender_agi, u8 steal_rate_rank,
                                       sim::DeterministicRng& rng) noexcept {
    if (steal_rate_rank == 0u) return false;
    const usize idx = std::min<usize>(steal_rate_rank, kPilferOddsScale.size() - 1u);
    const i64 difference = std::max<i64>(0, attacker_agi) - std::max<i64>(0, defender_agi);
    const i32 threshold = kPilferOddsScale[idx] * PilferAgiScale(difference);
    if (threshold <= 0) return false;
    const i32 roll = rng.RangeI32(0, static_cast<i32>(kPilferByteMask));
    return roll < threshold;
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
    if (opts.rules != nullptr) {
        const std::array<std::pair<StrView, f64>, 3u> params{{
            {"attempt", static_cast<f64>(eff_attempt)},
            {"agi_diff", static_cast<f64>(diff)},
            {"low_hp", low_hp ? 1.0 : 0.0},
        }};
        const auto ruled =
            bof3::core::EvaluateLuauRule(opts.rules, "battle.escape"_id, static_cast<f64>(chance64), "normal", params);
        if (ruled.cancelled) {
            out.chance = 0u;
            out.escaped = false;
            return out;
        }
        chance64 = static_cast<u8>(
            std::clamp<i64>(static_cast<i64>(std::llround(ruled.value)), 0, static_cast<i64>(kMaxEscapeRoll + 1u)));
    }
    out.chance = chance64;
    out.escaped = rng.Range(0u, kMaxEscapeRoll) <= chance64;
    return out;
}

} // namespace bof3::battle
