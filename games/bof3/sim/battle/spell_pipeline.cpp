#include <bof3/sim/battle/spell_pipeline.hpp>
#include <bof3/systems/battle/ability_rules.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace bof3::sim_battle {
namespace {

using ::core::literals::operator""_id;

constexpr std::array<StrView, 8u> kBattleScriptPipelines{{
    "boss.ai_action",
    "boss.ai_target",
    "boss.ai_skill",
    "boss.phase_transition",
    "spell.ap_cost",
    "spell.power",
    "spell.heal",
    "spell.status_chance",
}};

constexpr u16 kAilmentElements = sim_rules::kElemStatus | sim_rules::kElemPsionic;
constexpr u16 kSpecialElements = kAilmentElements | sim_rules::kElemDeath;
constexpr i64 kPercent = 100;

void ApplyBoost(bool& active, u8& counter) noexcept {
    constexpr u8 kBoostLimit = 5u;
    active = true;
    if (counter < kBoostLimit) ++counter;
}

struct SpellDefaults {
    Opt<SpellEffectKind> kind{};
    u16 status = sim_rules::kStatusPoisoned;
    u8 stat = 0u;
    i16 delta = 10;
};

// Only fixed effects bypass the prototype type and flags. IDs beyond the retail catalog use the same fallback.
constexpr auto kRetailDefaults = [] {
    std::array<SpellDefaults, battle::kRetailAbilityCount> defaults{};
    defaults[kAbilityFocusId].kind = SpellEffectKind::FocusBoost;
    defaults[kAbilityMeditationId].kind = SpellEffectKind::MeditationBoost;
    defaults[kAbilityRestoreFormId].kind = SpellEffectKind::DragonRevert;
    for (const u32 id : {86u, 188u}) defaults[id].kind = SpellEffectKind::Barrier;
    for (const u32 id : {76u, 77u, 180u, 181u}) defaults[id].kind = SpellEffectKind::Revive;
    for (const u32 id : {75u, 115u, 179u, 215u}) defaults[id].kind = SpellEffectKind::StatusCure;
    for (const u32 id : {78u, 79u, 142u, 182u, 183u}) defaults[id].kind = SpellEffectKind::ApDrain;
    for (const u32 id :
         {46u, 47u, 48u, 49u, 50u, 51u, 120u, 121u, 122u, 123u, 124u, 125u, 126u, 131u, 132u, 218u, 219u, 220u, 221u}) {
        defaults[id].kind = SpellEffectKind::BreathDamage;
    }

    constexpr u32 kBlindId = 8u;
    constexpr u32 kEggId = 52u;
    constexpr u32 kParalyzerId = 139u;
    defaults[kBlindId].status = sim_rules::kStatusBlind;
    defaults[kEggId].status = sim_rules::kStatusEgg;
    defaults[kParalyzerId].status = sim_rules::kStatusParalyzed;
    for (const u32 id : {27u, 48u, 107u, 209u}) defaults[id].status = sim_rules::kStatusSleeping;
    for (const u32 id : {50u, 108u, 210u}) defaults[id].status = sim_rules::kStatusConfused;
    for (const u32 id : {87u, 189u}) defaults[id].status = sim_rules::kStatusSilenced;

    // Multipliers in RescaleBattlerStats count two percentage points per step.
    struct Modifier {
        u32 id;
        u32 alternate;
        u8 stat;
        i16 delta;
    };
    constexpr u8 kPower = 0u;
    constexpr u8 kDefense = 1u;
    constexpr u8 kAgility = 2u;
    constexpr auto kModifiers = std::to_array<Modifier>({
        {82u, 184u, kDefense, 10},
        {83u, 185u, kDefense, 15},
        {84u, 186u, kAgility, 10},
        {85u, 187u, kPower, 10},
        {88u, 190u, kAgility, -10},
        {89u, 191u, kPower, -10},
        {90u, 192u, kDefense, -10},
    });
    for (const auto& modifier : kModifiers) {
        for (const u32 id : {modifier.id, modifier.alternate}) {
            defaults[id].stat = modifier.stat;
            defaults[id].delta = modifier.delta;
        }
    }
    return defaults;
}();

[[nodiscard]] SpellEffectKind ClassifySpell(const SpellSpec& spec) noexcept {
    const u8 low_type = spec.ability_type & internal::kAbilityTypeMask;
    if (low_type == 0u) return SpellEffectKind::Heal;
    if (low_type == 1u) {
        const bool modifies_stats = (spec.ability_flags & kAbilityFlagAffectsStats) != 0u;
        if (modifies_stats || (spec.element_mask & kAilmentElements) == 0u) return SpellEffectKind::StatModifier;
        return SpellEffectKind::StatusInflict;
    }
    if (spec.physical_pose) return SpellEffectKind::PhysicalSkill;
    if ((spec.element_mask & kSpecialElements) != 0u && spec.power == 0) return SpellEffectKind::StatusInflict;
    return SpellEffectKind::MagicDamage;
}

[[nodiscard]] i64 ClampHp(i64 hp, i64 max_hp) noexcept {
    return std::clamp<i64>(hp, 0, std::max<i64>(1, max_hp));
}

[[nodiscard]] i64 ClampAp(i64 ap, i64 max_ap) noexcept {
    return std::clamp<i64>(ap, 0, std::max<i64>(0, max_ap));
}

[[nodiscard]] TargetScope ResolveScope(const SpellSpec& spec, TargetScope requested) noexcept {
    if ((spec.targeting_flags & (kAbilityTargetAll | kAbilityTargetSelect)) != 0u) return requested;
    switch (spec.kind) {
    case SpellEffectKind::FocusBoost:
    case SpellEffectKind::MeditationBoost:
    case SpellEffectKind::DragonRevert:
        return TargetScope::Self;
    default:
        return requested;
    }
}

[[nodiscard]] bool CanTarget(const Combatant& target, SpellEffectKind kind) noexcept {
    if (!target.active || target.escaped) return false;
    return target.IsAlive() != (kind == SpellEffectKind::Revive);
}

[[nodiscard]] TargetScope ResolveFallbackSide(const Combatant& caster, const SpellSpec& spec) noexcept {
    const bool enemy_side = caster.IsPlayer() == ((spec.targeting_flags & kAbilityTargetOpponent) != 0u);
    return enemy_side ? TargetScope::EnemySide : TargetScope::PartySide;
}

[[nodiscard]] bool MatchesScope(const Combatant& member, TargetScope scope) noexcept {
    if (scope == TargetScope::BothSides) return true;
    return member.IsPlayer() ? scope == TargetScope::PartySide : scope == TargetScope::EnemySide;
}

enum class CasterRule : u8 { Power, APCost };

[[nodiscard]] Opt<i64> EvaluateCasterRule(const sim_rules::RuleEngine* rules, const SpellSpec& spec,
                                          const Combatant& caster, CasterRule rule) {
    const bool power = rule == CasterRule::Power;
    const i64 base = power ? spec.power : spec.ap_cost;
    if (rules == nullptr || rules->Registry() == nullptr) return base;

    const std::array<std::pair<StrView, f64>, 4u> params{{
        {"ability_id", static_cast<f64>(spec.ability_id)},
        {"caster_slot", static_cast<f64>(caster.slot)},
        {power ? "caster_int" : "caster_ap", static_cast<f64>(power ? caster.stats.intelligence : caster.ap)},
        {"element", static_cast<f64>(spec.element_mask)},
    }};
    const auto pipeline = power ? "spell.power"_id : "spell.ap_cost"_id;
    const auto arguments = std::span(params).first(power ? params.size() : params.size() - 1u);
    const auto result =
        bof3::core::EvaluateLuauRule(rules->Registry(), pipeline, static_cast<f64>(base), spec.name, arguments);
    if (result.cancelled) return std::nullopt;
    if (!std::isfinite(result.value)) return base;
    return std::max<i64>(0, static_cast<i64>(std::llround(result.value)));
}

void ApplyHpDelta(Combatant& target, i64 delta, TargetHitRecord& hit) noexcept {
    hit.hp_delta = delta;
    target.hp = ClampHp(target.hp - delta, target.max_hp);
    if (target.hp == 0) {
        target.status |= sim_rules::kStatusKo;
        hit.defeated = true;
    }
}

struct SpellCast {
    BattleState& state;
    Combatant& caster;
    const SpellSpec& spec;
    const sim_rules::RuleEngine* rules;
    const sim_rules::RuleLimits& limits;
    Span<const i64> party_defenses;

    [[nodiscard]] Opt<f64> ApplyTargetRule(StrID pipeline, f64 value, u32 target_slot) const;
    [[nodiscard]] i64 ComputeMagicDamage(const Combatant& target) const;
    void ApplyPhysicalSkill(Combatant& target, TargetHitRecord& hit) const;
    [[nodiscard]] i64 ComputeBreathDamage(const Combatant& target) const;
    [[nodiscard]] i64 ComputeHeal(const Combatant& target) const;
    void InflictStatus(Combatant& target, TargetHitRecord& hit) const;
    void Revive(Combatant& target, TargetHitRecord& hit) const noexcept;
    void DrainAP(Combatant& target, TargetHitRecord& hit) const noexcept;
    void ApplyEffect(Combatant& target, TargetHitRecord& hit, SpellExecutionResult& result) const;
};

Opt<f64> SpellCast::ApplyTargetRule(StrID pipeline, f64 value, u32 target_slot) const {
    if (rules == nullptr || rules->Registry() == nullptr) return std::nullopt;
    const std::array<std::pair<StrView, f64>, 2u> params{{
        {"ability_id", static_cast<f64>(spec.ability_id)},
        {"target_slot", static_cast<f64>(target_slot)},
    }};
    const auto eval = bof3::core::EvaluateLuauRule(rules->Registry(), pipeline, value, spec.name, params);
    if (eval.cancelled || !std::isfinite(eval.value)) return std::nullopt;
    return eval.value;
}

i64 SpellCast::ComputeMagicDamage(const Combatant& target) const {
    const sim_rules::MagicDamageRequest req{
        .caster_intelligence = caster.stats.intelligence,
        .target_intelligence = target.stats.intelligence,
        .base_power = spec.power,
        .element_mask = spec.element_mask,
        .use_special_element_table = spec.use_special_element_table,
        .target_is_player = target.IsPlayer(),
        .party_formation = static_cast<u8>(state.formation),
        .target_damage_halved = target.damage_halved,
        .target_immune = target.immune,
        .target_resistances = target.stats.resistances,
    };
    return rules != nullptr ? rules->EvaluateMagicDamage(req, state.rng)
                            : sim_rules::ComputeMagicDamage(req, state.rng, limits);
}

void SpellCast::ApplyPhysicalSkill(Combatant& target, TargetHitRecord& hit) const {
    auto req = internal::BuildPhysicalAttack(caster, target, state.formation, party_defenses);
    req.attacker_power += spec.power;
    if (spec.element_mask != 0u) req.element_mask = spec.element_mask;
    const auto phys = rules != nullptr ? rules->EvaluatePhysicalDamage(req, state.rng)
                                       : sim_rules::ComputePhysicalDamage(req, state.rng, limits);
    hit.hit_landed = phys.hit_landed;
    hit.hp_delta = phys.damage;
    hit.cured_statuses = phys.cured_statuses;
    target.status &= static_cast<u16>(~phys.cured_statuses);
    if (phys.hit_landed) ApplyHpDelta(target, phys.damage, hit);
}

i64 SpellCast::ComputeBreathDamage(const Combatant& target) const {
    const sim_rules::BreathDamageRequest req{
        .caster_hp = caster.hp,
        .divisor = std::max<i64>(1, spec.breath_divisor),
        .element_mask = spec.element_mask,
        .target_immune = target.immune,
        .target_resistances = target.stats.resistances,
    };
    return rules != nullptr ? rules->EvaluateBreathDamage(req, state.rng)
                            : sim_rules::ComputeBreathDamage(req, state.rng, limits);
}

i64 SpellCast::ComputeHeal(const Combatant& target) const {
    constexpr usize kHolyResistance = 5u;
    const sim_rules::HealRequest req{
        .caster_intelligence = caster.stats.intelligence,
        .ability_power = spec.power,
        .target_holy_resistance = target.stats.resistances[kHolyResistance],
    };
    const i64 delta = rules != nullptr ? rules->EvaluateHealDelta(req) : sim_rules::ComputeHealDelta(req, limits);
    const auto override_delta = ApplyTargetRule("spell.heal"_id, static_cast<f64>(delta), target.slot);
    return override_delta ? static_cast<i64>(std::llround(*override_delta)) : delta;
}

void SpellCast::InflictStatus(Combatant& target, TargetHitRecord& hit) const {
    const sim_rules::StatusInflictionRequest req{
        .caster_intelligence = caster.stats.intelligence,
        .target_intelligence = target.stats.intelligence,
        .element_mask = spec.element_mask != 0u ? spec.element_mask : sim_rules::kElemStatus,
        .target_resistances = target.stats.resistances,
    };
    const bool resisted = sim_rules::RollStatusResisted(req, state.rng);
    const auto chance =
        ApplyTargetRule("spell.status_chance"_id, resisted ? 0.0 : static_cast<f64>(kPercent), target.slot);
    hit.hit_landed = chance ? *chance > 0.0 : !resisted;
    if (!hit.hit_landed) return;
    target.status |= spec.status_mask;
    hit.inflicted_statuses = spec.status_mask;
    if ((spec.status_mask & sim_rules::kStatusKo) != 0u) {
        target.hp = 0;
        hit.defeated = true;
    }
}

void SpellCast::Revive(Combatant& target, TargetHitRecord& hit) const noexcept {
    target.status &= static_cast<u16>(~sim_rules::kStatusKo);
    const i64 restored = std::max<i64>(1, spec.power > 0 ? (target.max_hp * std::min(spec.power, kPercent)) / kPercent
                                                         : target.max_hp / 2);
    target.hp = ClampHp(restored, target.max_hp);
    hit.hp_delta = -restored;
}

void SpellCast::DrainAP(Combatant& target, TargetHitRecord& hit) const noexcept {
    constexpr i64 kIntelligenceDivisor = 4;
    const i64 drain =
        std::min(target.ap, std::max<i64>(1, spec.power + caster.stats.intelligence / kIntelligenceDivisor));
    target.ap = ClampAp(target.ap - drain, target.max_ap);
    caster.ap = ClampAp(caster.ap + drain, caster.max_ap);
    hit.ap_delta = drain;
}

void SpellCast::ApplyEffect(Combatant& target, TargetHitRecord& hit, SpellExecutionResult& result) const {
    switch (spec.kind) {
    case SpellEffectKind::MagicDamage:
        ApplyHpDelta(target, ComputeMagicDamage(target), hit);
        break;
    case SpellEffectKind::PhysicalSkill:
        ApplyPhysicalSkill(target, hit);
        break;
    case SpellEffectKind::BreathDamage:
        ApplyHpDelta(target, ComputeBreathDamage(target), hit);
        break;
    case SpellEffectKind::Heal:
        ApplyHpDelta(target, ComputeHeal(target), hit);
        break;
    case SpellEffectKind::Revive:
        Revive(target, hit);
        break;
    case SpellEffectKind::StatusInflict:
        InflictStatus(target, hit);
        break;
    case SpellEffectKind::StatusCure: {
        constexpr u16 kCurableMask = sim_rules::kStatusParalyzed | sim_rules::kStatusBlind |
                                     sim_rules::kStatusSilenced | sim_rules::kStatusConfused |
                                     sim_rules::kStatusSleeping | sim_rules::kStatusPoisoned |
                                     sim_rules::kStatusPetrified;
        hit.cured_statuses = static_cast<u16>(target.status & kCurableMask);
        target.status &= static_cast<u16>(~kCurableMask);
        break;
    }
    case SpellEffectKind::StatModifier: {
        const usize idx = std::min<usize>(spec.stat_index, target.stat_multipliers.size() - 1u);
        target.stat_multipliers[idx] =
            sim_rules::ClampStatMultiplierDelta(target.stat_multipliers[idx], spec.stat_delta);
        internal::RescaleCombatantStats(target, limits);
        break;
    }
    case SpellEffectKind::ApDrain:
        DrainAP(target, hit);
        break;
    case SpellEffectKind::FocusBoost:
        ApplyBoost(caster.power_boost, caster.focus_counter);
        break;
    case SpellEffectKind::MeditationBoost:
        ApplyBoost(caster.meditation, caster.meditation_counter);
        break;
    case SpellEffectKind::DragonRevert:
        result.dragon_reverted = true;
        break;
    case SpellEffectKind::Barrier:
        target.damage_halved = true;
        break;
    case SpellEffectKind::NoOp:
        break;
    }
}

} // namespace

namespace internal {

PartyDefenses CollectPartyDefenses(const BattleState& state) {
    PartyDefenses defenses;
    for (const auto& member : state.combatants) {
        if (member.IsPlayer() && member.active) defenses.push_back(member.stats.defense);
    }
    return defenses;
}

sim_rules::PhysicalDamageRequest BuildPhysicalAttack(const Combatant& attacker, const Combatant& target,
                                                     PartyFormation formation, Span<const i64> defenses) {
    return {
        .attacker_is_player = attacker.IsPlayer(),
        .target_is_player = target.IsPlayer(),
        .attacker_power = attacker.stats.power,
        .attacker_level = attacker.level,
        .attacker_accuracy = attacker.stats.accuracy,
        .attacker_status = attacker.status,
        .attacker_power_boost = attacker.power_boost,
        .attacker_focus_counter = attacker.focus_counter,
        .attacker_always_hits = attacker.always_hits,
        .demon_slayer_bonus = attacker.weapon_demon_slayer && target.enemy_family == kEnemyFamilyDemon,
        .dragon_slayer_bonus = attacker.weapon_dragon_slayer && target.enemy_family == kEnemyFamilyDragon,
        .target_defense = target.stats.defense,
        .target_evasion = target.stats.evasion,
        .target_status = target.status,
        .target_defending = target.defending,
        .target_immune = target.immune,
        .target_enemy_evade_flag = !target.IsPlayer() && (target.event_flags & kEnemyFlagEvade) != 0u,
        .target_resistances = target.stats.resistances,
        .party_defenses = defenses,
        .element_mask = attacker.weapon_elements,
        .party_formation = static_cast<u8>(formation),
    };
}

void RescaleCombatantStats(Combatant& combatant, const sim_rules::RuleLimits& limits) noexcept {
    combatant.stats = sim_rules::RescaleBattlerStats(
        {
            .is_player = combatant.IsPlayer(),
            .base = combatant.base,
            .stat_multipliers = combatant.stat_multipliers,
            .dragon_form_queued = combatant.dragon_form_queued,
            .charging = combatant.charging,
            .selection_bonus = combatant.selection_bonus,
            .is_dragon_form = combatant.IsDragonForm(),
            .dragon_form_id = combatant.dragon.form_id,
            .zero_holy_resist = combatant.zero_holy_resist,
            .zero_fire_resist = combatant.zero_fire_resist,
        },
        limits);
}

} // namespace internal

void RegisterBattleScriptRulePipelines(sim::RulePipelineRegistry& registry) {
    for (const StrView name : kBattleScriptPipelines) {
        (void)registry.GetOrCreate<sim::LuauRuleContext>(StrID{name});
    }
}

SpellSpec BuildSpellSpecFromPrototype(const data::AbilityPrototype& proto) {
    SpellSpec spec{};
    spec.ability_id = proto.retail_index;
    spec.name = proto.name.empty() ? proto.id : proto.name;
    spec.ap_cost = proto.ap_cost;
    spec.power = proto.power;
    spec.targeting_flags = static_cast<u8>(proto.flags);
    spec.ability_type = static_cast<u8>(proto.type);
    spec.ability_flags = static_cast<u8>(proto.ability_flags);
    spec.element_mask = static_cast<u8>(proto.elements);
    if ((spec.ability_flags & kAbilityFlagElementDeath) != 0u) spec.element_mask |= sim_rules::kElemDeath;
    spec.learnable = (spec.ability_flags & kAbilityFlagLearnable) != 0u;
    spec.silenceable = (spec.ability_flags & kAbilityFlagSilenceable) != 0u;
    spec.physical_pose = (spec.ability_flags & kAbilityFlagPhysical) != 0u;

    const auto defaults = spec.ability_id < kRetailDefaults.size() ? kRetailDefaults[spec.ability_id] : SpellDefaults{};
    spec.kind = defaults.kind ? *defaults.kind : ClassifySpell(spec);
    if (spec.kind == SpellEffectKind::BreathDamage && spec.power > 0) {
        constexpr i64 kBreathScale = 256;
        constexpr i64 kMinimumBreathPower = 16;
        spec.breath_divisor = std::max<i64>(1, kBreathScale / std::max(kMinimumBreathPower, spec.power));
    } else if (spec.kind == SpellEffectKind::StatModifier) {
        spec.stat_index = defaults.stat;
        spec.stat_delta = defaults.delta;
    } else if (spec.kind == SpellEffectKind::StatusInflict) {
        spec.status_mask = defaults.status;
    } else if (spec.kind == SpellEffectKind::MagicDamage) {
        spec.use_special_element_table =
            (spec.element_mask & kSpecialElements) != 0u && (spec.element_mask & sim_rules::kElemFiveMask) == 0u;
    }
    return spec;
}

SpellPipelineRunner::SpellPipelineRunner(const data::PrototypeCatalog* catalog, const sim_rules::RuleEngine* rules,
                                         sim::EventBus* event_bus, sim::LuauHost* luau) noexcept
    : m_catalog(catalog), m_rules(rules), m_event_bus(event_bus), m_luau(luau) {}

void SpellPipelineRunner::RegisterOverrideSpec(SpellSpec spec) {
    for (auto& existing : m_overrides) {
        if (existing.ability_id == spec.ability_id) {
            existing = std::move(spec);
            return;
        }
    }
    m_overrides.push_back(std::move(spec));
}

Opt<SpellSpec> SpellPipelineRunner::ResolveSpec(u32 ability_id) const {
    for (const auto& ov : m_overrides) {
        if (ov.ability_id == ability_id) return ov;
    }
    if (m_catalog != nullptr) {
        if (const auto* by_key = m_catalog->Abilities().Find(std::format("ability_{}", ability_id));
            by_key != nullptr) {
            return BuildSpellSpecFromPrototype(*by_key);
        }
        for (const auto& ab : m_catalog->Abilities().All()) {
            if (ab.active && ab.retail_index == ability_id) {
                return BuildSpellSpecFromPrototype(ab);
            }
        }
    }
    if (ability_id == kAbilityRestoreFormId) {
        return SpellSpec{
            .ability_id = kAbilityRestoreFormId,
            .name = "Revert",
            .kind = SpellEffectKind::DragonRevert,
        };
    }
    if (ability_id == kAbilityFocusId) {
        return SpellSpec{
            .ability_id = kAbilityFocusId,
            .name = "Focus",
            .kind = SpellEffectKind::FocusBoost,
        };
    }
    if (ability_id == kAbilityMeditationId) {
        return SpellSpec{
            .ability_id = kAbilityMeditationId,
            .name = "Meditation",
            .kind = SpellEffectKind::MeditationBoost,
        };
    }
    return std::nullopt;
}

u32 SpellPipelineRunner::ResolveRandomAbility(u32 ability_id, sim_rules::DeterministicRng& rng) noexcept {
    constexpr i32 kShuffleMask = static_cast<i32>(kRecallAbilityTable.size() - 1u);
    static_assert(kRecallAbilityTable.size() == kMagicShuffleAbilityTable.size());
    if (ability_id == kAbilityRecallId) {
        return kRecallAbilityTable[static_cast<usize>(rng.Mask(kShuffleMask))];
    }
    if (ability_id == kAbilityMagicShuffleId || ability_id == kAbilityTrumpId) {
        return kMagicShuffleAbilityTable[static_cast<usize>(rng.Mask(kShuffleMask))];
    }
    return ability_id;
}

i64 SpellPipelineRunner::ComputeEffectiveApCost(const SpellSpec& spec, const Combatant& caster) const {
    const auto cost = EvaluateCasterRule(m_rules, spec, caster, CasterRule::APCost);
    return std::max<i64>(0, cost.value_or(spec.ap_cost));
}

std::vector<u32> SpellPipelineRunner::ResolveTargets(const BattleState& state, const Combatant& caster,
                                                     const SpellSpec& spec, const TargetSpec& requested) {
    std::vector<u32> slots;
    auto scope = ResolveScope(spec, requested.scope);
    if (scope == TargetScope::Self) {
        if (CanTarget(caster, spec.kind)) slots.push_back(caster.slot);
        return slots;
    }

    const bool single = scope == TargetScope::Single;
    if (single) {
        const auto* target = state.FindCombatant(requested.slot);
        if (target != nullptr && CanTarget(*target, spec.kind)) return {target->slot};
        // Retarget an invalid single selection to the first eligible member of the intended side.
        scope = ResolveFallbackSide(caster, spec);
    } else {
        slots.reserve(state.combatants.size());
    }

    for (const auto& member : state.combatants) {
        if (!MatchesScope(member, scope) || !CanTarget(member, spec.kind)) continue;
        slots.push_back(member.slot);
        if (single) break;
    }
    return slots;
}

SpellExecutionResult SpellPipelineRunner::Execute(BattleState& state, u32 caster_slot, u32 ability_id,
                                                  const TargetSpec& target, bool charge_ap) const {
    SpellExecutionResult result{};
    Combatant* caster = state.FindCombatant(caster_slot);
    if (caster == nullptr || !caster->CanAct()) return result;

    const u32 resolved_id = ResolveRandomAbility(ability_id, state.rng);
    auto spec = ResolveSpec(resolved_id);
    if (!spec) return result;
    result.resolved_ability_id = resolved_id;
    const auto power = EvaluateCasterRule(m_rules, *spec, *caster, CasterRule::Power);
    if (!power) {
        result.cancelled_by_rule = true;
        return result;
    }

    spec->power = *power;
    if (charge_ap) {
        const i64 ap_cost = ComputeEffectiveApCost(*spec, *caster);
        if (caster->ap < ap_cost) return result;
        if (ap_cost > 0) {
            caster->ap = ClampAp(caster->ap - ap_cost, caster->max_ap);
            result.ap_spent = ap_cost;
        }
    }

    // Snapshot target order before applying effects. A hit can change later eligibility.
    const auto limits = m_rules != nullptr ? m_rules->Limits() : sim_rules::RuleLimits::UnlockedModern();
    const auto targets = ResolveTargets(state, *caster, *spec, target);
    const auto defenses = spec->kind == SpellEffectKind::PhysicalSkill && !caster->IsPlayer()
                              ? internal::CollectPartyDefenses(state)
                              : internal::PartyDefenses{};
    const SpellCast cast{state, *caster, *spec, m_rules, limits, defenses};
    result.hits.reserve(targets.size());
    for (const u32 slot : targets) {
        auto* recipient = state.FindCombatant(slot);
        if (recipient == nullptr) continue;
        auto& hit = result.hits.emplace_back(TargetHitRecord{.target_slot = slot});
        cast.ApplyEffect(*recipient, hit, result);
    }

    state.RefreshLivingCounts();
    result.succeeded = true;
    result.vfx_trigger = {resolved_id, caster_slot, static_cast<u32>(state.turn_cursor), spec->element_mask,
                          static_cast<u16>(result.hits.size())};

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<SpellPipelineExecutedEvent>(SpellPipelineExecutedEvent{
            .caster_slot = caster_slot,
            .ability_id = resolved_id,
            .spell_name = std::move(spec->name),
            .ap_cost = result.ap_spent,
            .target_count = static_cast<u32>(result.hits.size()),
        });
    }
    if (m_luau != nullptr) {
        const std::array<std::pair<StrView, sim::LuauScalar>, 4u> fields{{
            {"caster_slot", static_cast<f64>(caster_slot)},
            {"ability_id", static_cast<f64>(resolved_id)},
            {"ap_spent", static_cast<f64>(result.ap_spent)},
            {"target_count", static_cast<f64>(result.hits.size())},
        }};
        m_luau->DispatchEvent("battle.spell_cast"_id, fields);
    }
    return result;
}

} // namespace bof3::sim_battle
