#pragma once

// Authentic on-field 3D BOF3 battle scene: active FieldMap terrain, orbiting battle camera,
// depth-sorted 3D billboard SpriteDraws, round-based command-commit loop (NO ATB gauge!),
// interactive submenus, impact-synchronized SpellTimeline VFX cues, BossAi reactions/endings,
// and EncounterLayout placement.

#include <bof3/events.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/types.hpp>
#include <engine/core/math.hpp>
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
inline constexpr u64 kDefaultBattleRngSeed = 0xB0F3'BA77'0001ULL;
inline constexpr f32 kDefaultBattleCameraYawRad = 0.65f;
inline constexpr f32 kDefaultBattleCameraPitchRad = -0.38f;
inline constexpr f32 kDefaultBattleCameraDistance = 10.5f;

enum class BattleSubmenuKind : u8 {
    None = 0,
    Ability,
    DragonGene,
    Item,
    Formation,
    Equip,
};

struct BattleSubmenuEntry {
    u32 id = 0u;
    Str label{};
    u32 cost = 0u;
    bool enabled = true;
};

struct BattleSubmenuState {
    BattleSubmenuKind kind = BattleSubmenuKind::None;
    entt::entity actor = entt::null;
    usize cursor = 0u;
    std::vector<BattleSubmenuEntry> entries{};
    std::vector<GeneId> selected_genes{};
};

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
    u64 rng_seed = kDefaultBattleRngSeed;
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
    void AttachInventory(systems::Inventory* inventory) noexcept { m_inventory = inventory; }

    // Navigates the rotating 4-icon diamond command ring, shoulder tactical ring, and open submenus.
    RingResult HandleRingInput(entt::registry& reg, const RingInput& input, sim::EventBus* bus = nullptr);

    // Interactive submenu control (Ability, DragonGene, Item, Formation, Equip, Cancel previous ally).
    bool OpenSubmenu(const entt::registry& reg, BattleSubmenuKind kind, entt::entity actor = entt::null);
    void CloseSubmenu() noexcept;
    bool CancelPreviousCommand(entt::registry& reg, sim::EventBus* bus = nullptr) noexcept;

    // Commits a command for `actor`, emits CommandCommitted, and triggers OrderTurns once all allies commit.
    bool CommitCommand(entt::registry& reg, entt::entity actor, const CommandChoice& choice,
                       sim::EventBus* bus = nullptr, const sim::RulePipelineRegistry* rules = nullptr);

    // Switches active battle formation and recomputes 3D world positions & stat bonuses.
    void SetFormation(entt::registry& reg, FormationId formation);

    // Synchronizes a combatant's battle sprite index when transformed/reverted.
    void HandleDragonTransformed(const entt::registry& reg, const DragonTransformed& ev) noexcept;

    // Advances animations, active spell timeline (applying impact on impact tick), popups, and scheduled turns.
    void Step(entt::registry& reg, f64 dt_sec, sim::EventBus* bus = nullptr,
              const sim::RulePipelineRegistry* rules = nullptr);

    // Produces the battle openbof::CameraView + depth-sorted world-space billboard SpriteDraws.
    [[nodiscard]] BattleRenderFrame BuildRenderFrame(const entt::registry& reg) const;

    // Retail party sprite slot index matching importer/src/party_sprites.cpp.
    [[nodiscard]] static u32 PartyBattleAnimIndex(const CharacterIdentity* ident, u32 fallback_slot) noexcept;
    [[nodiscard]] static u32 TransformBattleAnimIndex(u32 form_id, u8 palette_id) noexcept;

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
    [[nodiscard]] const BattleSubmenuState& Submenu() const noexcept { return m_submenu; }
    [[nodiscard]] bool SubmenuOpen() const noexcept { return m_submenu.kind != BattleSubmenuKind::None; }
    [[nodiscard]] entt::entity ActiveCommandActor(const entt::registry& reg) const noexcept;
    [[nodiscard]] bool SpellFlashActive() const noexcept { return m_spell_flash_active; }
    [[nodiscard]] Vec4 SpellFlashColor() const noexcept { return m_spell_flash_color; }
    [[nodiscard]] const SpellVfxState& ActiveSpellVfx() const noexcept { return m_spell_playback.VfxState(); }
    std::vector<u16> DrainSpellSoundCues();
    [[nodiscard]] u16 LastSpellSoundCue() const noexcept { return m_last_spell_sound_cue; }
    [[nodiscard]] u32 BossPhaseTier() const noexcept { return m_boss_phase_tier; }
    [[nodiscard]] const BossEndingDecision& BossEnding() const noexcept { return m_boss_ending; }
    [[nodiscard]] const BossEndBattleDecision& BossEndBattle() const noexcept { return m_boss_end_battle; }
    [[nodiscard]] const MasterRoster& Masters() const noexcept { return m_masters; }
    [[nodiscard]] MasterRoster& Masters() noexcept { return m_masters; }
    [[nodiscard]] const DragonSystem& Dragons() const noexcept { return m_dragons; }
    [[nodiscard]] const SpellTimelineTable& Spells() const noexcept { return m_spells; }
    [[nodiscard]] const BossAi& BossBrain() const noexcept { return m_boss_ai; }
    [[nodiscard]] const CharacterGrowth& Growth() const noexcept { return m_growth; }
    [[nodiscard]] CombatResolver& Resolver() noexcept { return m_resolver; }

private:
    struct PendingSpellAction {
        bool active = false;
        entt::entity actor = entt::null;
        CommandChoice choice{};
        u16 hits_applied = 0u;
    };

    [[nodiscard]] f32 SampleTerrainHeight(f32 x, f32 z) const noexcept;
    void LayoutFormationPositions() noexcept;
    void SpawnEnemyEntities(entt::registry& reg, Span<const Enemy> enemies);
    void ExecuteNextTurn(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules);
    void ResolveAndApplyAction(entt::registry& reg, entt::entity actor, const CommandChoice& choice, sim::EventBus* bus,
                               const sim::RulePipelineRegistry* rules);
    void StepSpellPlayback(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules);
    void ResolvePendingSpellImpact(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules);
    void QueueEnemyCommands(const entt::registry& reg);
    void EvaluateBossPhasesAndReactions(entt::registry& reg, entt::entity attacker, bool hit_by_magic,
                                        bool hit_by_physical, sim::EventBus* bus,
                                        const sim::RulePipelineRegistry* rules);
    void EvaluateOutcome(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules);
    void AdvanceRoundEnd(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules);
    void UpdateVisualTimers(f32 dt_sec) noexcept;
    void ApplySpellCameraCue(const SpellFrameCue& cue) noexcept;
    void SyncAllAllySprites(const entt::registry& reg) noexcept;
    [[nodiscard]] std::vector<RoundCombatantInput> BuildTurnInputs(const entt::registry& reg) const;
    [[nodiscard]] RingResult HandleSubmenuInput(entt::registry& reg, const RingInput& input, sim::EventBus* bus);
    [[nodiscard]] RingResult ConfirmSubmenuEntry(entt::registry& reg, sim::EventBus* bus);
    void PopulateAbilitySubmenu(const entt::registry& reg, entt::entity actor);
    void PopulateDragonGeneSubmenu();
    void PopulateItemSubmenu();
    void PopulateFormationSubmenu();
    void PopulateEquipSubmenu(const entt::registry& reg, entt::entity actor);
    [[nodiscard]] const sim::RenderImage* SampleSlotImage(const BattleActorSlot& slot) const noexcept;
    [[nodiscard]] openbof::CameraView BuildBattleCamera() const noexcept;
    [[nodiscard]] bool AllAlliesCommitted(const entt::registry& reg) const noexcept;
    [[nodiscard]] static bool AnyAlive(const entt::registry& reg, Span<const entt::entity> team) noexcept;
    [[nodiscard]] static u64 TextureIdForSlot(const BattleActorSlot& slot) noexcept;
    [[nodiscard]] BattleActorSlot* FindActorSlot(entt::entity e) noexcept;
    [[nodiscard]] CommandChoice ResolveActorTurnChoice(const entt::registry& reg, entt::entity actor);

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
    systems::Inventory* m_inventory = nullptr;
    BattleSetup m_setup{};
    BattleStatus m_status{};
    BattleSubmenuState m_submenu{};
    PendingSpellAction m_pending_spell{};
    FormationId m_formation = FormationId::Normal;

    std::vector<entt::entity> m_allies{};
    std::vector<entt::entity> m_enemies{};
    std::vector<entt::entity> m_owned_enemies{};
    std::vector<Enemy> m_enemy_defs{};
    std::vector<StrView> m_party_slugs{};
    std::vector<BattleActorSlot> m_actor_slots{};
    std::vector<entt::entity> m_committed_allies{};
    std::vector<std::pair<entt::entity, CommandChoice>> m_committed_commands{};
    std::vector<u16> m_pending_sound_cues{};

    Vec3 m_camera_target{0.0f};
    f32 m_camera_yaw_rad = kDefaultBattleCameraYawRad;
    f32 m_camera_pitch_rad = kDefaultBattleCameraPitchRad;
    f32 m_camera_distance = kDefaultBattleCameraDistance;
    f32 m_camera_shake = 0.0f;
    u64 m_camera_cut_epoch = 1u;
    bool m_spell_flash_active = false;
    Vec4 m_spell_flash_color{1.0f, 1.0f, 1.0f, 0.0f};
    u16 m_last_spell_sound_cue = 0u;
    u8 m_escape_attempts = 0u;
    u32 m_boss_phase_tier = 1u;
    BossEndingDecision m_boss_ending{};
    BossEndBattleDecision m_boss_end_battle{};
};

} // namespace bof3
