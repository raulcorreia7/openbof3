#include <bof3/systems/battle.hpp>
#include <bof3/systems/enemy_scaling.hpp>

#include <algorithm>

namespace bof3::systems {

namespace {

using namespace core::literals;

static_assert(kTurnRegenSentinelVital == kSentinelVitalValue, "turn regen sentinel must match scaling sentinel");

constexpr i64 kZeroHpAp = 0;

void ClearCurrentTurnTags(entt::registry& reg) {
    auto prev_turns = reg.view<IsCurrentTurn>();
    for (const entt::entity entity : prev_turns) {
        reg.remove<IsCurrentTurn>(entity);
        if (reg.all_of<WaitingForInput>(entity)) {
            reg.remove<WaitingForInput>(entity);
        }
    }
}

[[nodiscard]] bool AlreadyActed(const BattleContext* ctx, entt::entity e) noexcept {
    if (ctx == nullptr) return false;
    return std::ranges::find(ctx->turn_history, e) != ctx->turn_history.end();
}

template <typename View>
void ScanFastest(const View& view, const BattleContext* ctx, bool skip_acted, entt::entity& best,
                 i64& best_agility) noexcept {
    for (const auto [entity, resolved, vitals] : view.each()) {
        if (!vitals.Alive()) continue;
        if (skip_acted && AlreadyActed(ctx, entity)) continue;
        const bool faster = resolved.agility > best_agility;
        const bool tied = resolved.agility == best_agility && entity < best;
        if (best == entt::null || faster || tied) {
            best_agility = resolved.agility;
            best = entity;
        }
    }
}

[[nodiscard]] entt::entity PickFastestActor(entt::registry& reg, const BattleContext* ctx, bool skip_acted) {
    entt::entity best = entt::null;
    i64 best_agility = 0;
    ScanFastest(reg.view<const IsAlly, const ResolvedAttributes, const Vitals>(), ctx, skip_acted, best, best_agility);
    ScanFastest(reg.view<const IsEnemy, const ResolvedAttributes, const Vitals>(), ctx, skip_acted, best, best_agility);
    return best;
}

void ApplyTurnStartUpkeep(entt::registry& reg, entt::entity next_actor, BattleContext& ctx, sim::EventBus* bus) {
    ctx.turn_history.push_back(next_actor);
    ++ctx.round_index;
    // Order matters: run Dragon AP upkeep and revert check BEFORE turn AP regen.
    (void)StepDragonFormUpkeep(reg, next_actor);
    if (ctx.turn_regen.enabled && ctx.turn_regen.percent != 0) {
        sim::EventBus* active_bus = bus != nullptr ? bus : ctx.event_bus;
        (void)ApplyTurnRegen(reg, next_actor, ctx.turn_regen, reg.all_of<IsAlly>(next_actor), active_bus);
    }
    if (auto* dragon = reg.try_get<DragonFormState>(next_actor)) dragon->reverting = false;
}

[[nodiscard]] FeedbackCue BuildCritFeedbackCue() noexcept {
    constexpr core::StrID kCritSfxId = "sfx.battle.crit"_id;
    constexpr f32 kCritRumbleLow = 0.45f;
    constexpr f32 kCritRumbleHigh = 0.85f;
    constexpr f32 kCritShake = 6.0f;
    constexpr f32 kCritDurationSec = 0.25f;
    return FeedbackCue{
        .sfx_id = kCritSfxId,
        .rumble_low = kCritRumbleLow,
        .rumble_high = kCritRumbleHigh,
        .shake_intensity = kCritShake,
        .duration_sec = kCritDurationSec,
    };
}

void ApplySpellToTarget(entt::registry& reg, BattleContext& ctx, entt::entity target,
                        const ResolvedAttributes& caster_stats, const Vitals& caster_vitals, bool is_ally,
                        const SpellPrototype& spell, sim::EventBus* bus, SpellCastEvent& event, bool& any_crit) {
    if (target == entt::null || !reg.valid(target)) return;
    const auto* target_stats = reg.try_get<ResolvedAttributes>(target);
    const auto* target_vitals = reg.try_get<Vitals>(target);
    if (target_stats == nullptr || target_vitals == nullptr) return;

    const ResolvedAttributes target_stats_copy = *target_stats;
    const i64 max_hp = target_stats_copy.max_hp;
    ctx.last_compute_crit = false;
    const i64 amount =
        ctx.rules->ComputeDamage(caster_stats, target_stats_copy, &spell, is_ally, caster_vitals, ctx.rng);
    if (ctx.rules->LastWasCrit()) any_crit = true;

    reg.patch<Vitals>(target, [amount, max_hp, &spell](Vitals& v) {
        v.hp = spell.is_heal ? std::min(max_hp, v.hp + amount) : std::max<i64>(kZeroHpAp, v.hp - amount);
    });
    event.targets.push_back(target);
    event.total_delta += amount;
    if (!spell.is_heal) (void)EvaluateBossPhases(reg, target, bus);
}

} // namespace

entt::entity AdvanceTurnQueue(entt::registry& reg, sim::EventBus* bus) {
    ClearCurrentTurnTags(reg);
    auto* ctx = reg.ctx().find<BattleContext>();
    entt::entity next_actor = PickFastestActor(reg, ctx, true);
    if (next_actor == entt::null && ctx != nullptr && !ctx->turn_history.empty()) {
        ctx->turn_history.clear();
        next_actor = PickFastestActor(reg, ctx, false);
    }
    if (next_actor == entt::null) return entt::null;

    reg.emplace<IsCurrentTurn>(next_actor);
    if (reg.all_of<IsAlly>(next_actor)) reg.emplace<WaitingForInput>(next_actor);
    if (ctx != nullptr) ApplyTurnStartUpkeep(reg, next_actor, *ctx, bus);
    return next_actor;
}

SpellCastEvent ExecuteSpell(entt::registry& reg, entt::entity caster, Span<const entt::entity> targets,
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
    bool any_crit = false;
    for (const entt::entity target : targets) {
        ApplySpellToTarget(reg, ctx, target, caster_stats_copy, caster_vitals_copy, is_ally, spell, bus, event,
                           any_crit);
    }
    if (any_crit && !event.crit_cue_emitted) {
        event.is_crit = true;
        event.crit_cue_emitted = true;
        event.feedback = BuildCritFeedbackCue();
    }
    if (bus != nullptr) bus->Emit<SpellCastEvent>(event);
    return event;
}

} // namespace bof3::systems
