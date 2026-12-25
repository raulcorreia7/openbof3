#include "combat_resolver.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>

namespace bof3::battle {
using namespace core::literals;
namespace {

constexpr i64 kVanillaDamageCap = 9999;
constexpr u8 kDefaultEscapeGuaranteedAttempt = 3u;
constexpr i64 kLowHpThresholdDiv = 4;
constexpr i32 kPhysicalCritBasePct = 6;
constexpr i32 kLuckyCritBonusPct = 3;
constexpr i32 kMaxRetailStat = 32767;
constexpr i64 kMaxRetailInt = 65535;
constexpr u32 kMaxRetailElemPower = 255u;
constexpr i64 kMaxAgiDiff = 1000;
constexpr i64 kCritBonusDiv = 4;
constexpr i64 kFallbackItemMagnitude = 50;
constexpr u32 kFallbackAbilityPower = 24u;
constexpr usize kHolyResistIndex = 5u;
constexpr u8 kHolyNeutralRank = 5u;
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
constexpr f64 kMinHitPct = 10.0;
constexpr f64 kMaxHitPct = 100.0;
constexpr u64 kBaseDamageRollMax = 7u;
constexpr u64 kMaxEscapeRoll = 63u;
constexpr u64 kMaxRandomStyle = 1u;
constexpr u32 kAbilityFlagHeal = 1u << 0;
constexpr u32 kAbilityFlagRevive = 1u << 1;
constexpr u32 kAbilityFlagStatus = 1u << 2;
constexpr u32 kCureStatusMask = static_cast<u32>(kBattleStatusParalyzed | kBattleStatusBlind | kBattleStatusConfused |
                                                 kBattleStatusSleeping | kBattleStatusPoisoned);

// Verified against bof3-decomp src/overlays/battle/battle/03/battle_data.c.
constexpr auto kRetailDamageBandDivisors =
    std::to_array<u8>({0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x0Eu, 0x0Fu, 0x10u, 0x12u, 0x14u});
constexpr auto kRetailPhysicalMultipliers = std::to_array<i32>({218, 230, 243, 256, 269, 282, 294, 307});
// Verified against bof3-decomp src/overlays/battle/battle/15/battle_item_effects.c (g_BattleDamageRates[0..7]).
constexpr auto kRetailMagicRates = std::to_array<i64>({85, 90, 95, 100, 105, 110, 115, 120});
// Verified against bof3-decomp g_BattleElementHitRates[0..7] (status resistance).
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
    return static_cast<u32>(std::max<i64>(0, ((total / count) + target_defense) / 2));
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

[[nodiscard]] core::StrID MakeDropStackId(u32 category, u32 item_id) {
    const Str key = std::format("item.{}.{}", category, item_id);
    return core::StrID(key);
}

} // namespace

const FormationLayout3D& CombatResolver::FormationSpec(FormationId id) noexcept {
    const auto idx = static_cast<usize>(id);
    return kFormations[idx < kFormationCount ? idx : 0u];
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
    const core::StrID source = "bof3.formation"_id;
    for (const entt::entity e : party_slots) {
        if (e != entt::null && reg.valid(e)) systems::DetachModifiersBySource(reg, e, source);
    }
    if (id == FormationId::Attack && !party_slots.empty()) {
        AttachPercentStatMod(reg, party_slots[0], source, systems::StatKind::Power, spec.slot0_pwr_pct);
        AttachPercentStatMod(reg, party_slots[0], source, systems::StatKind::Defense, spec.slot0_def_pct);
    } else if (id == FormationId::Defense) {
        for (const entt::entity e : party_slots) {
            AttachPercentStatMod(reg, e, source, systems::StatKind::Agility, spec.party_agl_pct);
        }
    } else if (id == FormationId::Chain && !party_slots.empty()) {
        const auto* lead = reg.try_get<systems::BaseAttributes>(party_slots[0]);
        const f64 lead_agi = lead != nullptr ? static_cast<f64>(lead->agility) : static_cast<f64>(kDefaultAgility);
        for (const entt::entity e : party_slots) {
            AttachPercentStatMod(reg, e, source, systems::StatKind::Defense, spec.party_def_pct);
            systems::AttachModifier(reg, e,
                                    systems::StatModifier{.source_id = source,
                                                          .stat = systems::StatKind::Agility,
                                                          .op = systems::ModifierOp::Override,
                                                          .value = lead_agi});
        }
    } else if (id == FormationId::Magic) {
        if (!party_slots.empty()) {
            AttachPercentStatMod(reg, party_slots[0], source, systems::StatKind::Intelligence, spec.front_int_pct);
        }
        if (party_slots.size() >= 2u) {
            AttachPercentStatMod(reg, party_slots[1], source, systems::StatKind::Intelligence, spec.front_int_pct);
        }
        if (party_slots.size() >= kMaxPartySlots) {
            AttachPercentStatMod(reg, party_slots[2], source, systems::StatKind::Intelligence, spec.slot2_int_pct);
        }
    }
    (void)systems::ResolveDirtyStats(reg);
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
    // Exact retail Battle_VictoryExpSplit ceiling division: (*pool + count - 1) / count.
    return (total_xp + count - 1) / count;
}

bool CombatResolver::TargetIsUndead(const entt::registry& reg, entt::entity target) noexcept {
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

void CombatResolver::ApplyDamageAndEvents(entt::registry& reg, entt::entity attacker, entt::entity defender,
                                          i64 signed_delta, bool critical, bool missed, sim::EventBus* bus,
                                          bool& out_fainted) noexcept {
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
                                       u32 party_defense, u16 target_status, bool charging, bool guarding,
                                       FormationId formation, bool target_is_ally, const CombatFlags& atk_flags,
                                       const CombatFlags& def_flags, const CombatOptions& opts,
                                       sim::DeterministicRng& rng, bool& out_crit) const noexcept {
    out_crit = false;
    const auto low_roll = static_cast<i32>(rng.Range(0u, 1u));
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

    const i32 crit_pct = std::max(kPhysicalCritBasePct, static_cast<i32>(std::llround(atk.crit_rate))) +
                         (opts.rng_mode == sim::RngMode::Lucky ? kLuckyCritBonusPct : 0);
    if (rng.RollPercent(crit_pct, !target_is_ally)) {
        const i32 crit_bonus =
            m_damage_rules.base_damage({raw_power, raw_def, true, low_roll}) / static_cast<i32>(kCritBonusDiv);
        dmg = m_damage_rules.critical_damage(BattleCriticalInput{.damage = dmg, .bonus = crit_bonus});
        out_crit = true;
    }

    if (target_is_ally && formation == FormationId::Defense) dmg = m_damage_rules.formation_damage(dmg);
    if ((target_status & kBattleStatusPoisoned) != 0u) dmg = m_damage_rules.poison_reduction(dmg);
    dmg = m_damage_rules.status_minimum_damage(BattleStatusDamageInput{.damage = dmg, .status = target_status});
    dmg = m_damage_rules.critical_minimum_damage(BattleMinimumDamageInput{.damage = dmg, .raises = out_crit});
    if (guarding) dmg = std::max<i32>(1, dmg / 2);
    dmg = m_damage_rules.immune_damage(BattleImmuneInput{.damage = dmg, .immune = def_flags.damage_immune});
    if (def_flags.damage_immune) return 0;

    return ClampDamage(std::max<i64>(1, static_cast<i64>(dmg)), opts.vanilla_caps);
}

i64 CombatResolver::RollMagicDamage(i64 base_power, i64 caster_int, i64 target_int, u16 elements,
                                    const ElementalAffinity* affinity, FormationId formation, bool target_is_ally,
                                    bool guarding, bool damage_immune, const CombatOptions& opts,
                                    sim::DeterministicRng& rng) noexcept {
    if (damage_immune) return 0;
    const i64 clamped_power = std::max<i64>(1, base_power);
    const i64 clamped_caster_int = std::clamp<i64>(caster_int, 0, kMaxRetailInt);
    const i64 clamped_target_int = std::clamp<i64>(target_int, 0, kMaxRetailInt);

    // Exact retail Battle_RollActionDamage (battle_item_effects.c):
    // scale = (caster_int + 100) * 100; damage = (base_power * scale) / 100
    const i64 scale = (clamped_caster_int + kMagicScaleUnit) * kMagicScaleUnit;
    i64 damage = (clamped_power * scale) / kMagicScaleUnit;

    // Retail magic defense: multiplier = max(50, 100 - target_int / 5)
    const i64 mdef_mult = std::max<i64>(kMagicDefMinPct, kPercentFull - (clamped_target_int / kMagicDefDivisor));
    damage = (damage * mdef_mult) / kPercentFull;

    // Elemental affinity (can be 0 for immune, or -100 for absorb!).
    const i32 elem_mod = ElementModPercent(elements, affinity);
    damage = (damage * static_cast<i64>(elem_mod)) / kPercentFull;

    // 8-step retail variance table {85, 90, 95, 100, 105, 110, 115, 120} / 10000.
    const i64 rate = kRetailMagicRates[static_cast<usize>(rng.Range(0u, kBaseDamageRollMax))];
    damage = (damage * rate) / kMagicRateDivisor;

    if (target_is_ally && formation == FormationId::Defense && damage > 0) {
        damage -= damage >> 2;
    }
    if (guarding && damage > 0) {
        damage /= 2;
    }
    if (elem_mod > 0 && damage == 0) damage = 1;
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

namespace {

void ApplyHealOrReviveEffect(entt::registry& reg, entt::entity actor, entt::entity target, i64 magnitude,
                             bool is_revive, const CombatOptions& opts, sim::EventBus* bus, ActionOutcome& out) {
    const bool reverse = CombatResolver::TargetIsUndead(reg, target) && opts.heal_on_undead;
    if (is_revive && !reverse) {
        if (auto* v = reg.try_get<systems::Vitals>(target); v != nullptr && !v->Alive()) {
            const auto* r = reg.try_get<systems::ResolvedAttributes>(target);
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

void ResolveOffensiveItemEffect(entt::registry& reg, entt::entity actor, entt::entity target, i64 magnitude, u16 elems,
                                FormationId formation, const CombatOptions& opts, sim::DeterministicRng& rng,
                                sim::EventBus* bus, ActionOutcome& out) {
    const auto* atk = reg.try_get<systems::ResolvedAttributes>(actor);
    const auto* def = reg.try_get<systems::ResolvedAttributes>(target);
    const auto* def_comb = reg.try_get<Combatant>(target);
    const auto* def_flags = reg.try_get<CombatFlags>(target);
    const auto* aff = reg.try_get<ElementalAffinity>(target);
    const i64 caster_int = atk != nullptr ? atk->intelligence : 0;
    const i64 target_int = def != nullptr ? def->intelligence : 0;
    const bool target_is_ally = def_comb != nullptr && def_comb->is_ally;
    const bool guarding = def_comb != nullptr && def_comb->guarding;
    const bool immune = def_flags != nullptr && def_flags->damage_immune;

    const i64 dmg = CombatResolver::RollMagicDamage(magnitude, caster_int, target_int, elems, aff, formation,
                                                    target_is_ally, guarding, immune, opts, rng);
    bool fainted = false;
    CombatResolver::ApplyDamageAndEvents(reg, actor, target, dmg, false, false, bus, fainted);
    out.hit = true;
    out.healed = dmg < 0;
    out.fainted = fainted;
    out.total_amount = std::abs(dmg);
    out.hits_landed = 1u;
}

void ApplyMagicOnTarget(entt::registry& reg, entt::entity actor, entt::entity target, const Ability& ability,
                        const systems::ResolvedAttributes& atk, FormationId formation, const CombatOptions& opts,
                        sim::DeterministicRng& rng, sim::EventBus* bus, ActionOutcome& out) {
    const auto* def = reg.try_get<systems::ResolvedAttributes>(target);
    if (def == nullptr) return;
    const auto* def_comb = reg.try_get<Combatant>(target);
    const bool target_is_ally = def_comb != nullptr && def_comb->is_ally;
    const bool guarding = def_comb != nullptr && def_comb->guarding;
    const auto* def_flags = reg.try_get<CombatFlags>(target);
    const bool immune = def_flags != nullptr && def_flags->damage_immune;

    if ((ability.flags & (kAbilityFlagHeal | kAbilityFlagRevive)) != 0u) {
        const bool reverse = CombatResolver::TargetIsUndead(reg, target) && opts.heal_on_undead;
        const i32 heal_amt = CalculateHealAmount(static_cast<u8>(std::min<u32>(ability.power, kMaxRetailElemPower)),
                                                 static_cast<u16>(std::min<i64>(atk.intelligence, kMaxRetailInt)),
                                                 reverse ? 0u : kHolyNeutralRank);
        const i64 mag = std::max<i64>(1, std::abs(heal_amt));
        ApplyHealOrReviveEffect(reg, actor, target, mag, (ability.flags & kAbilityFlagRevive) != 0u, opts, bus, out);
        return;
    }
    if ((ability.flags & kAbilityFlagStatus) != 0u) {
        const auto* aff = reg.try_get<ElementalAffinity>(target);
        const u8 status_rank = aff != nullptr ? aff->resistance[6] : kDefaultElementRank;
        if (CombatResolver::RollStatusHit(atk.intelligence, def->intelligence, status_rank, rng)) {
            auto& st = reg.get_or_emplace<StatusAilments>(target);
            st.mask |= kBattleStatusPoisoned;
            out.status_applied = true;
            out.hit = true;
        }
        return;
    }
    const auto* aff = reg.try_get<ElementalAffinity>(target);
    const i64 dmg = CombatResolver::RollMagicDamage(static_cast<i64>(ability.power), atk.intelligence,
                                                    def->intelligence, static_cast<u16>(ability.elements), aff,
                                                    formation, target_is_ally, guarding, immune, opts, rng);
    bool fainted = false;
    CombatResolver::ApplyDamageAndEvents(reg, actor, target, dmg, false, false, bus, fainted);
    out.hit = true;
    out.healed = out.healed || (dmg < 0);
    out.fainted = out.fainted || fainted;
    out.total_amount += std::abs(dmg);
    ++out.hits_landed;
}

void TryResolveCounter(const CombatResolver& resolver, entt::registry& reg, entt::entity actor, entt::entity target,
                       const systems::ResolvedAttributes& atk, const systems::ResolvedAttributes& def, u32 party_def,
                       const Combatant* def_comb, bool target_is_ally, const CombatFlags& atk_flags,
                       const CombatFlags& def_flags, FormationId formation, const CombatOptions& opts,
                       sim::DeterministicRng& rng, sim::EventBus* bus, ActionOutcome& out) {
    if (!out.hit || out.fainted || !def_flags.can_counter) return;
    i32 chance = static_cast<i32>(def_flags.reprisal_pct);
    if (target_is_ally && formation == FormationId::Attack && def_comb != nullptr && def_comb->slot == 0u) {
        chance = std::min<i32>(static_cast<i32>(kPercentFull), chance * 2);
    }
    if (!rng.RollPercent(chance, target_is_ally)) return;
    bool ccrit = false;
    const auto* atk_st = reg.try_get<StatusAilments>(actor);
    const systems::ResolvedAttributes& counter_attacker = def;
    const systems::ResolvedAttributes& counter_defender = atk;
    const CombatFlags& counter_attacker_flags = def_flags;
    const CombatFlags& counter_defender_flags = atk_flags;
    const i64 cdmg = resolver.RollPhysicalDamage(
        counter_attacker, counter_defender, party_def, static_cast<u16>(atk_st != nullptr ? atk_st->mask : 0u), false,
        false, formation, !target_is_ally, counter_attacker_flags, counter_defender_flags, opts, rng, ccrit);
    bool afainted = false;
    CombatResolver::ApplyDamageAndEvents(reg, target, actor, cdmg, ccrit, false, bus, afainted);
    out.countered = true;
}

} // namespace

ActionOutcome CombatResolver::ResolveAttack(entt::registry& reg, entt::entity actor, entt::entity target,
                                            Span<const entt::entity> allies, FormationId formation,
                                            const CombatOptions& opts, sim::DeterministicRng& rng,
                                            sim::EventBus* bus) const {
    ActionOutcome out{.executed = true};
    if (target == entt::null || !reg.valid(target)) return out;
    const auto* atk = reg.try_get<systems::ResolvedAttributes>(actor);
    const auto* def = reg.try_get<systems::ResolvedAttributes>(target);
    if (atk == nullptr || def == nullptr) return out;

    auto* atk_flags_ptr = reg.try_get<CombatFlags>(actor);
    const bool charging = atk_flags_ptr != nullptr && atk_flags_ptr->charging;
    if (atk_flags_ptr != nullptr) atk_flags_ptr->charging = false;

    const auto* def_comb = reg.try_get<Combatant>(target);
    const bool guarding = def_comb != nullptr && def_comb->guarding;
    const bool target_is_ally = def_comb != nullptr && def_comb->is_ally;
    const u8 hits = atk_flags_ptr != nullptr ? std::max<u8>(1u, atk_flags_ptr->combo_hits) : 1u;
    const u32 party_def = ComputePartyDefenseAvg(reg, allies, def->defense);
    const auto* st = reg.try_get<StatusAilments>(target);
    const auto target_status = static_cast<u16>(st != nullptr ? st->mask : 0u);
    const auto* def_flags_ptr = reg.try_get<CombatFlags>(target);
    const CombatFlags atk_flags = atk_flags_ptr != nullptr ? *atk_flags_ptr : CombatFlags{};
    const CombatFlags def_flags = def_flags_ptr != nullptr ? *def_flags_ptr : CombatFlags{};

    for (u8 h = 0u; h < hits; ++h) {
        const bool guaranteed = m_damage_rules.status_blocks_hit(target_status);
        const i32 hit_pct = static_cast<i32>(std::clamp(atk->accuracy - def->evasion, kMinHitPct, kMaxHitPct));
        if (!guaranteed && !rng.RollPercent(hit_pct, !target_is_ally)) {
            bool fainted = false;
            ApplyDamageAndEvents(reg, actor, target, 0, false, true, bus, fainted);
            continue;
        }
        bool crit = false;
        const i64 dmg = RollPhysicalDamage(*atk, *def, party_def, target_status, charging, guarding, formation,
                                           target_is_ally, atk_flags, def_flags, opts, rng, crit);
        bool fainted = false;
        ApplyDamageAndEvents(reg, actor, target, dmg, crit, false, bus, fainted);
        out.hit = true;
        out.critical = out.critical || crit;
        out.fainted = out.fainted || fainted;
        out.total_amount += dmg;
        ++out.hits_landed;
    }

    TryResolveCounter(*this, reg, actor, target, *atk, *def, party_def, def_comb, target_is_ally, atk_flags, def_flags,
                      formation, opts, rng, bus, out);
    return out;
}

ActionOutcome CombatResolver::ResolveMagic(entt::registry& reg, const GameContent* content, entt::entity actor,
                                           const CommandChoice& choice, Span<const entt::entity> allies,
                                           Span<const entt::entity> enemies, FormationId formation,
                                           const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus) {
    ActionOutcome out{.executed = true};
    Ability ability{};
    if (const Ability* found = FindAbility(content, choice.action_id)) {
        ability = *found;
    } else {
        ability.id = choice.action_id;
        ability.power = kFallbackAbilityPower;
    }
    if (auto* vitals = reg.try_get<systems::Vitals>(actor)) {
        const auto cost = static_cast<i64>(ability.cost);
        if (vitals->ap < cost) return out;
        vitals->ap -= cost;
    }
    if (bus != nullptr) bus->Emit<SpellCast>(SpellCast{.caster = actor, .spell_id = ability.id});

    const auto* atk = reg.try_get<systems::ResolvedAttributes>(actor);
    if (atk == nullptr) return out;
    const bool is_ally = reg.all_of<Combatant>(actor) && reg.get<Combatant>(actor).is_ally;
    const Span<const entt::entity> side_targets = is_ally ? enemies : allies;
    const Span<const entt::entity> targets =
        choice.target_all ? side_targets : Span<const entt::entity>{&choice.target, 1u};

    for (const entt::entity target : targets) {
        if (target == entt::null || !reg.valid(target)) continue;
        ApplyMagicOnTarget(reg, actor, target, ability, *atk, formation, opts, rng, bus, out);
    }
    return out;
}

ActionOutcome CombatResolver::ResolveItem(entt::registry& reg, const GameContent* content, entt::entity actor,
                                          const CommandChoice& choice, FormationId formation, const CombatOptions& opts,
                                          sim::DeterministicRng& rng, systems::Inventory* inventory,
                                          sim::EventBus* bus) {
    ActionOutcome out{.executed = true};
    const entt::entity target = choice.target != entt::null ? choice.target : actor;
    if (target == entt::null || !reg.valid(target)) return out;

    const Item* item = FindItem(content, choice.action_id);
    if (inventory != nullptr && item != nullptr) {
        const core::StrID stack_id = MakeDropStackId(item->category, item->id);
        if (systems::StackCount(*inventory, stack_id) > 0) {
            out.item_consumed = systems::RemoveStack(*inventory, stack_id, 1);
        }
    }

    const i64 magnitude =
        (item != nullptr && item->magnitude > 0u) ? static_cast<i64>(item->magnitude) : kFallbackItemMagnitude;
    const ItemEffectKind kind = item != nullptr ? ClassifyBattleItem(*item) : ItemEffectKind::HealHp;

    if (kind == ItemEffectKind::OffensiveDamage) {
        const u16 elems = item != nullptr ? static_cast<u16>(item->elements) : 0u;
        ResolveOffensiveItemEffect(reg, actor, target, magnitude, elems, formation, opts, rng, bus, out);
        return out;
    }
    if (kind == ItemEffectKind::HealAp) {
        if (auto* v = reg.try_get<systems::Vitals>(target)) {
            const auto* r = reg.try_get<systems::ResolvedAttributes>(target);
            const i64 max_ap = r != nullptr ? r->max_ap : v->ap + magnitude;
            v->ap = std::min(max_ap, v->ap + magnitude);
        }
        out.hit = true;
        out.healed = true;
        out.total_amount = magnitude;
        out.hits_landed = 1u;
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

EscapeOutcome CombatResolver::AttemptEscape(const entt::registry& reg, Span<const entt::entity> allies,
                                            Span<const entt::entity> enemies, u8 attempt_number, bool is_scripted,
                                            bool preemptive, const CombatOptions& opts,
                                            sim::DeterministicRng& rng) noexcept {
    (void)opts;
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
    const u8 chance64 = BattleEscapeChance(diff, attempt_number, low_hp);
    out.chance = chance64;
    out.escaped = rng.Range(0u, kMaxEscapeRoll) <= chance64;
    return out;
}

ExamineReport CombatResolver::BuildExamineReport(const entt::registry& reg, const GameContent* content,
                                                 entt::entity target) const noexcept {
    ExamineReport r{};
    if (target == entt::null || !reg.valid(target)) return r;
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
                                            systems::Inventory* inventory, sim::EventBus* bus) const {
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
        return ResolveAttack(reg, actor, choice.target, allies, formation, opts, rng, bus);
    case ActionKind::Ability:
    case ActionKind::Dragon:
        return ResolveMagic(reg, content, actor, choice, allies, enemies, formation, opts, rng, bus);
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

RewardSummary CombatResolver::AwardVictory(entt::registry& reg, Span<const Enemy> defeated_enemies,
                                           Span<const entt::entity> party_entities, const CombatOptions& opts,
                                           sim::DeterministicRng& rng, systems::Inventory* inventory,
                                           sim::EventBus* bus) const {
    RewardSummary out{};
    for (const Enemy& e : defeated_enemies) {
        out.total_xp = m_reward_rules.exp_added({out.total_xp, static_cast<i64>(std::max(0, e.xp))});
        out.total_zenny += static_cast<i64>(std::max(0, e.money));
        if (e.drop.id != 0u && e.drop.rate > 0u) {
            const i32 pct = std::clamp<i32>(static_cast<i32>(e.drop.rate), 1, static_cast<i32>(kPercentFull));
            if (rng.RollPercent(pct, true)) {
                out.drops.emplace_back(e.drop.id, e.drop.category);
            }
        }
    }
    if (opts.midas_stone) {
        out.total_zenny += out.total_zenny >> 1;
    }

    // Count eligible living survivors (matching retail Battle_CountExpShareMembers).
    std::vector<entt::entity> survivors{};
    survivors.reserve(party_entities.size());
    for (const entt::entity member : party_entities) {
        if (member == entt::null || !reg.valid(member)) continue;
        const auto* vitals = reg.try_get<systems::Vitals>(member);
        const bool blocked = vitals != nullptr && !vitals->Alive();
        if (m_reward_rules.exp_recipient({.blocked = blocked, .action_flags = 0u})) {
            survivors.push_back(member);
        }
    }

    out.survivor_count = survivors.size();
    out.xp_per_survivor = DivideExperienceAmongSurvivors(out.total_xp, out.survivor_count);

    for (const entt::entity member : survivors) {
        auto& prog = reg.get_or_emplace<ExperienceProgress>(member);
        prog.total_exp = m_reward_rules.exp_added({prog.total_exp, out.xp_per_survivor});
    }
    (void)bus;

    // Deposit Zenny & rolled item drops into inventory (fixing discarded rewards!).
    if (inventory != nullptr) {
        inventory->currency += out.total_zenny;
        out.zenny_deposited = true;
        for (const auto& [item_id, category] : out.drops) {
            const core::StrID stack_id = MakeDropStackId(category, item_id);
            if (systems::AddStack(*inventory, stack_id, 1) > 0) {
                ++out.drops_deposited;
            }
        }
    }
    return out;
}

i64 CombatResolver::ApplyPoisonTick(entt::registry& reg, entt::entity actor, sim::EventBus* bus) noexcept {
    if (actor == entt::null || !reg.valid(actor)) return 0;
    auto* vitals = reg.try_get<systems::Vitals>(actor);
    if (vitals == nullptr || !vitals->Alive()) return 0;
    const i64 dmg = std::max<i64>(1, BattlePoisonDamage(vitals->hp));
    vitals->hp = std::max<i64>(0, vitals->hp - dmg);
    if (bus != nullptr) {
        bus->Emit<DamageDealt>(DamageDealt{.attacker = entt::null, .defender = actor, .amount = dmg});
        if (!vitals->Alive()) {
            const bool is_ally = reg.all_of<Combatant>(actor) && reg.get<Combatant>(actor).is_ally;
            bus->Emit<CombatantFainted>(CombatantFainted{.actor = actor, .is_ally = is_ally});
        }
    }
    return dmg;
}

} // namespace bof3::battle
