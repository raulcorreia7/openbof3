#include "battle_controller.hpp"

#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/stats.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace bof3 {
namespace {

constexpr u32 kBattleCommandCount = 6u;
constexpr i64 kEnemyBaseAgility = 6;
constexpr i64 kSpellApCost = 4;
constexpr i64 kHerbHealAmount = 25;
constexpr f64 kAttackPowerScale = 1.0;
constexpr f64 kAttackBasePower = 6.0;
constexpr f64 kSpellPowerScale = 1.5;
constexpr f64 kSpellBasePower = 14.0;
constexpr f64 kPerfectAccuracy = 100.0;
constexpr i32 kDefaultExamineDenom = 4;
constexpr u64 kPercentRollMin = 1u;
constexpr u64 kPercentRollMax = 100u;
constexpr core::StrID kHerbItemId{"item.herb"};
constexpr core::StrID kAttackSpellId{"skill.attack"};
constexpr core::StrID kFlareSpellId{"skill.flare"};

[[nodiscard]] systems::SpellPrototype MakeAttackSpell() {
    systems::SpellPrototype spell{};
    spell.id = kAttackSpellId;
    spell.name = "Attack";
    spell.power_scale = kAttackPowerScale;
    spell.base_power = kAttackBasePower;
    spell.accuracy_pct = kPerfectAccuracy;
    spell.uses_intelligence = false;
    return spell;
}

[[nodiscard]] systems::SpellPrototype MakeFlareSpell() {
    const BMagicRingSpec ring = BMagicRules::RingSpec(BMagicRingSpell::Flare);
    systems::SpellPrototype spell{};
    spell.id = kFlareSpellId;
    spell.name = "Flare";
    spell.ap_cost = kSpellApCost;
    spell.power_scale = kSpellPowerScale;
    spell.base_power = kSpellBasePower;
    spell.accuracy_pct = kPerfectAccuracy;
    spell.uses_intelligence = true;
    spell.particles.burst_count = ring.band_count;
    return spell;
}

} // namespace

void BattleController::Reset() noexcept {
    EndEnemyTurnTicket();
    *this = BattleController{};
}

void BattleController::BeginEnemyTurnTicket(entt::entity enemy, bool is_boss) {
    EndEnemyTurnTicket();
    if (m_ai_director == nullptr || !m_ai_director->IsEnabled()) return;
    auto& coord = m_ai_director->Coordinator();
    const sim::TicketPoolId pool_id =
        sim::BuiltinPoolId(RoleToTicketPool(is_boss ? EnemyAiRole::Boss : EnemyAiRole::Melee));
    auto lease = coord.FindActiveLease(enemy, pool_id);
    if (!lease.has_value()) {
        const f32 score = is_boss ? kBossSignatureBaseScore : kDefaultEnemyBaseScore;
        const u8 tier = is_boss ? kBossSignaturePriorityTier : kDefaultEnemyPriorityTier;
        (void)coord.SubmitBid({enemy, pool_id, score, kDefaultEnemyStarvationWeight, 0.0f, -1.0f, tier, !is_boss});
        (void)coord.ResolveBids();
        lease = coord.FindActiveLease(enemy, pool_id);
    }
    if (lease.has_value() && lease->Valid()) {
        m_active_enemy_ticket = *lease;
        ++m_tickets_acquired;
    }
}

void BattleController::EndEnemyTurnTicket() noexcept {
    if (!m_active_enemy_ticket.Valid()) return;
    if (m_ai_director != nullptr) (void)m_ai_director->Coordinator().Release(m_active_enemy_ticket);
    m_active_enemy_ticket = {};
    ++m_tickets_released;
}

entt::entity BattleController::FirstAliveEntity(const entt::registry& reg, bool allies) {
    auto find_alive = [](const auto& view) -> entt::entity {
        for (const auto [e, v] : view.each()) {
            if (v.Alive()) return e;
        }
        return entt::null;
    };
    return allies ? find_alive(reg.view<const systems::IsAlly, const systems::Vitals>())
                  : find_alive(reg.view<const systems::IsEnemy, const systems::Vitals>());
}

entt::entity BattleController::FindBlockingBossPart(const entt::registry& reg, entt::entity boss) {
    for (const auto [part_e, part, v] : reg.view<const systems::IsBossPart, const systems::Vitals>().each()) {
        if (part.core_boss == boss && part.blocks_core && v.Alive()) return part_e;
    }
    return entt::null;
}

usize BattleController::ActiveEnemyCount(const entt::registry& reg) {
    usize alive = 0u;
    for (const auto [e, v] : reg.view<const systems::IsEnemy, const systems::Vitals>().each()) {
        (void)e;
        if (v.Alive()) ++alive;
    }
    return alive;
}

BattleTickResult BattleController::CheckBattleEnd(BattleContextArgs& args) {
    const auto& reg = args.world.Registry();
    if (FirstAliveEntity(reg, false) == entt::null) {
        EnterVictory(args);
        return BattleTickResult::EnterVictory;
    }
    if (FirstAliveEntity(reg, true) == entt::null) {
        EndEnemyTurnTicket();
        m_phase = BattlePhase::Defeat;
        args.session.last_battle_outcome = systems::BattleOutcome::Defeat;
        CleanupEnemies(args.world.Registry());
        m_ai_director.reset();
        return BattleTickResult::EnterGameOver;
    }
    return BattleTickResult::Stay;
}

void BattleController::ResolveEnemyTurn(BattleContextArgs& args, entt::entity enemy) {
    auto& reg = args.world.Registry();
    BeginEnemyTurnTicket(enemy, reg.all_of<systems::BossPhaseGraph>(enemy));
    struct TicketReleaseScope {
        BattleController* ctrl;
        ~TicketReleaseScope() noexcept { ctrl->EndEnemyTurnTicket(); }
    } release_scope{this};

    const entt::entity ally = FirstAliveEntity(reg, true);
    if (ally == entt::null) return;
    const systems::SpellPrototype strike = MakeAttackSpell();
    const std::array<entt::entity, 1> targets{ally};
    const systems::SpellCastEvent ev =
        systems::ExecuteSpell(reg, enemy, Span<const entt::entity>(targets), strike, &args.world.EventsBus());
    i64 shown_dmg = ev.total_delta;
    if (m_defending && shown_dmg > 0) {
        const i64 halved = std::max<i64>(1, shown_dmg / 2);
        const i64 refund = shown_dmg - halved;
        reg.patch<systems::Vitals>(ally, [refund](systems::Vitals& v) { v.hp += refund; });
        shown_dmg = halved;
        m_defending = false;
    }
    if (shown_dmg > 0) {
        m_damage_fx.Spawn({kHeroPopupBaseX, kHeroPopupBaseY, shown_dmg, DamagePopupKind::Damage});
    }
}

i64 BattleController::ApplySideChannelSpellCrit(entt::registry& reg, sim::EventBus& bus, entt::entity hero,
                                                entt::entity target, i64 damage) {
    const auto* h_stats = reg.try_get<systems::ResolvedAttributes>(hero);
    const auto* t_stats = reg.try_get<systems::ResolvedAttributes>(target);
    if (h_stats == nullptr || t_stats == nullptr) return damage;
    const i32 crit_pct = systems::EvalSpellCritChancePct({
        .base_pct = m_spell_crit_base_pct,
        .caster_int = h_stats->intelligence,
        .target_int = t_stats->intelligence,
        .caster_phys_crit = static_cast<i32>(std::llround(h_stats->crit_rate)),
        .is_party = true,
        .curve = sim::ScaleCurve::Revamped,
        .rng_bonus_pct = systems::kSpellCritModernBonusPct,
    });
    const u64 roll = m_spell_crit_rng.Range(kPercentRollMin, kPercentRollMax);
    if (crit_pct < systems::kNeutralRatePct && std::cmp_greater(roll, crit_pct)) return damage;
    const i64 boosted = systems::ApplySpellCritDamage(damage);
    const i64 bonus = std::max<i64>(0, boosted - damage);
    reg.patch<systems::Vitals>(target, [bonus](systems::Vitals& v) { v.hp = std::max<i64>(0, v.hp - bonus); });
    (void)systems::EvaluateBossPhases(reg, target, &bus);
    m_last_spell_crit = true;
    return boosted;
}

i64 BattleController::FinalizeOffenseDamage(BattleContextArgs& args, entt::entity hero, entt::entity actual_target,
                                            bool use_skill, const systems::SpellCastEvent& ev, bool& out_crit) {
    i64 final_damage = ev.total_delta;
    bool crit_emitted = ev.crit_cue_emitted;
    if (ev.is_crit) {
        m_last_spell_crit = use_skill;
        bool guard = false;
        EmitCritFeedback(&args.world.EventsBus(), use_skill, guard);
    } else if (use_skill && final_damage > 0 && args.features.use_modern_battle_rules && m_spell_crit_base_pct > 0) {
        final_damage =
            ApplySideChannelSpellCrit(args.world.Registry(), args.world.EventsBus(), hero, actual_target, final_damage);
        if (m_last_spell_crit) EmitCritFeedback(&args.world.EventsBus(), true, crit_emitted);
    }
    out_crit = m_last_spell_crit || ev.is_crit;
    return final_damage;
}

void BattleController::ExecuteOffense(BattleContextArgs& args, entt::entity hero, entt::entity target, bool use_skill) {
    auto& reg = args.world.Registry();
    m_last_core_blocked = false;
    m_last_spell_crit = false;
    m_last_damage_amount = 0;

    entt::entity actual_target = target;
    if (systems::IsBossCoreBlocked(reg, target)) {
        m_last_core_blocked = true;
        actual_target = FindBlockingBossPart(reg, target);
        if (actual_target == entt::null) return;
    }
    const systems::SpellPrototype spell = use_skill ? MakeFlareSpell() : MakeAttackSpell();
    const std::array<entt::entity, 1> targets{actual_target};
    const systems::SpellCastEvent ev =
        systems::ExecuteSpell(reg, hero, Span<const entt::entity>(targets), spell, &args.world.EventsBus());
    bool any_crit = false;
    m_last_damage_amount = FinalizeOffenseDamage(args, hero, actual_target, use_skill, ev, any_crit);
    if (m_last_damage_amount > 0) {
        m_damage_fx.Spawn({kEnemyPopupBaseX, kEnemyPopupBaseY, m_last_damage_amount,
                           any_crit ? DamagePopupKind::Crit : DamagePopupKind::Damage});
    }
    if (m_ai_director != nullptr) {
        if (const auto* tv = reg.try_get<systems::Vitals>(actual_target); tv != nullptr && !tv->Alive()) {
            (void)m_ai_director->SetEntityDefeated(actual_target);
        }
    }
}

bool BattleController::ExecuteUtility(BattleContextArgs& args, entt::entity hero, BattleMenuCommand cmd) {
    auto& reg = args.world.Registry();
    auto& bctx = reg.ctx().get<systems::BattleContext>();
    if (cmd == BattleMenuCommand::Defend) {
        m_defending = true;
        return false;
    }
    if (cmd == BattleMenuCommand::Item) {
        if (!systems::RemoveStack(args.session.inventory, kHerbItemId, 1)) return false;
        const auto* stats = reg.try_get<systems::ResolvedAttributes>(hero);
        const i64 max_hp = stats != nullptr ? stats->max_hp : kInitialHeroHp;
        const i64 heal = systems::ScaleItemEffect(
            {.amount = kHerbHealAmount, .kind = systems::ItemEffectKind::HpHeal, .target_max_pool = max_hp});
        reg.patch<systems::Vitals>(hero, [heal, max_hp](systems::Vitals& v) { v.hp = std::min(max_hp, v.hp + heal); });
        m_damage_fx.Spawn({kHeroPopupBaseX, kHeroPopupBaseY, heal, DamagePopupKind::Heal});
        return false;
    }
    if (cmd == BattleMenuCommand::Examine) {
        m_last_examine_learned =
            bctx.rules->CheckExamineLearn(kDefaultExamineDenom, m_examine_attempts, bctx.rng, bctx.learn_pity);
        m_examine_attempts = m_last_examine_learned ? 0u : bctx.learn_pity.consecutive_misses;
        return false;
    }
    if (cmd == BattleMenuCommand::Escape) {
        const auto* hero_stats = reg.try_get<systems::ResolvedAttributes>(hero);
        if (hero_stats != nullptr &&
            bctx.rules->CheckEscape(*hero_stats, kEnemyBaseAgility, m_escape_attempts, bctx.rng, bctx.escape_pity)) {
            EndEnemyTurnTicket();
            m_phase = BattlePhase::Escaped;
            m_escape_attempts = 0u;
            CleanupEnemies(reg);
            m_ai_director.reset();
            return true;
        }
        m_escape_attempts = bctx.escape_pity.consecutive_misses;
    }
    return false;
}

BattleTickResult BattleController::ExecuteCommand(BattleContextArgs& args, BattleMenuCommand cmd) {
    if (m_phase != BattlePhase::Active) return BattleTickResult::Stay;
    auto& reg = args.world.Registry();
    const entt::entity hero = FirstAliveEntity(reg, true);
    const entt::entity target = FirstAliveEntity(reg, false);
    if (hero == entt::null || target == entt::null) return CheckBattleEnd(args);

    ++m_turns_executed;
    if (cmd == BattleMenuCommand::Attack || cmd == BattleMenuCommand::Skill) {
        ExecuteOffense(args, hero, target, cmd == BattleMenuCommand::Skill);
    } else if (ExecuteUtility(args, hero, cmd)) {
        return BattleTickResult::ReturnField;
    }
    if (const BattleTickResult end = CheckBattleEnd(args); end != BattleTickResult::Stay) return end;
    const entt::entity next = systems::AdvanceTurnQueue(reg, systems::kDefaultTurnDtSec, &args.world.EventsBus());
    if (next != entt::null && reg.all_of<systems::IsEnemy>(next)) {
        ResolveEnemyTurn(args, next);
        return CheckBattleEnd(args);
    }
    return BattleTickResult::Stay;
}

BattleTickResult BattleController::TickTransition(BattleContextArgs& args) {
    if (m_phase != BattlePhase::Transition) return BattleTickResult::EnterBattle;
    if (m_transition_ticks > 0u) {
        --m_transition_ticks;
        return BattleTickResult::Stay;
    }
    EnterBattle(args);
    return BattleTickResult::EnterBattle;
}

BattleTickResult BattleController::TickBattle(BattleContextArgs& args, u32 repeated, u32 pressed, f64 dt) {
    m_damage_fx.Advance(dt);
    AdvanceCritVisual(dt);
    if (m_ai_director != nullptr) (void)m_ai_director->Tick(static_cast<f32>(dt));
    u32 idx = static_cast<u32>(m_selected_cmd);
    if ((repeated & sim::HostInputDown) != 0u) idx = (idx + 1u) % kBattleCommandCount;
    if ((repeated & sim::HostInputUp) != 0u) idx = (idx + kBattleCommandCount - 1u) % kBattleCommandCount;
    m_selected_cmd = static_cast<BattleMenuCommand>(idx);
    if ((pressed & sim::HostInputConfirm) != 0u) return ExecuteCommand(args, m_selected_cmd);
    return BattleTickResult::Stay;
}

BattleTickResult BattleController::TickVictory(BattleContextArgs& args, u32 pressed) {
    (void)args;
    if ((pressed & (sim::HostInputConfirm | sim::HostInputCancel)) != 0u) {
        m_phase = BattlePhase::Idle;
        return BattleTickResult::ReturnField;
    }
    return BattleTickResult::Stay;
}

} // namespace bof3
