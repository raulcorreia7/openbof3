#pragma once

// Authentic on-field 3D BOF3 battle scene: active FieldMap terrain, orbiting battle camera,
// depth-sorted 3D billboard SpriteDraws, round-based command-commit loop (NO ATB gauge!).

#include <bof3/content.hpp>
#include <bof3/events.hpp>
#include <bof3/types.hpp>
#include <engine/base/math.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>
#include <openbof/contract.hpp>

#include "../battle_damage_fx.hpp"
#include "../boss/boss_ai.hpp"
#include "../character/character_growth.hpp"
#include "../dragon/dragon_system.hpp"
#include "../magic/spell_timeline.hpp"
#include "combat_resolver.hpp"
#include "command_ring.hpp"
#include "turn_scheduler.hpp"

#include <entt/entity/registry.hpp>
#include <span>
#include <vector>

namespace bof3 {

inline constexpr u64 kBattlePartyTexBaseId = 0x700000ULL;
inline constexpr u64 kBattleEnemyTexBaseId = 0x800000ULL;

struct BattleSetup {
    u32 area_index = 0u;
    u32 encounter_slot = 0u;
    Vec3 field_origin{0.0f};
    f32 field_yaw_rad = 0.0f;
    bool scripted = false;
    bool preemptive = false;
    bool ambush = false;
    FormationId formation = FormationId::Normal;
    CombatOptions options{};
    u64 rng_seed = 0xB0F3'BA77'0001ULL;
    Span<const entt::entity> party_entities{};
    Span<const StrView> party_slugs{};
    Span<const Enemy> enemies{};
};

struct BattleActorSlot {
    entt::entity entity = entt::null;
    bool is_ally = true;
    u32 anim_index = 0u;
    u32 enemy_id = 0u;
    u32 slot_index = 0u;
    Vec3 world_pos{0.0f};
    bool attacking = false;
    f32 flash_timer = 0.0f;
    f32 anim_time = 0.0f;
};

struct BattleRenderFrame {
    openbof::CameraView camera{};
    std::vector<openbof::SpriteDraw> sprites{};
    std::vector<const sim::RenderImage*> sprite_images{};
};

struct BattleStatus {
    bool active = false;
    bool finished = false;
    bool victory = false;
    bool escaped = false;
    bool party_wiped = false;
    bool auto_battle = false;
    u32 round_number = 0u;
    RoundPhase phase = RoundPhase::Intro;
    RewardSummary rewards{};
};

class BattleScene {
public:
    BattleScene();

    // Stages an on-field 3D battle on `field` and emits BattleStarted on `bus`.
    void Enter(entt::registry& reg, const GameContent* content, const FieldMap* field, const BattleSetup& setup,
               sim::EventBus* bus = nullptr);

    void Exit(entt::registry& reg) noexcept;

    // Navigates the rotating 4-icon diamond command ring and shoulder tactical ring.
    RingResult HandleRingInput(entt::registry& reg, const RingInput& input, sim::EventBus* bus = nullptr);

    // Commits a command for `actor`, emits CommandCommitted, and triggers OrderTurns once all allies commit.
    bool CommitCommand(entt::registry& reg, entt::entity actor, const CommandChoice& choice,
                       sim::EventBus* bus = nullptr, const sim::RulePipelineRegistry* rules = nullptr);

    // Switches active battle formation and recomputes 3D world positions & stat bonuses.
    void SetFormation(entt::registry& reg, FormationId formation);

    // Advances animations, active spell timeline, popups, and executes scheduled turns.
    void Step(entt::registry& reg, f64 dt_sec, sim::EventBus* bus = nullptr,
              const sim::RulePipelineRegistry* rules = nullptr);

    // Produces the battle openbof::CameraView + depth-sorted world-space billboard SpriteDraws.
    [[nodiscard]] BattleRenderFrame BuildRenderFrame(const entt::registry& reg) const;

    [[nodiscard]] bool Active() const noexcept { return m_status.active; }
    [[nodiscard]] const BattleStatus& Status() const noexcept { return m_status; }
    [[nodiscard]] FormationId Formation() const noexcept { return m_formation; }
    [[nodiscard]] CommandRing& Ring() noexcept { return m_ring; }
    [[nodiscard]] const CommandRing& Ring() const noexcept { return m_ring; }
    [[nodiscard]] const TurnScheduler& Scheduler() const noexcept { return m_scheduler; }
    [[nodiscard]] const BattleDamageFxQueue& DamageFx() const noexcept { return m_damage_fx; }
    [[nodiscard]] Span<const entt::entity> Allies() const noexcept { return m_allies; }
    [[nodiscard]] Span<const entt::entity> Enemies() const noexcept { return m_enemies; }
    [[nodiscard]] Span<const BattleActorSlot> ActorSlots() const noexcept { return m_actor_slots; }
    [[nodiscard]] const MasterRoster& Masters() const noexcept { return m_masters; }
    [[nodiscard]] MasterRoster& Masters() noexcept { return m_masters; }
    [[nodiscard]] const DragonSystem& Dragons() const noexcept { return m_dragons; }
    [[nodiscard]] const SpellTimelineTable& Spells() const noexcept { return m_spells; }
    [[nodiscard]] const BossAi& BossBrain() const noexcept { return m_boss_ai; }
    [[nodiscard]] const CharacterGrowth& Growth() const noexcept { return m_growth; }
    [[nodiscard]] CombatResolver& Resolver() noexcept { return m_resolver; }

private:
    [[nodiscard]] f32 SampleTerrainHeight(f32 x, f32 z) const noexcept;
    void LayoutFormationPositions() noexcept;
    void SpawnEnemyEntities(entt::registry& reg, Span<const Enemy> enemies);
    void ExecuteNextTurn(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules);
    void QueueEnemyCommands(const entt::registry& reg);
    void EvaluateOutcome(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules);
    void AdvanceRoundEnd(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules);
    void UpdateVisualTimers(f32 dt_sec) noexcept;
    void ApplySpellCameraCue(const SpellFrameCue& cue) noexcept;
    [[nodiscard]] bool AllAlliesCommitted(const entt::registry& reg) const noexcept;
    [[nodiscard]] bool AnyAlive(const entt::registry& reg, Span<const entt::entity> team) const noexcept;
    [[nodiscard]] u64 TextureIdForSlot(const BattleActorSlot& slot) const noexcept;
    [[nodiscard]] BattleActorSlot* FindActorSlot(entt::entity e) noexcept;

    MasterRoster m_masters{};
    CharacterGrowth m_growth{};
    DragonSystem m_dragons{};
    SpellTimelineTable m_spells{};
    BossAi m_boss_ai{};
    CombatResolver m_resolver{};
    CommandRing m_ring{};
    TurnScheduler m_scheduler{};
    BattleDamageFxQueue m_damage_fx{};
    SpellPlayback m_spell_playback{};
    sim::DeterministicRng m_rng{};

    const GameContent* m_content = nullptr;
    const FieldMap* m_field = nullptr;
    BattleSetup m_setup{};
    BattleStatus m_status{};
    FormationId m_formation = FormationId::Normal;

    std::vector<entt::entity> m_allies{};
    std::vector<entt::entity> m_enemies{};
    std::vector<entt::entity> m_owned_enemies{};
    std::vector<Enemy> m_enemy_defs{};
    std::vector<StrView> m_party_slugs{};
    std::vector<BattleActorSlot> m_actor_slots{};
    std::vector<entt::entity> m_committed_allies{};
    std::vector<std::pair<entt::entity, CommandChoice>> m_committed_commands{};

    Vec3 m_camera_target{0.0f};
    f32 m_camera_yaw_rad = 0.65f;
    f32 m_camera_pitch_rad = -0.38f;
    f32 m_camera_distance = 10.5f;
    f32 m_camera_shake = 0.0f;
    u64 m_camera_cut_epoch = 1u;
    u8 m_escape_attempts = 0u;
    u32 m_boss_phase_tier = 1u;
};

} // namespace bof3
