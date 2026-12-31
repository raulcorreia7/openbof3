#include <bof3/sim/battle/spell_pipeline.hpp>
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

[[nodiscard]] bool IsReviveAbilityId(u32 id) noexcept {
    return id == 76u || id == 77u || id == 180u || id == 181u;
}

[[nodiscard]] bool IsBreathAbilityId(u32 id) noexcept {
    return (id >= 46u && id <= 51u) || (id >= 120u && id <= 126u) || id == 131u || id == 132u ||
           (id >= 218u && id <= 221u);
}

[[nodiscard]] bool IsStatusCureAbilityId(u32 id) noexcept {
    return id == 75u || id == 115u || id == 179u || id == 215u;
}

[[nodiscard]] bool IsApDrainAbilityId(u32 id) noexcept {
    return id == 78u || id == 79u || id == 142u || id == 182u || id == 183u;
}

[[nodiscard]] u16 InferStatusMask(u32 ability_id) noexcept {
    switch (ability_id) {
    case 8u:
        return sim_rules::kStatusBlind;
    case 9u:
    case 51u:
    case 130u:
        return sim_rules::kStatusPoisoned;
    case 27u:
    case 48u:
    case 107u:
    case 209u:
        return sim_rules::kStatusSleeping;
    case 50u:
    case 108u:
    case 210u:
        return sim_rules::kStatusConfused;
    case 52u:
        return sim_rules::kStatusEgg;
    case 87u:
    case 189u:
        return sim_rules::kStatusSilenced;
    case 139u:
        return sim_rules::kStatusParalyzed;
    default:
        return sim_rules::kStatusPoisoned;
    }
}

[[nodiscard]] std::pair<u8, i16> InferStatModifier(u32 ability_id) noexcept {
    switch (ability_id) {
    case 82u:
    case 184u:
        return {1u, 10}; // Protect: Defense +20%
    case 83u:
    case 185u:
        return {1u, 15}; // Shield: Defense +30%
    case 84u:
    case 186u:
        return {2u, 10}; // Speed: Agility +20%
    case 85u:
    case 187u:
        return {0u, 10}; // Might: Power +20%
    case 88u:
    case 190u:
        return {2u, -10}; // Slow: Agility -20%
    case 89u:
    case 191u:
        return {0u, -10}; // Blunt: Power -20%
    case 90u:
    case 192u:
        return {1u, -10}; // Weaken: Defense -20%
    default:
        return {0u, 10};
    }
}

[[nodiscard]] i64 ClampHp(i64 hp, i64 max_hp) noexcept {
    return std::clamp<i64>(hp, 0, std::max<i64>(1, max_hp));
}

[[nodiscard]] i64 ClampAp(i64 ap, i64 max_ap) noexcept {
    return std::clamp<i64>(ap, 0, std::max<i64>(0, max_ap));
}

void RescaleCombatantStats(Combatant& c, const sim_rules::RuleLimits& limits) noexcept {
    const sim_rules::StatRescaleRequest req{
        .is_player = c.IsPlayer(),
        .base = c.base,
        .stat_multipliers = c.stat_multipliers,
        .dragon_form_queued = c.dragon_form_queued,
        .charging = c.charging,
        .selection_bonus = c.selection_bonus,
        .is_dragon_form = c.IsDragonForm(),
        .dragon_form_id = c.dragon.form_id,
        .zero_holy_resist = c.zero_holy_resist,
        .zero_fire_resist = c.zero_fire_resist,
    };
    c.stats = sim_rules::RescaleBattlerStats(req, limits);
}

} // namespace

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
    spec.targeting_flags = static_cast<u8>(proto.flags & 0xFFu);
    spec.ability_type = static_cast<u8>(proto.type & 0xFFu);
    spec.ability_flags = static_cast<u8>(proto.ability_flags & 0xFFu);
    spec.element_mask = static_cast<u16>((proto.elements & 0xFFu) |
                                         ((spec.ability_flags & kAbilityFlagElementDeath) != 0u ? 0x100u : 0u));
    spec.learnable = (spec.ability_flags & kAbilityFlagLearnable) != 0u;
    spec.silenceable = (spec.ability_flags & kAbilityFlagSilenceable) != 0u;
    spec.physical_pose = (spec.ability_flags & kAbilityFlagPhysical) != 0u;

    const u8 low_type = static_cast<u8>(spec.ability_type & 0x03u);
    if (proto.retail_index == kAbilityFocusId) {
        spec.kind = SpellEffectKind::FocusBoost;
    } else if (proto.retail_index == kAbilityMeditationId) {
        spec.kind = SpellEffectKind::MeditationBoost;
    } else if (proto.retail_index == kAbilityRestoreFormId) {
        spec.kind = SpellEffectKind::DragonRevert;
    } else if (IsReviveAbilityId(proto.retail_index)) {
        spec.kind = SpellEffectKind::Revive;
    } else if (IsStatusCureAbilityId(proto.retail_index)) {
        spec.kind = SpellEffectKind::StatusCure;
    } else if (IsApDrainAbilityId(proto.retail_index)) {
        spec.kind = SpellEffectKind::ApDrain;
    } else if (IsBreathAbilityId(proto.retail_index)) {
        spec.kind = SpellEffectKind::BreathDamage;
        spec.breath_divisor = std::max<i64>(1, proto.power > 0 ? (256 / std::max<i64>(16, proto.power)) : 2);
    } else if (low_type == 0u) {
        spec.kind = SpellEffectKind::Heal;
    } else if (low_type == 1u) {
        if ((spec.ability_flags & kAbilityFlagAffectsStats) != 0u) {
            spec.kind = SpellEffectKind::StatModifier;
            const auto [idx, delta] = InferStatModifier(proto.retail_index);
            spec.stat_index = idx;
            spec.stat_delta = delta;
        } else if ((spec.element_mask & sim_rules::kElemStatus) != 0u ||
                   (spec.element_mask & sim_rules::kElemPsionic) != 0u) {
            spec.kind = SpellEffectKind::StatusInflict;
            spec.status_mask = InferStatusMask(proto.retail_index);
        } else {
            spec.kind = SpellEffectKind::StatModifier;
            const auto [idx, delta] = InferStatModifier(proto.retail_index);
            spec.stat_index = idx;
            spec.stat_delta = delta;
        }
    } else if (spec.physical_pose) {
        spec.kind = SpellEffectKind::PhysicalSkill;
    } else if ((spec.element_mask & (sim_rules::kElemStatus | sim_rules::kElemPsionic | sim_rules::kElemDeath)) != 0u &&
               spec.power == 0) {
        spec.kind = SpellEffectKind::StatusInflict;
        spec.status_mask = InferStatusMask(proto.retail_index);
    } else {
        spec.kind = SpellEffectKind::MagicDamage;
        spec.use_special_element_table =
            (spec.element_mask & (sim_rules::kElemPsionic | sim_rules::kElemStatus | sim_rules::kElemDeath)) != 0u &&
            (spec.element_mask & sim_rules::kElemFiveMask) == 0u;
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

u32 SpellPipelineRunner::ResolveRandomAbility(u32 ability_id, sim_rules::DeterministicRng& rng) const noexcept {
    if (ability_id == kAbilityRecallId) {
        return kRecallAbilityTable[static_cast<usize>(rng.Mask(0x1F))];
    }
    if (ability_id == kAbilityMagicShuffleId || ability_id == kAbilityTrumpId) {
        return kMagicShuffleAbilityTable[static_cast<usize>(rng.Mask(0x1F))];
    }
    return ability_id;
}

i64 SpellPipelineRunner::ComputeEffectiveApCost(const SpellSpec& spec, const Combatant& caster) const {
    i64 cost = spec.ap_cost;
    if (m_rules != nullptr && m_rules->Registry() != nullptr) {
        const std::array<std::pair<StrView, f64>, 3u> params{{
            {"ability_id", static_cast<f64>(spec.ability_id)},
            {"caster_slot", static_cast<f64>(caster.slot)},
            {"caster_ap", static_cast<f64>(caster.ap)},
        }};
        const auto res = bof3::core::EvaluateLuauRule(m_rules->Registry(), "spell.ap_cost"_id, static_cast<f64>(cost),
                                                      spec.name, params);
        if (!res.cancelled && std::isfinite(res.value)) {
            cost = std::max<i64>(0, static_cast<i64>(std::llround(res.value)));
        }
    }
    return std::max<i64>(0, cost);
}

std::vector<u32> SpellPipelineRunner::ResolveTargets(const BattleState& state, const Combatant& caster,
                                                     const SpellSpec& spec, const TargetSpec& requested) const {
    std::vector<u32> out;
    const bool allow_ko = spec.kind == SpellEffectKind::Revive;
    const auto eligible = [allow_ko](const Combatant& c) noexcept {
        if (!c.active || c.escaped) return false;
        return allow_ko ? !c.IsAlive() : c.IsAlive();
    };

    const bool self_only = (spec.targeting_flags & (kAbilityTargetAll | kAbilityTargetSelect)) == 0u &&
                           (spec.kind == SpellEffectKind::FocusBoost || spec.kind == SpellEffectKind::MeditationBoost ||
                            spec.kind == SpellEffectKind::DragonRevert);
    const TargetScope scope = self_only ? TargetScope::Self : requested.scope;

    switch (scope) {
    case TargetScope::Self:
        if (eligible(caster)) out.push_back(caster.slot);
        break;
    case TargetScope::PartySide:
        for (const auto& c : state.combatants) {
            if (c.IsPlayer() && eligible(c)) out.push_back(c.slot);
        }
        break;
    case TargetScope::EnemySide:
        for (const auto& c : state.combatants) {
            if (!c.IsPlayer() && eligible(c)) out.push_back(c.slot);
        }
        break;
    case TargetScope::BothSides:
        for (const auto& c : state.combatants) {
            if (eligible(c)) out.push_back(c.slot);
        }
        break;
    case TargetScope::Single: {
        if (const auto* t = state.FindCombatant(requested.slot); t != nullptr && eligible(*t)) {
            out.push_back(t->slot);
            break;
        }
        // Fallback: retarget to first eligible combatant on the intended side.
        const bool target_enemies =
            (spec.targeting_flags & kAbilityTargetOpponent) != 0u ? caster.IsPlayer() : !caster.IsPlayer();
        for (const auto& c : state.combatants) {
            if (c.IsPlayer() != target_enemies && eligible(c)) {
                out.push_back(c.slot);
                break;
            }
        }
        break;
    }
    }
    return out;
}

SpellExecutionResult SpellPipelineRunner::Execute(BattleState& state, u32 caster_slot, u32 ability_id,
                                                  const TargetSpec& target, bool charge_ap) const {
    SpellExecutionResult result{};
    Combatant* caster = state.FindCombatant(caster_slot);
    if (caster == nullptr || !caster->CanAct()) return result;

    const u32 resolved_id = ResolveRandomAbility(ability_id, state.rng);
    const auto spec_opt = ResolveSpec(resolved_id);
    if (!spec_opt.has_value()) return result;
    SpellSpec spec = *spec_opt;
    result.resolved_ability_id = resolved_id;

    // Optional Luau spell power / cancellation override via rules.add("spell.power", ...).
    if (m_rules != nullptr && m_rules->Registry() != nullptr) {
        const std::array<std::pair<StrView, f64>, 4u> params{{
            {"ability_id", static_cast<f64>(spec.ability_id)},
            {"caster_slot", static_cast<f64>(caster->slot)},
            {"caster_int", static_cast<f64>(caster->stats.intelligence)},
            {"element", static_cast<f64>(spec.element_mask)},
        }};
        const auto power_eval = bof3::core::EvaluateLuauRule(m_rules->Registry(), "spell.power"_id,
                                                             static_cast<f64>(spec.power), spec.name, params);
        if (power_eval.cancelled) {
            result.cancelled_by_rule = true;
            return result;
        }
        if (std::isfinite(power_eval.value)) {
            spec.power = std::max<i64>(0, static_cast<i64>(std::llround(power_eval.value)));
        }
    }

    const i64 ap_cost = charge_ap ? ComputeEffectiveApCost(spec, *caster) : 0;
    if (charge_ap && caster->ap < ap_cost) return result;
    if (charge_ap && ap_cost > 0) {
        caster->ap = ClampAp(caster->ap - ap_cost, caster->max_ap);
        result.ap_spent = ap_cost;
    }

    const sim_rules::RuleLimits limits =
        m_rules != nullptr ? m_rules->Limits() : sim_rules::RuleLimits::UnlockedModern();
    const auto targets = ResolveTargets(state, *caster, spec, target);

    std::vector<i64> party_defenses;
    for (const auto& c : state.combatants) {
        if (c.IsPlayer() && c.active) party_defenses.push_back(c.stats.defense);
    }

    for (const u32 tslot : targets) {
        Combatant* tgt = state.FindCombatant(tslot);
        if (tgt == nullptr) continue;

        TargetHitRecord hit{.target_slot = tslot};
        switch (spec.kind) {
        case SpellEffectKind::MagicDamage: {
            const sim_rules::MagicDamageRequest req{
                .caster_intelligence = caster->stats.intelligence,
                .target_intelligence = tgt->stats.intelligence,
                .base_power = spec.power,
                .element_mask = spec.element_mask,
                .use_special_element_table = spec.use_special_element_table,
                .target_is_player = tgt->IsPlayer(),
                .party_formation = static_cast<u8>(state.formation),
                .target_damage_halved = tgt->damage_halved,
                .target_immune = tgt->immune,
                .target_resistances = tgt->stats.resistances,
            };
            const i64 dmg = m_rules != nullptr ? m_rules->EvaluateMagicDamage(req, state.rng)
                                               : sim_rules::ComputeMagicDamage(req, state.rng, limits);
            hit.hp_delta = dmg;
            tgt->hp = ClampHp(tgt->hp - dmg, tgt->max_hp);
            if (tgt->hp == 0) {
                tgt->status |= sim_rules::kStatusKo;
                hit.defeated = true;
            }
            break;
        }
        case SpellEffectKind::PhysicalSkill: {
            const sim_rules::PhysicalDamageRequest req{
                .attacker_is_player = caster->IsPlayer(),
                .target_is_player = tgt->IsPlayer(),
                .attacker_power = caster->stats.power + spec.power,
                .attacker_level = caster->level,
                .attacker_accuracy = caster->stats.accuracy,
                .attacker_status = caster->status,
                .attacker_power_boost = caster->power_boost,
                .attacker_focus_counter = caster->focus_counter,
                .attacker_always_hits = caster->always_hits,
                .demon_slayer_bonus = caster->weapon_demon_slayer && tgt->enemy_family == kEnemyFamilyDemon,
                .dragon_slayer_bonus = caster->weapon_dragon_slayer && tgt->enemy_family == kEnemyFamilyDragon,
                .target_defense = tgt->stats.defense,
                .target_evasion = tgt->stats.evasion,
                .target_status = tgt->status,
                .target_defending = tgt->defending,
                .target_immune = tgt->immune,
                .target_enemy_evade_flag = !tgt->IsPlayer() && (tgt->event_flags & kEnemyFlagEvade) != 0u,
                .target_resistances = tgt->stats.resistances,
                .party_defenses = party_defenses,
                .element_mask = spec.element_mask != 0u ? spec.element_mask : caster->weapon_elements,
                .party_formation = static_cast<u8>(state.formation),
                .is_critical = false,
            };
            const auto phys = m_rules != nullptr ? m_rules->EvaluatePhysicalDamage(req, state.rng)
                                                 : sim_rules::ComputePhysicalDamage(req, state.rng, limits);
            hit.hit_landed = phys.hit_landed;
            hit.hp_delta = phys.damage;
            hit.cured_statuses = phys.cured_statuses;
            if (phys.cured_statuses != 0u) tgt->status &= static_cast<u16>(~phys.cured_statuses);
            if (phys.hit_landed) {
                tgt->hp = ClampHp(tgt->hp - phys.damage, tgt->max_hp);
                if (tgt->hp == 0) {
                    tgt->status |= sim_rules::kStatusKo;
                    hit.defeated = true;
                }
            }
            break;
        }
        case SpellEffectKind::BreathDamage: {
            const sim_rules::BreathDamageRequest req{
                .caster_hp = caster->hp,
                .divisor = std::max<i64>(1, spec.breath_divisor),
                .element_mask = spec.element_mask,
                .target_immune = tgt->immune,
                .target_resistances = tgt->stats.resistances,
            };
            const i64 dmg = m_rules != nullptr ? m_rules->EvaluateBreathDamage(req, state.rng)
                                               : sim_rules::ComputeBreathDamage(req, state.rng, limits);
            hit.hp_delta = dmg;
            tgt->hp = ClampHp(tgt->hp - dmg, tgt->max_hp);
            if (tgt->hp == 0) {
                tgt->status |= sim_rules::kStatusKo;
                hit.defeated = true;
            }
            break;
        }
        case SpellEffectKind::Heal: {
            const sim_rules::HealRequest req{
                .caster_intelligence = caster->stats.intelligence,
                .ability_power = spec.power,
                .target_holy_resistance = tgt->stats.resistances[5u],
            };
            i64 delta = m_rules != nullptr ? m_rules->EvaluateHealDelta(req) : sim_rules::ComputeHealDelta(req, limits);
            if (m_rules != nullptr && m_rules->Registry() != nullptr) {
                const std::array<std::pair<StrView, f64>, 2u> params{{
                    {"ability_id", static_cast<f64>(spec.ability_id)},
                    {"target_slot", static_cast<f64>(tgt->slot)},
                }};
                const auto eval = bof3::core::EvaluateLuauRule(m_rules->Registry(), "spell.heal"_id,
                                                               static_cast<f64>(delta), spec.name, params);
                if (!eval.cancelled && std::isfinite(eval.value)) delta = static_cast<i64>(std::llround(eval.value));
            }
            hit.hp_delta = delta;
            tgt->hp = ClampHp(tgt->hp - delta, tgt->max_hp);
            if (tgt->hp == 0) {
                tgt->status |= sim_rules::kStatusKo;
                hit.defeated = true;
            }
            break;
        }
        case SpellEffectKind::Revive: {
            tgt->status &= static_cast<u16>(~sim_rules::kStatusKo);
            const i64 restored = std::max<i64>(1, spec.power > 0 ? (tgt->max_hp * std::min<i64>(spec.power, 100)) / 100
                                                                 : tgt->max_hp / 2);
            tgt->hp = ClampHp(restored, tgt->max_hp);
            hit.hp_delta = -restored;
            break;
        }
        case SpellEffectKind::StatusInflict: {
            const sim_rules::StatusInflictionRequest sreq{
                .caster_intelligence = caster->stats.intelligence,
                .target_intelligence = tgt->stats.intelligence,
                .element_mask = spec.element_mask != 0u ? spec.element_mask : sim_rules::kElemStatus,
                .target_resistances = tgt->stats.resistances,
            };
            bool resisted = sim_rules::RollStatusResisted(sreq, state.rng);
            if (m_rules != nullptr && m_rules->Registry() != nullptr) {
                const std::array<std::pair<StrView, f64>, 2u> params{{
                    {"ability_id", static_cast<f64>(spec.ability_id)},
                    {"target_slot", static_cast<f64>(tgt->slot)},
                }};
                const auto eval = bof3::core::EvaluateLuauRule(m_rules->Registry(), "spell.status_chance"_id,
                                                               resisted ? 0.0 : 100.0, spec.name, params);
                if (!eval.cancelled && std::isfinite(eval.value)) {
                    resisted = eval.value <= 0.0;
                }
            }
            hit.hit_landed = !resisted;
            if (!resisted) {
                tgt->status |= spec.status_mask;
                hit.inflicted_statuses = spec.status_mask;
                if ((spec.status_mask & sim_rules::kStatusKo) != 0u) {
                    tgt->hp = 0;
                    hit.defeated = true;
                }
            }
            break;
        }
        case SpellEffectKind::StatusCure: {
            constexpr u16 kCurableMask = sim_rules::kStatusParalyzed | sim_rules::kStatusBlind |
                                         sim_rules::kStatusSilenced | sim_rules::kStatusConfused |
                                         sim_rules::kStatusSleeping | sim_rules::kStatusPoisoned |
                                         sim_rules::kStatusPetrified;
            hit.cured_statuses = static_cast<u16>(tgt->status & kCurableMask);
            tgt->status &= static_cast<u16>(~kCurableMask);
            break;
        }
        case SpellEffectKind::StatModifier: {
            const usize idx = std::min<usize>(spec.stat_index, tgt->stat_multipliers.size() - 1u);
            tgt->stat_multipliers[idx] =
                sim_rules::ClampStatMultiplierDelta(tgt->stat_multipliers[idx], spec.stat_delta);
            RescaleCombatantStats(*tgt, limits);
            break;
        }
        case SpellEffectKind::ApDrain: {
            const i64 drain = std::min<i64>(tgt->ap, std::max<i64>(1, spec.power + caster->stats.intelligence / 4));
            tgt->ap = ClampAp(tgt->ap - drain, tgt->max_ap);
            caster->ap = ClampAp(caster->ap + drain, caster->max_ap);
            hit.ap_delta = drain;
            break;
        }
        case SpellEffectKind::FocusBoost: {
            caster->power_boost = true;
            if (caster->focus_counter < 5u) ++caster->focus_counter;
            break;
        }
        case SpellEffectKind::MeditationBoost: {
            caster->meditation = true;
            if (caster->meditation_counter < 5u) ++caster->meditation_counter;
            break;
        }
        case SpellEffectKind::DragonRevert: {
            result.dragon_reverted = true;
            break;
        }
        case SpellEffectKind::NoOp:
            break;
        }
        result.hits.push_back(hit);
    }

    state.RefreshLivingCounts();
    result.succeeded = true;

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<SpellPipelineExecutedEvent>(SpellPipelineExecutedEvent{
            .caster_slot = caster_slot,
            .ability_id = resolved_id,
            .spell_name = spec.name,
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
