#include <bof3/systems/battle.hpp>

#include <algorithm>

namespace bof3::systems {

namespace {

constexpr i64 kDefeatedHpThreshold = 0;

void emit_phase_change(entt::registry& reg, entt::entity boss, const BossPhaseThreshold& threshold, BossPhase previous,
                       sim::EventBus* bus) {
    for (const StatModifier& base_mod : threshold.phase_modifiers) {
        StatModifier mod = base_mod;
        mod.source_id = threshold.on_enter_event.empty() ? kBossPhaseDefaultSourceId : threshold.on_enter_event;
        attach_modifier(reg, boss, mod);
    }
    if (bus != nullptr) {
        bus->emit<BossPhaseChangedEvent>(
            BossPhaseChangedEvent{boss, previous, threshold.target_phase, threshold.on_enter_event});
    }
}

void apply_aura_to_group(entt::registry& reg, const auto& view, const AuraSocket& aura, bool eligible) {
    if (!eligible) return;
    for (const entt::entity peer : view) {
        for (const StatModifier& base_mod : aura.aura_modifiers) {
            StatModifier mod = base_mod;
            mod.source_id = aura.aura_id;
            attach_modifier(reg, peer, mod);
        }
    }
}

void propagate_affix_aura(entt::registry& reg, entt::entity target, const AuraSocket& aura) {
    const bool target_is_ally = reg.all_of<IsAlly>(target);
    const bool target_is_enemy = reg.all_of<IsEnemy>(target);
    const bool hits_allies = (target_is_ally && aura.affects_allies) || (target_is_enemy && aura.affects_enemies);
    const bool hits_enemies = (target_is_enemy && aura.affects_allies) || (target_is_ally && aura.affects_enemies);
    apply_aura_to_group(reg, reg.view<const IsAlly>(), aura, hits_allies);
    apply_aura_to_group(reg, reg.view<const IsEnemy>(), aura, hits_enemies);
}

[[nodiscard]] bool has_valid_phase_state(const BossPhaseGraph* graph, const Vitals* vitals,
                                         const ResolvedAttributes* resolved) noexcept {
    return graph != nullptr && vitals != nullptr && resolved != nullptr && resolved->max_hp > kDefeatedHpThreshold;
}

} // namespace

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
    if (!has_valid_phase_state(graph, vitals, resolved)) return std::nullopt;

    if (vitals->hp <= kDefeatedHpThreshold && graph->machine.transition_to(BossPhase::Defeated)) {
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
        emit_phase_change(reg, boss, threshold, graph->machine.previous(), bus);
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
        propagate_affix_aura(reg, target, *affix.aura);
    }

    if (bus != nullptr && !affix.on_turn_start_event.empty()) {
        bus->emit<AffixTriggeredEvent>(
            AffixTriggeredEvent{target, target, affix.id, affix.on_turn_start_event, affix.tier});
    }
}

} // namespace bof3::systems
