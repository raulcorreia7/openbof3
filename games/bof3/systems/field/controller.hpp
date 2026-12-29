#pragma once

#include <bof3/systems/battle/encounter_pacing.hpp>
#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/field/camera.hpp>
#include <bof3/systems/field/cell_walk.hpp>
#include <bof3/systems/field/forage.hpp>
#include <bof3/systems/field/party_gather.hpp>
#include <bof3/systems/field/party_jump.hpp>
#include <bof3/systems/field/party_walk.hpp>
#include <bof3/systems/field/personal_action_entity.hpp>
#include <bof3/systems/field/rock_collision.hpp>
#include <bof3/systems/party/leader_switch.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/sim/rng_modes.hpp>

#include <array>
#include <vector>

namespace sim {
class PhysicsWorld;
} // namespace sim

namespace bof3 {
struct FieldMap;
struct Placement;
} // namespace bof3

namespace bof3::field {

using ::core::f32;
using ::core::f64;
using ::core::i32;
using ::core::Span;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
using ::core::Vec3;
inline constexpr usize kClassicFieldPartySlots = 3u;
inline constexpr usize kFieldPartyInlineCap = 8u;

struct FieldInput {
    i32 move_x = 0;      // -1, 0, +1 (digital / retail 8-way)
    i32 move_y = 0;      // -1, 0, +1 (digital / retail 8-way)
    f32 analog_x = 0.0f; // [-1, 1] continuous 360-degree analog vector X (ModernContinuous)
    f32 analog_y = 0.0f; // [-1, 1] continuous 360-degree analog vector Z (ModernContinuous)
    bool dash = false;
    bool interact = false;
    bool personal_action = false;
    bool switch_leader = false;
    bool jump = false;
    CameraInput camera{};
};

struct PartyMemberRuntime {
    CharacterForm form = CharacterForm::RyuChild;
    Vec3 position{0.0f};
    DVec3 position_precise{0.0};
    f64 heading_rad = 0.0;
    i32 height_fixed = 0;
    u8 facing = 5u;
    u32 mode = 0u;
    u32 width = 1u;
    i32 tint = 0;
    bool has_holy_mantle = false;
    bool has_charm = false;
    bool active = false;
};

struct DynamicBlocker {
    Vec2 position{0.0f};
    f32 radius = 0.4f;
    u32 placement_id = 0u;
    bool active = true;
};

struct FieldTickReport {
    WalkStep::Action walk_action = WalkStep::Action::Blocked;
    WalkStep::Entry walk_entry = WalkStep::Entry::None;
    PartyWalk::Intent leader_intent = PartyWalk::Intent::Wait;
    EncounterPacing::Route encounter_route = EncounterPacing::Route::Wait;
    bool moved = false;
    bool stepped_cell = false;
    bool pushed_rock = false;
    bool leader_switched = false;
    bool jump_active = false;
    bool gather_active = false;
    bool battle_triggered = false;
    bool swirl_completed = false;
    std::vector<PersonalActionHitResult> personal_hits{};
};

[[nodiscard]] WalkStep::Facing InputToFacing(i32 mx, i32 my) noexcept;

// Active 1:1 FieldController wiring all 9 retail gameplay rule headers (WalkStep, CellWalk, RockCollision,
// PartyWalk, PartyGather, PartyJump, leader_switch, EncounterPacing, FieldForage), physical personal-action
// entities, retail AREA_CAMERA_STEP=22 camera, battle swirl transition, and deterministic RNG.
class FieldController {
public:
    static constexpr u32 kWalkRate = 1u;
    static constexpr u32 kDashRate = 2u;
    static constexpr u32 kDefaultEncounterBase = 16u;
    static constexpr u32 kDefaultEncounterCap = 15u;
    static constexpr i32 kTileHeightScale = 128;
    static constexpr f64 kModernActorRadius = 0.25;
    static constexpr usize kFollowerTrailCapacity = 64u;
    static constexpr usize kFollowerTrailSpacing = 5u;

    explicit FieldController(u64 sim_seed = 0x19970911ULL, sim::RngMode rng_mode = sim::RngMode::Original,
                             bof3::core::PrecisionPolicy precision = bof3::core::PrecisionPolicy::Retail());

    void SetPrecisionPolicy(bof3::core::PrecisionPolicy policy) noexcept;
    [[nodiscard]] bof3::core::PrecisionPolicy Precision() const noexcept { return m_precision; }

    void LoadArea(const FieldMap& area, Vec3 spawn_pos, u8 facing = 5u);
    void LoadAreaPrecise(const FieldMap& area, DVec3 spawn_pos, u8 facing = 5u);
    void TeleportLeader(const FieldMap& area, Vec3 pos);
    void SetDynamicBlockers(Span<const DynamicBlocker> blockers);
    [[nodiscard]] Span<const DynamicBlocker> DynamicBlockers() const noexcept { return m_dynamic_blockers; }
    void SetParty(Span<const CharacterForm> forms);
    void SetEncounterZone(u32 base_steps, u32 variance_cap, bool keep_previous = false);
    void BeginGather(PartyGather::Mode mode);
    void TriggerLeaderSwitch();
    void TriggerJump();

    [[nodiscard]] FieldTickReport Tick(const FieldMap& area, const FieldInput& input,
                                       const sim::PhysicsWorld* physics = nullptr);

    // Continuous barycentric triangle height sampling over FieldMap cell quads (navmesh-ready walkmesh).
    [[nodiscard]] static f64 SampleWalkmeshHeight(const FieldMap& area, f64 x, f64 z) noexcept;
    // Elevation-aware walkmesh height sampling supporting split-layer / bridge heights[].
    [[nodiscard]] static f64 SampleWalkmeshHeight(const FieldMap& area, f64 x, f64 z, f64 actor_y) noexcept;
    [[nodiscard]] static i32 SampleCellHeightFixed(const FieldMap& area, i32 cx, i32 cz,
                                                   i32 actor_height_fixed) noexcept;

    // Evaluates retail warp trigger bounds (axis-aligned half_extent AABB with circular fallback).
    [[nodiscard]] static bool IsPointInWarpTrigger(Vec2 pos, const Placement& warp) noexcept;

    // Evaluates rock push collision using 1:1 RockCollision rules against the active FieldMap.
    [[nodiscard]] bool TryPushRock(const FieldMap& area, Vec2 rock_pos, u8 direction, i32 rock_z = 0) const noexcept;

    // Evaluates unstable cell escape / ledge check using 1:1 CellWalk rules.
    [[nodiscard]] WalkStep::Facing ResolveUnstableCellExit(const FieldMap& area, Vec2 pos, i32 actor_height,
                                                           WalkStep::Facing start_facing) const noexcept;

    [[nodiscard]] const FieldCamera& Camera() const noexcept { return m_camera; }
    [[nodiscard]] FieldCamera& Camera() noexcept { return m_camera; }
    [[nodiscard]] const BattleSwirlTransition& Swirl() const noexcept { return m_swirl; }
    [[nodiscard]] const sim::DeterministicRng& SimRng() const noexcept { return m_sim_rng; }
    [[nodiscard]] sim::DeterministicRng& SimRng() noexcept { return m_sim_rng; }
    void SetLeaderFacing(u8 facing) noexcept { m_party[0].facing = facing & 7u; }
    [[nodiscard]] const PartyMemberRuntime& Leader() const noexcept { return m_party[0]; }
    [[nodiscard]] Span<const PartyMemberRuntime> Party() const noexcept { return {m_party.data(), m_party_count}; }
    [[nodiscard]] u32 StepCount() const noexcept { return m_encounter_progress.steps; }
    [[nodiscard]] u32 EncounterThreshold() const noexcept { return m_encounter_progress.threshold; }
    [[nodiscard]] const PersonalActionManager& PersonalActions() const noexcept { return m_personal_actions; }
    [[nodiscard]] bool IsPersonalActionActive() const noexcept { return m_personal_actions.HasActive(); }

private:
    [[nodiscard]] static WalkStep::Terrain ClassifyCellTerrain(const FieldMap& area, i32 cx, i32 cz) noexcept;
    [[nodiscard]] static i32 SampleCellHeightFixed(const FieldMap& area, i32 cx, i32 cz) noexcept;
    void StepContinuousMovement(const FieldMap& area, const FieldInput& input, FieldTickReport& report,
                                const sim::PhysicsWorld* physics);
    [[nodiscard]] PartyWalk::Intent EvaluateLeaderIntent(const FieldInput& input);
    [[nodiscard]] std::vector<PersonalActionHitResult> StepPersonalAction(const FieldMap& area,
                                                                          const FieldInput& input);
    void StepRetailMovement(const FieldMap& area, const FieldInput& input, FieldTickReport& report);
    void UpdateFollowerPositions(const FieldTickReport& report);
    void StepEncounterCheck(const FieldInput& input, FieldTickReport& report);
    void StepLeaderSwitch();
    void StepJump(const FieldMap& area);
    void StepGather();
    void ResetFollowerTrail() noexcept;
    void RecordLeaderTrailSample() noexcept;

    bof3::core::PrecisionPolicy m_precision{bof3::core::QuantizationMode::RetailParity};
    sim::DeterministicRng m_sim_rng;
    WalkStep m_walk_step{};
    CellWalk m_cell_walk{};
    RockCollision m_rock_collision{};
    PartyWalk m_party_walk{};
    PartyGather m_party_gather{};
    PartyJump m_party_jump{};
    EncounterPacing m_encounter_pacing{};
    EncounterPacing::Progress m_encounter_progress{};
    FieldForage m_field_forage{};
    FieldCamera m_camera{};
    BattleSwirlTransition m_swirl{};
    PersonalActionManager m_personal_actions{};

    ::core::SmallVector<PartyMemberRuntime, kFieldPartyInlineCap> m_party{};
    std::vector<DynamicBlocker> m_dynamic_blockers{};
    std::array<DVec3, kFollowerTrailCapacity> m_leader_trail{};
    std::array<u8, kFollowerTrailCapacity> m_leader_facing_trail{};
    usize m_trail_head = 0u;
    usize m_trail_count = 0u;
    usize m_party_count = 1u;
    u32 m_walk_ticks_remaining = 0u;
    Vec2 m_walk_step_delta{0.0f};
    f64 m_continuous_step_accum = 0.0;
    bool m_jump_active = false;
    PartyJump::Phase m_jump_phase = PartyJump::Phase::Start;
    u32 m_jump_remaining = 0u;
    i32 m_jump_vz = 0;
    bool m_switch_active = false;
    party_modes::SwitchStep m_switch_step = party_modes::SwitchStep::End;
    u32 m_switch_timer = 0u;
    u32 m_encounter_base = kDefaultEncounterBase;
    u32 m_encounter_cap = kDefaultEncounterCap;
    i32 m_draw_time = 0;
};

} // namespace bof3::field
