#include <bof3/systems/battle.hpp>

#include <algorithm>

namespace bof3::systems {

namespace {

constexpr i64 kDefeatedHpThreshold = 0;

void EmitPhaseChange(entt::registry& reg, entt::entity boss, const BossPhaseThreshold& threshold, BossPhase previous,
                     sim::EventBus* bus) {
    for (const StatModifier& base_mod : threshold.phase_modifiers) {
        StatModifier mod = base_mod;
        mod.source_id = threshold.on_enter_event.empty() ? kBossPhaseDefaultSourceId : threshold.on_enter_event;
        AttachModifier(reg, boss, mod);
    }
    if (bus != nullptr) {
        bus->Emit<BossPhaseChangedEvent>(
            BossPhaseChangedEvent{boss, previous, threshold.target_phase, threshold.on_enter_event});
    }
}

[[nodiscard]] bool HasValidPhaseState(const BossPhaseGraph* graph, const Vitals* vitals,
                                      const ResolvedAttributes* resolved) noexcept {
    return graph != nullptr && vitals != nullptr && resolved != nullptr && resolved->max_hp > kDefeatedHpThreshold;
}

} // namespace

bool IsBossCoreBlocked(const entt::registry& reg, entt::entity boss) {
    const auto view = reg.view<const IsBossPart, const Vitals>();
    const auto each = view.each();
    return std::ranges::any_of(each, [boss](const auto& entry) {
        const auto& [part_entity, part, vitals] = entry;
        (void)part_entity;
        return part.core_boss == boss && part.blocks_core && vitals.Alive();
    });
}

Opt<BossPhase> EvaluateBossPhases(entt::registry& reg, entt::entity boss, sim::EventBus* bus) {
    if (boss == entt::null || !reg.valid(boss)) return std::nullopt;
    auto* graph = reg.try_get<BossPhaseGraph>(boss);
    const auto* vitals = reg.try_get<Vitals>(boss);
    const auto* resolved = reg.try_get<ResolvedAttributes>(boss);
    if (!HasValidPhaseState(graph, vitals, resolved)) return std::nullopt;

    if (vitals->hp <= kDefeatedHpThreshold && graph->machine.TransitionTo(BossPhase::Defeated)) {
        if (bus != nullptr) {
            bus->Emit<BossPhaseChangedEvent>(
                BossPhaseChangedEvent{boss, graph->machine.Previous(), BossPhase::Defeated, kBossDefeatedEventId});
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
        if (!graph->machine.TransitionTo(threshold.target_phase)) continue;
        entered = threshold.target_phase;
        EmitPhaseChange(reg, boss, threshold, graph->machine.Previous(), bus);
    }
    return entered;
}

} // namespace bof3::systems
