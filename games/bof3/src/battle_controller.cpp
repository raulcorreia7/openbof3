#include "battle_controller.hpp"

#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/stats.hpp>

#include <algorithm>
#include <array>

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
constexpr core::StrID kHerbItemId{"item.herb"};
constexpr core::StrID kAttackSpellId{"skill.attack"};
constexpr core::StrID kFlareSpellId{"skill.flare"};

[[nodiscard]] systems::SpellPrototype MakeAttackSpell() {
    systems::SpellPrototype spell{};
    spell.id = kAttackSpellId;
    spell.name = "Attack";
    spell.ap_cost = 0;
    spell.power_scale = kAttackPowerScale;
    spell.base_power = kAttackBasePower;
    spell.accuracy_pct = kPerfectAccuracy;
    spell.uses_intelligence = false;
    spell.is_heal = false;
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
    spell.is_heal = false;
    spell.particles.burst_count = ring.band_count;
    return spell;
}

} // namespace

void BattleController::Reset() noexcept {
    m_ai_director.reset();
    m_phase = BattlePhase::Idle;
    m_request = {};
    m_selected_cmd = BattleMenuCommand::Attack;
    m_transition_ticks = 0u;
    m_turns_executed = 0u;
    m_escape_attempts = 0u;
    m_examine_attempts = 0u;
    m_reward_exp = 0;
    m_reward_zenny = 0;
    m_recovered_count = 0u;
    m_last_examine_learned = false;
}

entt::entity BattleController::FirstAliveEntity(const entt::registry& reg, bool allies) {
    if (allies) {
        for (const auto [e, v] : reg.view<const systems::IsAlly, const systems::Vitals>().each()) {
            if (v.Alive()) return e;
        }
    } else {
        for (const auto [e, v] : reg.view<const systems::IsEnemy, const systems::Vitals>().each()) {
            if (v.Alive()) return e;
        }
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

u8 BattleController::BossPhaseTier() const noexcept {
    return m_ai_director != nullptr ? m_ai_director->BossPhaseTier() : 1u;
}

BattleTickResult BattleController::CheckBattleEnd(BattleContextArgs& args) {
    const auto& reg = args.world.Registry();
    if (FirstAliveEntity(reg, false) == entt::null) {
        EnterVictory(args);
        return BattleTickResult::EnterVictory;
    }
    if (FirstAliveEntity(reg, true) == entt::null) {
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
    const entt::entity ally = FirstAliveEntity(reg, true);
    if (ally == entt::null) return;
    const systems::SpellPrototype strike = MakeAttackSpell();
    const std::array<entt::entity, 1> targets{ally};
    (void)systems::ExecuteSpell(reg, enemy, Span<const entt::entity>(targets.data(), targets.size()), strike,
                                &args.world.EventsBus());
}

void BattleController::ExecuteOffense(BattleContextArgs& args, entt::entity hero, entt::entity target, bool use_skill) {
    auto& reg = args.world.Registry();
    const systems::SpellPrototype spell = use_skill ? MakeFlareSpell() : MakeAttackSpell();
    const std::array<entt::entity, 1> targets{target};
    (void)systems::ExecuteSpell(reg, hero, Span<const entt::entity>(targets.data(), targets.size()), spell,
                                &args.world.EventsBus());
    if (m_ai_director == nullptr) return;
    if (const auto* tv = reg.try_get<systems::Vitals>(target); tv != nullptr && !tv->Alive()) {
        (void)m_ai_director->SetEntityDefeated(target);
    }
}

bool BattleController::ExecuteUtility(BattleContextArgs& args, entt::entity hero, BattleMenuCommand cmd) {
    auto& reg = args.world.Registry();
    auto& bctx = reg.ctx().get<systems::BattleContext>();
    if (cmd == BattleMenuCommand::Item) {
        if (!systems::RemoveStack(args.session.inventory, kHerbItemId, 1)) return false;
        const auto* stats = reg.try_get<systems::ResolvedAttributes>(hero);
        const i64 max_hp = stats != nullptr ? stats->max_hp : kInitialHeroHp;
        const i64 heal = systems::ScaleItemEffect(
            {.amount = kHerbHealAmount, .kind = systems::ItemEffectKind::HpHeal, .target_max_pool = max_hp});
        reg.patch<systems::Vitals>(hero, [heal, max_hp](systems::Vitals& v) { v.hp = std::min(max_hp, v.hp + heal); });
        return false;
    }
    if (cmd == BattleMenuCommand::Examine) {
        ++m_examine_attempts;
        m_last_examine_learned =
            bctx.rules->CheckExamineLearn(kDefaultExamineDenom, m_examine_attempts, bctx.rng, bctx.learn_pity);
        return false;
    }
    if (cmd == BattleMenuCommand::Escape) {
        ++m_escape_attempts;
        const auto* hero_stats = reg.try_get<systems::ResolvedAttributes>(hero);
        if (hero_stats != nullptr &&
            bctx.rules->CheckEscape(*hero_stats, kEnemyBaseAgility, m_escape_attempts, bctx.rng, bctx.escape_pity)) {
            m_phase = BattlePhase::Escaped;
            CleanupEnemies(reg);
            m_ai_director.reset();
            return true;
        }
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
    const entt::entity next = systems::AdvanceTurnQueue(reg);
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
    if (m_ai_director != nullptr) {
        (void)m_ai_director->Tick(static_cast<f32>(dt));
    }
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
