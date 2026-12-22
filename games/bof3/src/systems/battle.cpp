#include <bof3/systems/battle.hpp>

#include <algorithm>

namespace bof3::systems {

namespace {

constexpr f64 kMinAtbGainPerSec = 1.0;
constexpr f64 kInitialBestAtb = -1.0;
constexpr f64 kZeroAtb = 0.0;
constexpr i64 kZeroHpAp = 0;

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

void clear_current_turn_tags(entt::registry& reg) {
    auto prev_turns = reg.view<IsCurrentTurn>();
    for (const entt::entity entity : prev_turns) {
        reg.remove<IsCurrentTurn>(entity);
        if (reg.all_of<WaitingForInput>(entity)) {
            reg.remove<WaitingForInput>(entity);
        }
    }
}

} // namespace

entt::entity advance_turn_queue(entt::registry& reg, f64 dt_step) {
    clear_current_turn_tags(reg);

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
    reg.patch<Vitals>(next_actor, [](Vitals& v) { v.atb = std::max(kZeroAtb, v.atb - v.atb_threshold); });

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

    reg.patch<Vitals>(caster, [&spell](Vitals& v) { v.ap = std::max<i64>(kZeroHpAp, v.ap - spell.ap_cost); });
    caster_vitals_copy.ap = std::max<i64>(kZeroHpAp, caster_vitals_copy.ap - spell.ap_cost);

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
                v.hp = std::max<i64>(kZeroHpAp, v.hp - amount);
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
