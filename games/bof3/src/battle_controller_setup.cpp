#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/post_battle_recovery.hpp>
#include <bof3/systems/stats.hpp>

#include "battle_controller.hpp"

#include <algorithm>

namespace bof3 {
namespace {

constexpr u32 kBattleFadeOutFrames = 8u;
constexpr u32 kBattleFadeInFrames = 10u;
constexpr i64 kEnemyBaseHp = 18;
constexpr i64 kEnemyBaseAp = 6;
constexpr i64 kEnemyBasePower = 7;
constexpr i64 kEnemyBaseDefense = 4;
constexpr i64 kEnemyBaseAgility = 6;
constexpr i64 kEnemyBaseInt = 4;
constexpr i64 kBossHpMultiplier = 3;
constexpr i64 kBaseExpReward = 24;
constexpr i64 kBaseZennyReward = 35;
constexpr f64 kBossPhaseTwoRatio = 0.5;
constexpr f64 kBossEnragedRatio = 0.25;
constexpr core::StrID kBossPhaseTwoEvent{"boss.phase_two"};
constexpr core::StrID kBossEnragedEvent{"boss.enraged"};

} // namespace

void BattleController::CleanupEnemies(entt::registry& reg) {
    auto enemies = reg.view<systems::IsEnemy>();
    reg.destroy(enemies.begin(), enemies.end());
}

void BattleController::BeginTransition(const BattleRequest& request, FadeState& fade) {
    m_request = request;
    if (m_request.enemy_count == 0u) m_request.enemy_count = 1u;
    m_transition_ticks = request.transition_ticks;
    m_phase = BattlePhase::Transition;
    fade.Start(FadeKind::WhiteOut, kBattleFadeOutFrames);
}

void BattleController::ConfigureRulesAndDirector(BattleContextArgs& args) {
    auto& reg = args.world.Registry();
    auto& bctx = reg.ctx().contains<systems::BattleContext>() ? reg.ctx().get<systems::BattleContext>()
                                                              : reg.ctx().emplace<systems::BattleContext>();
    if (args.features.use_modern_battle_rules) {
        bctx.SetRules(std::make_unique<systems::ModernRules>());
    } else {
        bctx.SetRules(std::make_unique<systems::VanillaRules>());
    }
    bctx.turn_history.clear();
    bctx.round_index = 0u;

    if (args.features.enable_ai_director) {
        m_ai_director = std::make_unique<BattleAiDirector>();
        DirectorPacingInput pacing{};
        pacing.party_avg_level = static_cast<i32>(std::max<i64>(1, m_request.enemy_level));
        m_ai_director->Configure(pacing);
    } else {
        m_ai_director.reset();
    }
}

void BattleController::SpawnEnemies(BattleContextArgs& args) {
    auto& reg = args.world.Registry();
    CleanupEnemies(reg);
    const u32 count = std::max(1u, m_request.enemy_count);
    for (u32 i = 0u; i < count; ++i) {
        const entt::entity enemy = reg.create();
        const bool is_boss = m_request.is_boss && i == 0u;
        systems::BaseAttributes base{};
        base.level = std::max<i64>(1, m_request.enemy_level);
        base.max_hp = is_boss ? kEnemyBaseHp * kBossHpMultiplier : kEnemyBaseHp;
        base.max_ap = kEnemyBaseAp;
        base.power = kEnemyBasePower;
        base.defense = kEnemyBaseDefense;
        base.agility = kEnemyBaseAgility;
        base.intelligence = kEnemyBaseInt;
        reg.emplace<systems::BaseAttributes>(enemy, base);
        reg.emplace<systems::Vitals>(enemy,
                                     systems::Vitals{base.max_hp, base.max_ap, 0.0, systems::kDefaultAtbThreshold});
        reg.emplace<systems::IsEnemy>(enemy);
        if (args.features.enable_enemy_scaling && args.session.scaling_config.enabled) {
            systems::ApplyUnboundedEnemyScaling(reg, enemy, base.level, args.session.scaling_config);
        }
        if (is_boss) {
            systems::BossPhaseGraph graph{};
            graph.thresholds.push_back({systems::BossPhase::PhaseTwo, kBossPhaseTwoRatio, kBossPhaseTwoEvent, {}});
            graph.thresholds.push_back({systems::BossPhase::Enraged, kBossEnragedRatio, kBossEnragedEvent, {}});
            (void)graph.machine.TransitionTo(systems::BossPhase::PhaseOne);
            reg.emplace<systems::BossPhaseGraph>(enemy, std::move(graph));
            (void)BossRules::EnemySpec(m_request.boss_ai_id);
        }
        if (m_ai_director != nullptr) {
            EnemyCombatantDesc desc{.entity = enemy,
                                    .role = is_boss ? EnemyAiRole::Boss : EnemyAiRole::Melee,
                                    .is_boss = is_boss,
                                    .boss_ai_id = m_request.boss_ai_id};
            if (is_boss) {
                (void)m_ai_director->RegisterBoss(desc);
            } else {
                (void)m_ai_director->RegisterEnemy(desc);
            }
        }
    }
    (void)systems::ResolveDirtyStats(reg);
}

void BattleController::EnterBattle(BattleContextArgs& args) {
    m_phase = BattlePhase::Active;
    m_selected_cmd = BattleMenuCommand::Attack;
    m_turns_executed = 0u;
    m_escape_attempts = 0u;
    m_examine_attempts = 0u;
    m_last_examine_learned = false;
    args.session.last_battle_encounter_id = m_request.encounter_id;
    args.session.last_boss_ai_id = m_request.boss_ai_id;

    ConfigureRulesAndDirector(args);
    SpawnEnemies(args);
    args.fade.Start(FadeKind::BlackIn, kBattleFadeInFrames);
}

void BattleController::EnterVictory(BattleContextArgs& args) {
    m_phase = BattlePhase::Victory;
    const i64 level = std::max<i64>(1, m_request.enemy_level);
    const i64 count = static_cast<i64>(std::max(1u, m_request.enemy_count));
    systems::RewardScaleRequest exp_req{.value = kBaseExpReward * count,
                                        .kind = systems::RewardKind::Exp,
                                        .base_level = 1,
                                        .effective_level = level,
                                        .is_boss = m_request.is_boss,
                                        .enabled = args.features.enable_enemy_scaling};
    systems::RewardScaleRequest zenny_req = exp_req;
    zenny_req.value = kBaseZennyReward * count;
    zenny_req.kind = systems::RewardKind::Zenny;
    m_reward_exp = systems::ScaleReward(exp_req);
    m_reward_zenny = systems::ScaleReward(zenny_req);

    args.session.inventory.currency += m_reward_zenny;
    args.session.total_exp_earned += m_reward_exp;
    args.session.total_zenny_earned += m_reward_zenny;
    ++args.session.encounters_won;
    args.session.last_battle_outcome = systems::BattleOutcome::Victory;

    if (args.features.enable_post_battle_recovery) {
        m_recovered_count = systems::ApplyPostBattleRecovery(
            args.world.Registry(), args.session.roster, args.features.recovery_mode, args.session.last_battle_outcome);
    } else {
        m_recovered_count = 0u;
    }
    if (m_request.is_boss) {
        (void)BossRules::EvaluateEnding(m_request.encounter_id, BossRules::kBattleResultVictory, 0u);
    }
    CleanupEnemies(args.world.Registry());
    m_ai_director.reset();
}

} // namespace bof3
