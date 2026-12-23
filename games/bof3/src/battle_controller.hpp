#pragma once

#include <bof3/audio_cues.hpp>
#include <bof3/battle_ai_director.hpp>
#include <bof3/bmagic_rules.hpp>
#include <bof3/boss_rules.hpp>
#include <bof3/systems/battle.hpp>
#include <bof3/systems/enemy_encounter_tier.hpp>
#include <engine/base/rng.hpp>
#include <engine/sim/world.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "battle_damage_fx.hpp"
#include "runtime_state.hpp"
#include "sys/fade.hpp"

#include <memory>
#include <vector>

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

inline constexpr u8 kDefaultEnemyHeightPx = 32u;
inline constexpr u8 kLargeEnemyHeightThresholdPx = 44u;

struct EnemySpawnCandidate {
    u32 enemy_id = 0u;
    u8 reach = 0u;
    u8 height = kDefaultEnemyHeightPx;
    bool is_normal = true;
};

struct EnemySpawnPlacement {
    i32 half_x = 0;
    i32 half_y = 0;
    u8 reach = 0u;
    u8 height = kDefaultEnemyHeightPx;
    u32 enemy_id = 0u;
    bool used_fallback_pass = false;
};

struct EncounterPlacementConfig {
    i32 origin_half_x = 0;
    i32 origin_half_y = 0;
    u8 scroll_dir = 0u;
    u8 default_reach = 0u;
    u8 default_height = kDefaultEnemyHeightPx;
    std::vector<u8> enemy_reaches{};
    std::vector<EnemySpawnCandidate> companion_candidates{};
};

struct CritVisualState {
    f32 remaining_sec = 0.0f;
    f32 duration_sec = 0.0f;
    f32 flash_alpha = 0.0f;
    f32 camera_punch_px = 0.0f;
    bool banner_visible = false;
    bool is_spell_crit = false;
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

    void SetPlacementConfig(EncounterPlacementConfig cfg);
    void SetSpellCritBasePct(i32 base_pct) noexcept { m_spell_crit_base_pct = base_pct; }
    void SetSpellCritSeed(u64 seed) noexcept {
        m_spell_crit_rng = core::Xoshiro256PlusPlus{core::SplitMix64{seed}.NextU64()};
    }
    [[nodiscard]] static Opt<EnemySpawnPlacement> FindEncounterEnemySlot(Span<const EnemySpawnPlacement> placed,
                                                                         u32 total_enemies, u32 placed_index, u8 reach,
                                                                         i32 origin_half_x, i32 origin_half_y,
                                                                         u8 scroll_dir,
                                                                         u8 height = kDefaultEnemyHeightPx) noexcept;
    [[nodiscard]] static bool ArePlacementsClear(const EnemySpawnPlacement& a, const EnemySpawnPlacement& b,
                                                 i32 extra_half_tiles = -1, u8 scroll_dir = 0u) noexcept;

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
    [[nodiscard]] u8 BossPhaseTier() const noexcept {
        return m_ai_director != nullptr ? m_ai_director->BossPhaseTier() : 1u;
    }
    [[nodiscard]] i64 RewardExp() const noexcept { return m_reward_exp; }
    [[nodiscard]] i64 RewardZenny() const noexcept { return m_reward_zenny; }
    [[nodiscard]] usize RecoveredCount() const noexcept { return m_recovered_count; }
    [[nodiscard]] u32 TurnsExecuted() const noexcept { return m_turns_executed; }
    [[nodiscard]] bool AiDirectorActive() const noexcept { return m_ai_director != nullptr; }
    [[nodiscard]] BattleAiDirector* AiDirector() noexcept { return m_ai_director.get(); }
    [[nodiscard]] const BattleAiDirector* AiDirector() const noexcept { return m_ai_director.get(); }
    [[nodiscard]] bool LastExamineLearned() const noexcept { return m_last_examine_learned; }
    [[nodiscard]] u32 ExamineAttempts() const noexcept { return m_examine_attempts; }
    [[nodiscard]] u32 TicketsAcquired() const noexcept { return m_tickets_acquired; }
    [[nodiscard]] u32 TicketsReleased() const noexcept { return m_tickets_released; }
    [[nodiscard]] bool HasActiveEnemyTicket() const noexcept { return m_active_enemy_ticket.Valid(); }
    [[nodiscard]] bool LastCoreBlocked() const noexcept { return m_last_core_blocked; }
    [[nodiscard]] bool LastSpellCrit() const noexcept { return m_last_spell_crit; }
    [[nodiscard]] bool IsDefending() const noexcept { return m_defending; }
    [[nodiscard]] u32 CritCueCount() const noexcept { return m_crit_cue_count; }
    [[nodiscard]] systems::EnemyEncounterTier EncounterTier() const noexcept { return m_encounter_tier; }
    [[nodiscard]] const CritVisualState& CritVisual() const noexcept { return m_crit_visual; }
    [[nodiscard]] i64 LastDamageAmount() const noexcept { return m_last_damage_amount; }
    [[nodiscard]] usize SkippedSpawnCount() const noexcept { return m_skipped_spawn_count; }
    [[nodiscard]] const BattleDamageFxQueue& DamageFx() const noexcept { return m_damage_fx; }
    [[nodiscard]] BattleDamageFxQueue& MutableDamageFx() noexcept { return m_damage_fx; }

private:
    void EmitCritFeedback(sim::EventBus* bus, bool is_spell_crit, bool& cast_emitted);
    void AdvanceCritVisual(f64 dt) noexcept;
    void ConfigureRulesAndDirector(BattleContextArgs& args);
    void SpawnEnemies(BattleContextArgs& args);
    void BeginEnemyTurnTicket(entt::entity enemy, bool is_boss);
    void EndEnemyTurnTicket() noexcept;
    void ResolveEnemyTurn(BattleContextArgs& args, entt::entity enemy);
    [[nodiscard]] i64 ApplySideChannelSpellCrit(entt::registry& reg, sim::EventBus& bus, entt::entity hero,
                                                entt::entity target, i64 damage);
    [[nodiscard]] i64 FinalizeOffenseDamage(BattleContextArgs& args, entt::entity hero, entt::entity actual_target,
                                            bool use_skill, const systems::SpellCastEvent& ev, bool& out_crit);
    void ExecuteOffense(BattleContextArgs& args, entt::entity hero, entt::entity target, bool use_skill);
    [[nodiscard]] bool ExecuteUtility(BattleContextArgs& args, entt::entity hero, BattleMenuCommand cmd);
    [[nodiscard]] BattleTickResult CheckBattleEnd(BattleContextArgs& args);
    [[nodiscard]] static entt::entity FirstAliveEntity(const entt::registry& reg, bool allies);
    [[nodiscard]] static entt::entity FindBlockingBossPart(const entt::registry& reg, entt::entity boss);

    static constexpr u64 kDefaultSpellCritSeed = 0xB0F3C170C170001ULL;

    std::unique_ptr<BattleAiDirector> m_ai_director;
    BattleDamageFxQueue m_damage_fx{};
    EncounterPlacementConfig m_placement_cfg{};
    core::Xoshiro256PlusPlus m_spell_crit_rng{core::SplitMix64{kDefaultSpellCritSeed}.NextU64()};
    sim::TicketHandle m_active_enemy_ticket{};
    BattlePhase m_phase = BattlePhase::Idle;
    BattleRequest m_request{};
    systems::EnemyEncounterTier m_encounter_tier = systems::EnemyEncounterTier::Normal;
    CritVisualState m_crit_visual{};
    BattleMenuCommand m_selected_cmd = BattleMenuCommand::Attack;
    u32 m_transition_ticks = 0u;
    u32 m_turns_executed = 0u;
    u32 m_escape_attempts = 0u;
    u32 m_examine_attempts = 0u;
    u32 m_tickets_acquired = 0u;
    u32 m_tickets_released = 0u;
    u32 m_crit_cue_count = 0u;
    i32 m_spell_crit_base_pct = systems::kSpellCritDefaultModernPct;
    i64 m_last_damage_amount = 0;
    i64 m_reward_exp = 0;
    i64 m_reward_zenny = 0;
    usize m_recovered_count = 0u;
    usize m_skipped_spawn_count = 0u;
    bool m_last_examine_learned = false;
    bool m_last_core_blocked = false;
    bool m_last_spell_crit = false;
    bool m_defending = false;
};

} // namespace bof3
