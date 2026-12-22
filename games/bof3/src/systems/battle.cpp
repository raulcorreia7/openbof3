#include <bof3/systems/battle.hpp>

#include <algorithm>
#include <cmath>

namespace bof3::systems {

namespace {

constexpr f64 kVanillaDefenseFactor = 0.5;
constexpr i64 kMinCombatDelta = 1;
constexpr f64 kMinHitChancePct = 5.0;
constexpr f64 kMaxHitChancePct = 100.0;
constexpr u64 kPercentRollMin = 1u;
constexpr u64 kPercentRollMax = 100u;
constexpr i64 kVanillaEscapeBaseThreshold = 44;
constexpr i64 kVanillaEscapeMinThreshold = 28;
constexpr i64 kVanillaEscapeMaxThreshold = 64;
constexpr u64 kVanillaEscapeRollMin = 0u;
constexpr u64 kVanillaEscapeRollMax = 63u;
constexpr f64 kModernMitigationScale = 120.0;
constexpr i64 kModernBaseAdvantagePct = 100;
constexpr f64 kModernPercentToFactor = 0.01;
constexpr f64 kModernEvasionFactor = 0.5;
constexpr i64 kModernEscapeBasePct = 40;
constexpr i64 kModernEscapeAgilityStepPct = 2;
constexpr i64 kModernEscapeMinPct = 20;
constexpr i64 kModernEscapeMaxPct = 90;
constexpr i32 kModernPityCeilingPct = 100;
constexpr i32 kModernEscapePityStepPct = 20;
constexpr u32 kModernEscapeMaxMisses = 3u;
constexpr i32 kModernLearnMinBasePct = 15;
constexpr i32 kModernLearnPityStepPct = 25;
constexpr u32 kModernLearnMaxMisses = 4u;
constexpr f64 kMinAtbGainPerSec = 1.0;
constexpr f64 kInitialBestAtb = -1.0;

[[nodiscard]] i64 round_clamped_i64(f64 value, i64 min_val) noexcept {
    return std::max(min_val, static_cast<i64>(std::llround(value)));
}

[[nodiscard]] f64 offensive_stat(const ResolvedAttributes& attacker, const SpellPrototype* spell) noexcept {
    if (spell == nullptr) return static_cast<f64>(attacker.power);
    return spell->uses_intelligence ? static_cast<f64>(attacker.intelligence) : static_cast<f64>(attacker.power);
}

void trigger_on_hit_affixes(entt::registry& reg, entt::entity attacker, entt::entity target, i64 magnitude,
                            sim::EventBus* bus) {
    if (bus == nullptr) return;
    if (const auto* affixes = reg.try_get<ActiveAffixes>(attacker)) {
        for (const core::StrID affix_id : affixes->affix_ids) {
            bus->emit<AffixTriggeredEvent>(
                AffixTriggeredEvent{attacker, target, affix_id, kAffixOnHitHookId, magnitude});
        }
    }
}

} // namespace

i64 VanillaRules::compute_damage(const ResolvedAttributes& attacker, const ResolvedAttributes& defender,
                                 const SpellPrototype* spell, bool is_ally_attacker, const Vitals& attacker_vitals,
                                 sim::DeterministicRng& rng) const {
    (void)is_ally_attacker;
    (void)attacker_vitals;
    (void)rng;
    const f64 offense = offensive_stat(attacker, spell);
    const f64 raw = spell != nullptr ? (spell->base_power + (offense * spell->power_scale)) : offense;
    const f64 delta = (spell != nullptr && spell->is_heal)
                          ? raw
                          : (raw - (static_cast<f64>(defender.defense) * kVanillaDefenseFactor));
    const i64 result = round_clamped_i64(delta, kMinCombatDelta);
    return damage_cap_ > kUnboundDamageCap ? std::min(result, damage_cap_) : result;
}

bool VanillaRules::check_hit(f64 accuracy_pct, const ResolvedAttributes& defender, bool is_ally_attacker,
                             sim::DeterministicRng& rng) const {
    (void)is_ally_attacker;
    const f64 chance = std::clamp(accuracy_pct - defender.evasion, kMinHitChancePct, kMaxHitChancePct);
    const auto roll = static_cast<f64>(rng.range(kPercentRollMin, kPercentRollMax));
    return roll <= chance;
}

bool VanillaRules::check_escape(const ResolvedAttributes& runner, i64 avg_enemy_agility, u32 attempts,
                                sim::DeterministicRng& rng, sim::PityAccumulator& pity) const {
    (void)attempts;
    (void)pity;
    const i64 diff = runner.agility - avg_enemy_agility;
    const i64 threshold =
        std::clamp<i64>(kVanillaEscapeBaseThreshold + diff, kVanillaEscapeMinThreshold, kVanillaEscapeMaxThreshold);
    const auto roll = static_cast<i64>(rng.range(kVanillaEscapeRollMin, kVanillaEscapeRollMax));
    return roll < threshold;
}

bool VanillaRules::check_examine_learn(i32 base_denom, u32 attempts, sim::DeterministicRng& rng,
                                       sim::PityAccumulator& pity) const {
    (void)attempts;
    (void)pity;
    if (base_denom <= 0) return false;
    return rng.range(0u, static_cast<u64>(base_denom - 1)) == 0u;
}

i64 ModernRules::compute_damage(const ResolvedAttributes& attacker, const ResolvedAttributes& defender,
                                const SpellPrototype* spell, bool is_ally_attacker, const Vitals& attacker_vitals,
                                sim::DeterministicRng& rng) const {
    (void)rng;
    const auto raw_offense = static_cast<i64>(std::llround(offensive_stat(attacker, spell)));
    const i64 eff_offense = sim::eval_effective_stat(raw_offense, kUnboundStatCap, curve_);
    const f64 scaled_raw = spell != nullptr ? (spell->base_power + (static_cast<f64>(eff_offense) * spell->power_scale))
                                            : static_cast<f64>(eff_offense);

    f64 after_mitigation = scaled_raw;
    if (spell == nullptr || !spell->is_heal) {
        const f64 mit = sim::eval_rational_mitigation(static_cast<f64>(defender.defense), kModernMitigationScale);
        after_mitigation = scaled_raw * (1.0 - mit);
    }

    const i32 comeback = sim::eval_comeback_bonus_pct(attacker_vitals.hp, attacker.max_hp, is_ally_attacker, curve_);
    const i64 base_pct =
        sim::apply_advantage_edge(kModernBaseAdvantagePct, is_ally_attacker, favored_edge_pct_, comeback);
    const f64 final_value = after_mitigation * (static_cast<f64>(base_pct) * kModernPercentToFactor);
    return round_clamped_i64(final_value, kMinCombatDelta);
}

bool ModernRules::check_hit(f64 accuracy_pct, const ResolvedAttributes& defender, bool is_ally_attacker,
                            sim::DeterministicRng& rng) const {
    const f64 raw_pct =
        std::clamp(accuracy_pct - (defender.evasion * kModernEvasionFactor), kMinHitChancePct, kMaxHitChancePct);
    return rng.roll_percent(static_cast<i32>(std::llround(raw_pct)), is_ally_attacker);
}

bool ModernRules::check_escape(const ResolvedAttributes& runner, i64 avg_enemy_agility, u32 attempts,
                               sim::DeterministicRng& rng, sim::PityAccumulator& pity) const {
    const i64 base =
        std::clamp<i64>(kModernEscapeBasePct + ((runner.agility - avg_enemy_agility) * kModernEscapeAgilityStepPct),
                        kModernEscapeMinPct, kModernEscapeMaxPct);
    pity.base_chance = static_cast<i32>(base);
    pity.ceiling = kModernPityCeilingPct;
    pity.step = kModernEscapePityStepPct;
    pity.max_misses = kModernEscapeMaxMisses;
    pity.consecutive_misses = attempts;
    return rng.roll_with_pity(pity, true);
}

bool ModernRules::check_examine_learn(i32 base_denom, u32 attempts, sim::DeterministicRng& rng,
                                      sim::PityAccumulator& pity) const {
    if (base_denom <= 0) return false;
    const i32 base_pct = std::max(kModernLearnMinBasePct, kModernPityCeilingPct / base_denom);
    pity.base_chance = base_pct;
    pity.ceiling = kModernPityCeilingPct;
    pity.step = kModernLearnPityStepPct;
    pity.max_misses = kModernLearnMaxMisses;
    pity.consecutive_misses = attempts;
    return rng.roll_with_pity(pity, true);
}

BattleContext::BattleContext() : rules(std::make_unique<ModernRules>()) {}

void BattleContext::set_rules(std::unique_ptr<IBattleRules> next_rules) noexcept {
    if (next_rules != nullptr) {
        rules = std::move(next_rules);
    }
}

bool is_boss_core_blocked(const entt::registry& reg, entt::entity boss) {
    const auto view = reg.view<const IsBossPart, const Vitals>();
    const auto each = view.each();
    return std::ranges::any_of(each, [boss](const auto& entry) {
        const auto& [part_entity, part, vitals] = entry;
        (void)part_entity;
        return part.core_boss == boss && part.blocks_core && vitals.alive();
    });
}

Opt<BossPhase> evaluate_boss_phases(entt::registry& reg, entt::entity boss, sim::EventBus* bus) {
    if (boss == entt::null || !reg.valid(boss)) return std::nullopt;
    auto* graph = reg.try_get<BossPhaseGraph>(boss);
    const auto* vitals = reg.try_get<Vitals>(boss);
    const auto* resolved = reg.try_get<ResolvedAttributes>(boss);
    if (graph == nullptr || vitals == nullptr || resolved == nullptr || resolved->max_hp <= 0) {
        return std::nullopt;
    }

    if (vitals->hp <= 0 && graph->machine.transition_to(BossPhase::Defeated)) {
        if (bus != nullptr) {
            bus->emit<BossPhaseChangedEvent>(
                BossPhaseChangedEvent{boss, graph->machine.previous(), BossPhase::Defeated, kBossDefeatedEventId});
        }
        return BossPhase::Defeated;
    }

    const f64 ratio = static_cast<f64>(vitals->hp) / static_cast<f64>(resolved->max_hp);
    std::ranges::sort(graph->thresholds, [](const BossPhaseThreshold& a, const BossPhaseThreshold& b) {
        return a.hp_ratio_below > b.hp_ratio_below;
    });

    Opt<BossPhase> entered;
    for (const BossPhaseThreshold& threshold : graph->thresholds) {
        if (ratio > threshold.hp_ratio_below) continue;
        if (!graph->machine.transition_to(threshold.target_phase)) continue;
        entered = threshold.target_phase;
        for (const StatModifier& base_mod : threshold.phase_modifiers) {
            StatModifier mod = base_mod;
            mod.source_id = threshold.on_enter_event.empty() ? kBossPhaseDefaultSourceId : threshold.on_enter_event;
            attach_modifier(reg, boss, mod);
        }
        if (bus != nullptr) {
            bus->emit<BossPhaseChangedEvent>(BossPhaseChangedEvent{boss, graph->machine.previous(),
                                                                   threshold.target_phase, threshold.on_enter_event});
        }
    }
    return entered;
}

void apply_affix(entt::registry& reg, entt::entity target, const AffixPrototype& affix, sim::EventBus* bus) {
    if (target == entt::null || !reg.valid(target)) return;
    auto& active = reg.get_or_emplace<ActiveAffixes>(target);
    active.affix_ids.push_back(affix.id);

    for (const StatModifier& base_mod : affix.modifiers) {
        StatModifier mod = base_mod;
        mod.source_id = affix.id;
        attach_modifier(reg, target, mod);
    }

    if (affix.aura) {
        const AuraSocket& aura = *affix.aura;
        const bool target_is_ally = reg.all_of<IsAlly>(target);
        const bool target_is_enemy = reg.all_of<IsEnemy>(target);
        const auto apply_to_group = [&](const auto& view, bool same_side) {
            if (!same_side) return;
            for (const entt::entity peer : view) {
                for (const StatModifier& base_mod : aura.aura_modifiers) {
                    StatModifier mod = base_mod;
                    mod.source_id = aura.aura_id;
                    attach_modifier(reg, peer, mod);
                }
            }
        };
        apply_to_group(reg.view<const IsAlly>(),
                       (target_is_ally && aura.affects_allies) || (target_is_enemy && aura.affects_enemies));
        apply_to_group(reg.view<const IsEnemy>(),
                       (target_is_enemy && aura.affects_allies) || (target_is_ally && aura.affects_enemies));
    }

    if (bus != nullptr && !affix.on_turn_start_event.empty()) {
        bus->emit<AffixTriggeredEvent>(
            AffixTriggeredEvent{target, target, affix.id, affix.on_turn_start_event, affix.tier});
    }
}

entt::entity advance_turn_queue(entt::registry& reg, f64 dt_step) {
    auto prev_turns = reg.view<IsCurrentTurn>();
    for (const entt::entity entity : prev_turns) {
        reg.remove<IsCurrentTurn>(entity);
        if (reg.all_of<WaitingForInput>(entity)) {
            reg.remove<WaitingForInput>(entity);
        }
    }

    entt::entity next_actor = entt::null;
    f64 best_atb = kInitialBestAtb;

    const auto tick_group = [&](const auto& view) {
        for (const auto [entity, resolved, vitals] : view.each()) {
            if (!vitals.alive()) continue;
            const f64 gain = std::max(kMinAtbGainPerSec, static_cast<f64>(resolved.agility)) * dt_step;
            vitals.atb += gain;
            if (vitals.atb >= vitals.atb_threshold && vitals.atb > best_atb) {
                best_atb = vitals.atb;
                next_actor = entity;
            }
        }
    };

    tick_group(reg.view<const IsAlly, const ResolvedAttributes, Vitals>());
    tick_group(reg.view<const IsEnemy, const ResolvedAttributes, Vitals>());

    if (next_actor == entt::null) return entt::null;

    reg.emplace<IsCurrentTurn>(next_actor);
    if (reg.all_of<IsAlly>(next_actor)) {
        reg.emplace<WaitingForInput>(next_actor);
    }
    reg.patch<Vitals>(next_actor, [](Vitals& v) { v.atb = std::max(0.0, v.atb - v.atb_threshold); });

    if (auto* ctx = reg.ctx().find<BattleContext>()) {
        ctx->turn_history.push_back(next_actor);
        ++ctx->round_index;
    }
    return next_actor;
}

SpellCastEvent execute_spell(entt::registry& reg, entt::entity caster, Span<const entt::entity> targets,
                             const SpellPrototype& spell, sim::EventBus* bus) {
    SpellCastEvent event{};
    event.caster = caster;
    event.spell_id = spell.id;
    event.particles = spell.particles;
    event.feedback = spell.feedback;

    if (caster == entt::null || !reg.valid(caster)) return event;
    const auto* caster_stats = reg.try_get<ResolvedAttributes>(caster);
    const auto* caster_vitals = reg.try_get<Vitals>(caster);
    if (caster_stats == nullptr || caster_vitals == nullptr) return event;

    const ResolvedAttributes caster_stats_copy = *caster_stats;
    Vitals caster_vitals_copy = *caster_vitals;
    if (caster_vitals_copy.ap < spell.ap_cost) return event;

    reg.patch<Vitals>(caster, [&spell](Vitals& v) { v.ap = std::max<i64>(0, v.ap - spell.ap_cost); });
    caster_vitals_copy.ap = std::max<i64>(0, caster_vitals_copy.ap - spell.ap_cost);

    auto& ctx =
        reg.ctx().contains<BattleContext>() ? reg.ctx().get<BattleContext>() : reg.ctx().emplace<BattleContext>();
    const bool is_ally = reg.all_of<IsAlly>(caster);

    for (const entt::entity target : targets) {
        if (target == entt::null || !reg.valid(target)) continue;
        const auto* target_stats = reg.try_get<ResolvedAttributes>(target);
        const auto* target_vitals = reg.try_get<Vitals>(target);
        if (target_stats == nullptr || target_vitals == nullptr) continue;

        const ResolvedAttributes target_stats_copy = *target_stats;
        const i64 max_hp = target_stats_copy.max_hp;
        const i64 amount = ctx.rules->compute_damage(caster_stats_copy, target_stats_copy, &spell, is_ally,
                                                     caster_vitals_copy, ctx.rng);

        reg.patch<Vitals>(target, [amount, max_hp, &spell](Vitals& v) {
            if (spell.is_heal) {
                v.hp = std::min(max_hp, v.hp + amount);
            } else {
                v.hp = std::max<i64>(0, v.hp - amount);
            }
        });
        event.targets.push_back(target);
        event.total_delta += amount;

        if (!spell.is_heal) {
            trigger_on_hit_affixes(reg, caster, target, amount, bus);
            (void)evaluate_boss_phases(reg, target, bus);
        }
    }

    if (bus != nullptr) {
        bus->emit<SpellCastEvent>(event);
    }
    return event;
}

} // namespace bof3::systems
