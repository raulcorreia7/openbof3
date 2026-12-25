#include "batl_overlays.hpp"

#include <algorithm>

namespace bof3::overlays::battle {
namespace {
constexpr i64 kDefaultBattlerAgility = 10;

[[nodiscard]] bool AnyLiving(const entt::registry& reg, Span<const entt::entity> team) noexcept {
    return std::ranges::any_of(team, [&reg](entt::entity e) {
        if (e == entt::null || !reg.valid(e)) return false;
        const auto* v = reg.try_get<systems::Vitals>(e);
        return v != nullptr && v->Alive();
    });
}

[[nodiscard]] CommandChoice FindCommittedChoice(Span<const std::pair<entt::entity, CommandChoice>> committed,
                                                entt::entity actor,
                                                Span<const entt::entity> fallback_targets) noexcept {
    for (const auto& [e, ch] : committed) {
        if (e == actor) return ch;
    }
    CommandChoice fallback{.kind = ActionKind::Attack};
    for (const entt::entity t : fallback_targets) {
        if (t != entt::null) {
            fallback.target = t;
            break;
        }
    }
    return fallback;
}

} // namespace

BatlIniState BatlIniOverlay::Initialize(entt::registry& reg, Span<const entt::entity> party_slots,
                                        const BatlIniRequest& req, bof3::battle::TurnScheduler& scheduler,
                                        sim::DeterministicRng& rng) {
    BattleEntry entry{};
    BatlIniState state{};
    state.entry_view = entry.prepare(req.field_height, req.facing_direction, req.stream_sprites);
    state.archive = entry.archive(req.scripted, req.adult_era);
    state.formation = req.formation;

    rng.SetMode(sim::RngMode::Original);
    rng.Reseed(req.rng_seed);
    scheduler.Reset(req.preemptive, req.ambush);
    scheduler.SetPhase(bof3::battle::RoundPhase::CommandSelect);
    bof3::battle::CombatResolver::ApplyFormationBonuses(reg, party_slots, req.formation);
    state.ready = entry.ready(true, true, false);
    return state;
}

void BatlSubOverlay::BeginRound(const entt::registry& reg, Span<const entt::entity> allies,
                                Span<const entt::entity> enemies,
                                Span<const std::pair<entt::entity, CommandChoice>> committed,
                                const bof3::battle::TurnOrderOptions& opts, bof3::battle::TurnScheduler& scheduler,
                                sim::DeterministicRng& rng) {
    std::vector<bof3::battle::RoundCombatantInput> inputs{};
    inputs.reserve(allies.size() + enemies.size());

    auto append_team = [&](Span<const entt::entity> team, bool is_ally) {
        for (const entt::entity e : team) {
            if (e == entt::null || !reg.valid(e)) continue;
            const auto* v = reg.try_get<systems::Vitals>(e);
            const auto* r = reg.try_get<systems::ResolvedAttributes>(e);
            const auto* st = reg.try_get<StatusAilments>(e);
            const CommandChoice ch = FindCommittedChoice(committed, e, is_ally ? enemies : allies);
            inputs.push_back(bof3::battle::RoundCombatantInput{
                .entity = e,
                .is_ally = is_ally,
                .alive = v == nullptr || v->Alive(),
                .escaped = false,
                .status_mask = static_cast<u16>(st != nullptr ? st->mask : 0u),
                .level = r != nullptr ? r->level : 1,
                .agility = r != nullptr ? r->agility : kDefaultBattlerAgility,
                .command_kind = ch.kind,
                .ability_type = 0u,
            });
        }
    };
    append_team(allies, true);
    append_team(enemies, false);
    scheduler.BuildRoundOrder(inputs, opts, rng);
}

BatlSubOutcome BatlSubOverlay::StepTurn(entt::registry& reg, const GameContent* content,
                                        Span<const entt::entity> allies, Span<const entt::entity> enemies,
                                        Span<const std::pair<entt::entity, CommandChoice>> committed,
                                        bof3::battle::FormationId formation, u8& escape_attempts, bool is_scripted,
                                        const bof3::battle::CombatOptions& opts, bof3::battle::TurnScheduler& scheduler,
                                        const bof3::battle::CombatResolver& resolver, sim::DeterministicRng& rng,
                                        systems::Inventory* inventory, sim::EventBus* bus) {
    BatlSubOutcome out{};
    const Opt<bof3::battle::ScheduledTurn> turn = scheduler.PopNextTurn(bus);
    if (!turn.has_value()) {
        // End-of-round poison ticks.
        auto tick_poison = [&](Span<const entt::entity> team) {
            for (const entt::entity e : team) {
                if (e == entt::null || !reg.valid(e)) continue;
                const auto* st = reg.try_get<StatusAilments>(e);
                if (st != nullptr && (st->mask & kBattleStatusPoisoned) != 0u) {
                    (void)bof3::battle::CombatResolver::ApplyPoisonTick(reg, e, bus);
                }
            }
        };
        tick_poison(allies);
        tick_poison(enemies);

        out.round_finished = true;
        if (!AnyLiving(reg, enemies)) {
            out.victory = true;
            out.phase = bof3::battle::RoundPhase::Victory;
        } else if (!AnyLiving(reg, allies)) {
            out.defeat = true;
            out.phase = bof3::battle::RoundPhase::Defeat;
        } else {
            out.phase = bof3::battle::RoundPhase::CommandSelect;
        }
        scheduler.SetPhase(out.phase);
        return out;
    }

    const auto* v = reg.try_get<systems::Vitals>(turn->actor);
    if (v != nullptr && !v->Alive()) {
        out.phase = scheduler.Phase();
        return out;
    }

    const CommandChoice choice = FindCommittedChoice(committed, turn->actor, turn->is_ally ? enemies : allies);
    if (choice.kind == ActionKind::Escape && turn->is_ally) ++escape_attempts;

    const bof3::battle::ActionOutcome res =
        resolver.ResolveAction(reg, content, turn->actor, choice, allies, enemies, formation, escape_attempts,
                               is_scripted, opts, rng, inventory, bus);
    out.turns_executed = res.executed ? 1u : 0u;

    if (res.escape.escaped) {
        out.escaped = true;
        out.round_finished = true;
        out.phase = bof3::battle::RoundPhase::Escaped;
    } else if (!AnyLiving(reg, enemies)) {
        out.victory = true;
        out.round_finished = true;
        out.phase = bof3::battle::RoundPhase::Victory;
    } else if (!AnyLiving(reg, allies)) {
        out.defeat = true;
        out.round_finished = true;
        out.phase = bof3::battle::RoundPhase::Defeat;
    } else {
        out.phase = bof3::battle::RoundPhase::ExecuteTurn;
    }
    scheduler.SetPhase(out.phase);
    return out;
}

BatlEndState BatlEndOverlay::BeginVictory(entt::registry& reg, Span<const Enemy> defeated_enemies,
                                          Span<const entt::entity> party_entities,
                                          const bof3::battle::CombatOptions& opts,
                                          const bof3::battle::CombatResolver& resolver, sim::DeterministicRng& rng,
                                          systems::Inventory* inventory, sim::EventBus* bus) {
    BatlEndState state{};
    state.step = BatlEndStep::ExpSplit;
    state.rewards = resolver.AwardVictory(reg, defeated_enemies, party_entities, opts, rng, inventory, bus);
    return state;
}

bool BatlEndOverlay::AdvanceStep(BatlEndState& state, bool confirm_pressed) noexcept {
    if (state.finished || !confirm_pressed) return false;
    switch (state.step) {
    case BatlEndStep::ExpSplit:
        state.step = BatlEndStep::LevelUp;
        return true;
    case BatlEndStep::LevelUp:
        state.step = BatlEndStep::ZennyAndDrops;
        return true;
    case BatlEndStep::ZennyAndDrops:
        state.step = BatlEndStep::ReturnToArea;
        state.finished = true;
        return true;
    case BatlEndStep::ReturnToArea:
        state.finished = true;
        return false;
    }
    return false;
}

} // namespace bof3::overlays::battle
