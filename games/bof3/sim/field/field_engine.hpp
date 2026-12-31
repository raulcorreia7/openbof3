#pragma once

// Authoritative pure headless C++23 Field Engine integrating FieldMapGrid,
// FieldCamera, SlotMap ActorPool, AreaSetupVm, ActorScriptVm, and
// ScenarioSequencer with bof3::data::PrototypeCatalog, bof3::sim_party,
// bof3::sim_world, bof3::sim_rules, and optional LuauHost overrides.
// Exposes typed FieldAction (Query() const -> ActionValidation, Execute() -> FieldDelta)
// and declarative event outputs (TransitionRequest, BattleTrigger, DialogueTrigger,
// AudioCue, CameraCue). Zero GPU, audio device, filesystem, or bof3-decomp headers.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/field/actor_vm.hpp>
#include <bof3/sim/field/field_camera.hpp>
#include <bof3/sim/field/field_map.hpp>
#include <bof3/sim/field/scenario_sequencer.hpp>
#include <bof3/sim/party/party_actions.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <bof3/sim/world/phase_stack.hpp>
#include <bof3/sim/world/world_navigation.hpp>
#include <bof3/systems/field/party_gather.hpp>
#include <bof3/systems/party/personal_actions.hpp>

#include <variant>
#include <vector>

namespace bof3::sim_field {

inline constexpr u8 kWalkSpeedNormal = 3u;
inline constexpr u8 kWalkSpeedDash = 4u;
inline constexpr u8 kWalkSpeedCatchup = 5u;
inline constexpr i32 kHardLandingThreshold = -128;

enum class MemberMotionMode : u8 {
    Idle = 0u,
    Walking,
    Jumping,
    Climbing,
    PersonalAction,
    Gathering,
    Falling,
};

enum class JumpSubStep : u8 {
    Start = 0u,
    Launch,
    Travel,
    Fall,
    Land,
};

enum class ClimbOp : u8 {
    Mount = 0u,
    ClimbUp,
    ClimbDown,
    JumpOff,
    Dismount,
};

struct FieldPartyMember {
    u32 slot = 0u;
    u32 character_id = 0u;
    i32 x_fixed = 0;
    i32 y_fixed = 0;
    i32 z_fixed = 0;
    i32 vel_x = 0;
    i32 vel_y = 0;
    i32 vel_z = 0;
    i32 gravity = 0;
    u8 facing = static_cast<u8>(Facing::Down);
    u8 speed_index = kWalkSpeedNormal;
    u8 timer = 0u;
    MemberMotionMode motion_mode = MemberMotionMode::Idle;
    JumpSubStep jump_step = JumpSubStep::Start;
    bool hard_landing = false;
    bool wide_footprint = false;
    bool height_offset_enabled = false;
    bool hidden = false;
    bool offscreen = false;
    u8 poison_counter = 0u;
    u8 confusion_countdown = 0u;

    [[nodiscard]] constexpr i16 PosZInt() const noexcept { return static_cast<i16>(z_fixed >> kCoordShift); }
    void SetPosZInt(i16 z) noexcept {
        z_fixed = static_cast<i32>(static_cast<u32>(static_cast<u16>(z)) << kCoordShift);
    }
    [[nodiscard]] constexpr i32 CellX() const noexcept { return x_fixed >> kCoordShift; }
    [[nodiscard]] constexpr i32 CellY() const noexcept { return y_fixed >> kCoordShift; }
};

struct WalkVelocityPlan {
    u8 timer = 0u;
    u8 final_speed_index = kWalkSpeedNormal;
    i32 vel_x = 0;
    i32 vel_y = 0;
    i32 vel_z = 0;
    i32 dest_x_fixed = 0;
    i32 dest_y_fixed = 0;
    i16 dest_z = 0;
    bool slowed_by_slope = false;
};

struct FieldEngineServices {
    const data::PrototypeCatalog* catalog = nullptr;
    sim_party::PartySimulationState* party = nullptr;
    sim_world::WorldNavigator* world = nullptr;
    sim_world::PhaseStack* phases = nullptr;
    const sim_rules::RuleEngine* rules = nullptr;
    sim::LuauHost* luau = nullptr;
};

class FieldEngine {
public:
    explicit FieldEngine(FieldLimits limits = FieldLimits::UnlockedModern(), FieldEngineServices services = {});

    void BindServices(FieldEngineServices services) noexcept;
    void SetLimits(FieldLimits limits) noexcept;
    [[nodiscard]] const FieldLimits& Limits() const noexcept { return m_limits; }

    [[nodiscard]] FieldMapGrid& Map() noexcept { return m_map; }
    [[nodiscard]] const FieldMapGrid& Map() const noexcept { return m_map; }
    [[nodiscard]] FieldCamera& Camera() noexcept { return m_camera; }
    [[nodiscard]] const FieldCamera& Camera() const noexcept { return m_camera; }
    [[nodiscard]] ActorPool& Actors() noexcept { return m_actors; }
    [[nodiscard]] const ActorPool& Actors() const noexcept { return m_actors; }
    [[nodiscard]] ScenarioSequencer& Sequencer() noexcept { return m_sequencer; }
    [[nodiscard]] const ScenarioSequencer& Sequencer() const noexcept { return m_sequencer; }
    [[nodiscard]] sim_world::WorldFlagStore& Flags() noexcept;
    [[nodiscard]] const sim_world::WorldFlagStore& Flags() const noexcept;
    [[nodiscard]] const FieldEngineServices& Services() const noexcept { return m_services; }

    [[nodiscard]] std::vector<FieldPartyMember>& PartyMembers() noexcept { return m_party_members; }
    [[nodiscard]] Span<const FieldPartyMember> PartyMembers() const noexcept { return m_party_members; }
    [[nodiscard]] FieldPartyMember* Leader() noexcept {
        return m_party_members.empty() ? nullptr : &m_party_members[0u];
    }
    [[nodiscard]] const FieldPartyMember* Leader() const noexcept {
        return m_party_members.empty() ? nullptr : &m_party_members[0u];
    }

    [[nodiscard]] u16 CurrentAreaId() const noexcept { return m_area_id; }
    [[nodiscard]] u16 GameFlags() const noexcept { return m_game_flags; }
    void SetGameFlags(u16 flags) noexcept { m_game_flags = flags; }
    [[nodiscard]] const PartyGather& GatherState() const noexcept { return m_gather; }

    void SetAreaTriggers(std::vector<AreaStepTrigger> triggers) { m_area_triggers = std::move(triggers); }
    [[nodiscard]] Span<const AreaStepTrigger> AreaTriggers() const noexcept { return m_area_triggers; }

    // Loads an area, applies any pending chapter advance, runs setup stream, and positions party + camera.
    [[nodiscard]] AreaSetupResult LoadArea(u16 area_id, FieldMapGrid map, i32 spawn_x_fixed, i32 spawn_y_fixed,
                                           u8 spawn_facing, Span<const u8> setup_stream = {});

    // Pure velocity & slope speed-step calculation matching Area_SetWalkVelocity + Area_CheckWalkStepHeight.
    [[nodiscard]] WalkVelocityPlan ComputeWalkVelocity(const FieldPartyMember& member, u8 facing, u8 speed_index,
                                                       bool double_duration = false) const noexcept;

    // Exact follower catchup speed + trail step matching Area_UpdateFollowerFollow.
    [[nodiscard]] bool StepFollowerFollow(usize follower_index);

    // Exact PartyGather progression matching Game_GatherStepFollow / Game_GatherDropMember.
    [[nodiscard]] PartyGather::Plan StepGather(PartyGather::Mode mode_override = PartyGather::Mode::Follow);

    // Exact jump state machine matching Party_JumpStart/Launch/Travel/Fall/Land.
    [[nodiscard]] bool StepJump(usize member_index, FieldEventBatch& out_events);

    // Exact ladder climb operations matching Area_ClimbUp/Down/JumpOff.
    [[nodiscard]] bool StepLadderClimb(usize member_index, ClimbOp op, FieldEventBatch& out_events);

    // Evaluates floor hazards, poison/confusion ticks, and equipment HP regen on step completion.
    void EvaluateFloorAndStatusStep(usize member_index, FieldEventBatch& out_events);

    // Evaluates personal field actions (Ryu slash/forage, Garr block push, Teepo/Peco kick, Momo cannon).
    [[nodiscard]] bool ExecutePersonalAction(CharacterForm form, u32 roll_value, FieldEventBatch& out_events,
                                             i64& out_zenny_delta, u32& out_item_id);

    // Forage/chest pickup matching Area_SearchGive.
    [[nodiscard]] bool TryCollectPickup(i32 cell_x, i32 cell_y, FieldEventBatch& out_events, i64& out_zenny_delta,
                                        u32& out_item_id);

    // Portal trigger resolution matching Area_RequestLinkAtCell + optional Luau portal override.
    [[nodiscard]] Opt<TransitionRequest> TryResolvePortal(i32 cell_x, i32 cell_y);

    // Builds a ScriptRuntimeContext pointing to this engine's live state.
    [[nodiscard]] ScriptRuntimeContext MakeScriptContext(FieldEventBatch* events = nullptr) noexcept;

private:
    void SyncPartyMembersFromState(i32 spawn_x_fixed, i32 spawn_y_fixed, u8 spawn_facing);

    FieldLimits m_limits = FieldLimits::UnlockedModern();
    FieldEngineServices m_services{};
    FieldMapGrid m_map{};
    FieldCamera m_camera{};
    ActorPool m_actors{};
    ScenarioSequencer m_sequencer{};
    sim_world::WorldFlagStore m_local_flags{};
    std::vector<FieldPartyMember> m_party_members{};
    std::vector<AreaStepTrigger> m_area_triggers{};
    PartyGather m_gather{};
    u16 m_area_id = 0u;
    u16 m_game_flags = 0u;
    u16 m_walk_flags = 0u;
};

enum class FieldRejectReason : u8 {
    None = 0u,
    MissingEngine,
    NoPartyLeader,
    ScriptLocked,
    BlockedByTerrain,
    BlockedByHeight,
    BlockedByActor,
    ActorCapReached,
    InvalidActor,
    NoPortalAtCell,
    NoPickupOrTarget,
    InvalidPartySlot,
    TriggerCancelled,
    AlreadyCollected,
};

struct ActionValidation {
    bool allowed = false;
    FieldRejectReason reason = FieldRejectReason::None;
    i32 projected_x_fixed = 0;
    i32 projected_y_fixed = 0;
    i16 projected_z = 0;
    u16 projected_area_id = 0u;
    Str detail{};
};

struct FieldDelta {
    bool executed = false;
    FieldRejectReason reject_reason = FieldRejectReason::None;
    i32 new_x_fixed = 0;
    i32 new_y_fixed = 0;
    i16 new_z = 0;
    u8 new_facing = 0u;
    u8 scenario_id_after = 0u;
    i64 zenny_delta = 0;
    u32 acquired_item_id = 0u;
    Opt<ActorHandle> spawned_actor{};
    u32 setup_actors_spawned = 0u;
    FieldEventBatch events{};
};

struct WalkFieldPayload {
    u8 facing = static_cast<u8>(Facing::Down);
    bool dash = false;
    bool advance_full_step = true;
};

struct JumpFieldPayload {
    u8 facing = static_cast<u8>(Facing::Right);
    u32 max_ticks = 64u;
};

struct ClimbFieldPayload {
    ClimbOp op = ClimbOp::ClimbUp;
};

struct PersonalFieldPayload {
    CharacterForm form = CharacterForm::RyuChild;
    u32 roll_value = 0u;
};

struct InteractFieldPayload {
    bool search_cell = true;
};

struct SwitchLeaderFieldPayload {
    usize target_slot = 1u;
};

struct PortalFieldPayload {
    i32 cell_x = 0;
    i32 cell_y = 0;
};

struct SpawnActorFieldPayload {
    FieldActorRecord actor{};
};

struct DespawnActorFieldPayload {
    ActorHandle handle{};
};

struct RunSetupFieldPayload {
    Span<const u8> stream{};
};

struct StepActorScriptFieldPayload {
    ActorHandle handle{};
    Span<const u8> bytecode{};
    u32 ticks = 1u;
};

struct AdvanceScenarioFieldPayload {
    u16 area_id = 0u;
    u16 cell_x = 0u;
    u16 cell_y = 0u;
    bool apply_chapter_advance = false;
};

struct CameraFieldPayload {
    CameraCue cue{};
};

using FieldActionPayload =
    std::variant<WalkFieldPayload, JumpFieldPayload, ClimbFieldPayload, PersonalFieldPayload, InteractFieldPayload,
                 SwitchLeaderFieldPayload, PortalFieldPayload, SpawnActorFieldPayload, DespawnActorFieldPayload,
                 RunSetupFieldPayload, StepActorScriptFieldPayload, AdvanceScenarioFieldPayload, CameraFieldPayload>;

// Typed FieldAction: read-only Query() const -> ActionValidation, guarded Execute() -> FieldDelta.
class FieldAction {
public:
    FieldAction(FieldEngine* engine, FieldActionPayload payload) noexcept
        : m_engine(engine), m_payload(std::move(payload)) {}

    [[nodiscard]] ActionValidation Query() const;
    [[nodiscard]] FieldDelta Execute();
    [[nodiscard]] const FieldActionPayload& Payload() const noexcept { return m_payload; }

private:
    FieldEngine* m_engine = nullptr;
    FieldActionPayload m_payload{};
};

} // namespace bof3::sim_field
