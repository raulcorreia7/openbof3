#pragma once

#include <bof3/battle_ai_director.hpp>
#include <bof3/bmagic_rules.hpp>
#include <bof3/boss_rules.hpp>
#include <bof3/systems/battle.hpp>
#include <engine/sim/world.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "runtime_state.hpp"
#include "sys/fade.hpp"

#include <memory>

namespace bof3 {

enum class BattlePhase : u8 {
    Idle = 0,
    Transition,
    Active,
    Victory,
    Defeat,
    Escaped,
};

enum class BattleMenuCommand : u8 {
    Attack = 0,
    Skill,
    Defend,
    Item,
    Examine,
    Escape,
};

enum class BattleTickResult : u8 {
    Stay = 0,
    EnterBattle,
    EnterVictory,
    EnterGameOver,
    ReturnField,
};

struct BattleContextArgs {
    sim::SimWorld& world;
    RuntimeSessionState& session;
    const RuntimeFeatureFlags& features;
    FadeState& fade;
};

// Orchestrates BattleTransition, Battle, and BattleVictory wiring battle rules, AI director,
// enemy scaling, boss rules, battle magic helpers, and post-battle recovery.
class BattleController {
public:
    void Reset() noexcept;
    void BeginTransition(const BattleRequest& request, FadeState& fade);
    void EnterBattle(BattleContextArgs& args);
    void EnterVictory(BattleContextArgs& args);
    static void CleanupEnemies(entt::registry& reg);

    [[nodiscard]] BattleTickResult TickTransition(BattleContextArgs& args);
    [[nodiscard]] BattleTickResult TickBattle(BattleContextArgs& args, u32 repeated, u32 pressed, f64 dt);
    [[nodiscard]] BattleTickResult TickVictory(BattleContextArgs& args, u32 pressed);

    [[nodiscard]] BattleTickResult ExecuteCommand(BattleContextArgs& args, BattleMenuCommand cmd);

    void RenderTransition(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;
    void RenderBattle(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio,
                      const entt::registry& reg, const RuntimeSessionState& session) const;
    void RenderVictory(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] BattlePhase Phase() const noexcept { return m_phase; }
    [[nodiscard]] BattleMenuCommand SelectedCommand() const noexcept { return m_selected_cmd; }
    [[nodiscard]] u32 EncounterId() const noexcept { return m_request.encounter_id; }
    [[nodiscard]] u32 BossAiId() const noexcept { return m_request.boss_ai_id; }
    [[nodiscard]] bool IsBossBattle() const noexcept { return m_request.is_boss; }
    [[nodiscard]] static usize ActiveEnemyCount(const entt::registry& reg);
    [[nodiscard]] u8 BossPhaseTier() const noexcept;
    [[nodiscard]] i64 RewardExp() const noexcept { return m_reward_exp; }
    [[nodiscard]] i64 RewardZenny() const noexcept { return m_reward_zenny; }
    [[nodiscard]] usize RecoveredCount() const noexcept { return m_recovered_count; }
    [[nodiscard]] u32 TurnsExecuted() const noexcept { return m_turns_executed; }
    [[nodiscard]] bool AiDirectorActive() const noexcept { return m_ai_director != nullptr; }
    [[nodiscard]] bool LastExamineLearned() const noexcept { return m_last_examine_learned; }

private:
    void ConfigureRulesAndDirector(BattleContextArgs& args);
    void SpawnEnemies(BattleContextArgs& args);
    static void ResolveEnemyTurn(BattleContextArgs& args, entt::entity enemy);
    void ExecuteOffense(BattleContextArgs& args, entt::entity hero, entt::entity target, bool use_skill);
    [[nodiscard]] bool ExecuteUtility(BattleContextArgs& args, entt::entity hero, BattleMenuCommand cmd);
    [[nodiscard]] BattleTickResult CheckBattleEnd(BattleContextArgs& args);
    [[nodiscard]] static entt::entity FirstAliveEntity(const entt::registry& reg, bool allies);

    std::unique_ptr<BattleAiDirector> m_ai_director;
    BattlePhase m_phase = BattlePhase::Idle;
    BattleRequest m_request{};
    BattleMenuCommand m_selected_cmd = BattleMenuCommand::Attack;
    u32 m_transition_ticks = 0u;
    u32 m_turns_executed = 0u;
    u32 m_escape_attempts = 0u;
    u32 m_examine_attempts = 0u;
    i64 m_reward_exp = 0;
    i64 m_reward_zenny = 0;
    usize m_recovered_count = 0u;
    bool m_last_examine_learned = false;
};

} // namespace bof3
