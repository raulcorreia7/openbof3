#pragma once

// Pure headless C++23 Typed SlotMap Actor Pool, Declarative Field Event Batch,
// Area Setup Stream VM, and Actor Bytecode Script VM matching bof3-decomp
// (Classic1to1 30-actor ceiling vs uncapped UnlockedModern > 30 actors).
// Zero GPU, audio device, filesystem, or bof3-decomp headers.

#include <bof3/sim/field/field_camera.hpp>
#include <bof3/sim/field/field_map.hpp>
#include <bof3/sim/party/party_state.hpp>
#include <bof3/sim/world/world_navigation.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <functional>
#include <vector>

namespace bof3::sim_field {

struct FieldActorTag {};
using ActorHandle = ::core::memory::SlotHandle<FieldActorTag>;

inline constexpr u8 kActorFlagInUse = 1u << 0u;
inline constexpr u8 kActorFlagSkipPalette = 1u << 1u;
inline constexpr u8 kActorFlagSelectionEffect = 1u << 3u;
inline constexpr u8 kActorFlagStepMove = 1u << 4u;
inline constexpr u8 kActorFlagSemiTransparent = 1u << 5u;
inline constexpr u8 kActorFlagHidden = 1u << 6u;
inline constexpr u8 kActorFlagOffscreen = 1u << 7u;

inline constexpr u8 kActorOptHiddenOnSpawn = 1u << 0u;
inline constexpr u8 kActorOptKeepFacing = 1u << 1u;
inline constexpr u8 kActorOptNoScriptStart = 1u << 2u;
inline constexpr u8 kActorOptRouteLocked = 1u << 3u;
inline constexpr u8 kActorOptWaitStream = 1u << 5u;
inline constexpr u8 kActorOptRouteStep = 1u << 6u;
inline constexpr u8 kActorOptNoTarget = 1u << 7u;

inline constexpr u8 kInteractionPending = 1u << 0u;
inline constexpr u8 kInteractionFadeWhite = 1u << 1u;
inline constexpr u8 kInteractionFadeBlack = 1u << 2u;
inline constexpr u8 kInteractionMoving = 1u << 3u;
inline constexpr u8 kInteractionScriptRequest = 1u << 4u;
inline constexpr u8 kInteractionScriptPending = 1u << 5u;
inline constexpr u8 kInteractionScriptRunning = 1u << 6u;
inline constexpr u8 kInteractionCursorMoving = 1u << 7u;

inline constexpr u8 kActorActionNone = 0x7Fu;
inline constexpr u8 kActorNoFacing = 0xFFu;
inline constexpr u16 kGameFlagScrollLock = 1u << 3u;
inline constexpr u16 kGameFlagMenuLock = 1u << 6u;
inline constexpr u16 kGameFlagScriptActive = 1u << 8u;

enum class AudioCueKind : u8 {
    PlaySe = 0u,
    PlayBgm,
    StartBgm,
    FadeOutBgm,
    PlaySequence,
    StopSequence,
    FadeInSequence,
    Decrescendo,
    QueueSeVolume,
    PlayDistanceCue,
    StartXa,
};

struct AudioCue {
    AudioCueKind kind = AudioCueKind::PlaySe;
    u16 cue_id = 0u;
    u8 arg0 = 0u;
    u8 arg1 = 0u;
    u8 arg2 = 0u;
    u8 arg3 = 0u;

    [[nodiscard]] bool operator==(const AudioCue&) const noexcept = default;
};

enum class CameraCueKind : u8 {
    ScrollToLeader = 0u,
    PanAngle,
    PanZoom,
    Shake,
    UnlockScroll,
    SnapPartyToScroll,
    FadeWhite,
    FadeBlack,
};

struct CameraCue {
    CameraCueKind kind = CameraCueKind::ScrollToLeader;
    CameraAngle3 target_angle{};
    i16 target_offset_z = 0;
    u8 frames = 0u;
    i16 amplitude = 0;

    [[nodiscard]] bool operator==(const CameraCue&) const noexcept = default;
};

struct TransitionRequest {
    u16 target_area_id = 0u;
    i32 dest_x_fixed = 0;
    i32 dest_y_fixed = 0;
    u8 dest_facing = 0u;
    u8 entry_style = 0u;
    bool is_world_map = false;
    bool advance_chapter = false;
    u8 bgm_id = 0xFFu;

    [[nodiscard]] bool operator==(const TransitionRequest&) const noexcept = default;
};

struct BattleTrigger {
    u32 encounter_id = 0u;
    u32 formation_id = 0u;
    u16 battlefield_area_id = 0u;
    bool is_boss = false;
    bool is_scripted = false;
    bool can_escape = true;
    u8 bgm_id = 0xFFu;

    [[nodiscard]] bool operator==(const BattleTrigger&) const noexcept = default;
};

struct DialogueTrigger {
    u16 message_id = 0u;
    u32 actor_slot = 0u;
    u8 facing = 0u;
    Str dialogue_key{};

    [[nodiscard]] bool operator==(const DialogueTrigger&) const noexcept = default;
};

struct FieldEventBatch {
    std::vector<TransitionRequest> transitions{};
    std::vector<BattleTrigger> battles{};
    std::vector<DialogueTrigger> dialogues{};
    std::vector<AudioCue> audio_cues{};
    std::vector<CameraCue> camera_cues{};

    void Clear() noexcept {
        transitions.clear();
        battles.clear();
        dialogues.clear();
        audio_cues.clear();
        camera_cues.clear();
    }

    void Append(const FieldEventBatch& other);
    [[nodiscard]] bool Empty() const noexcept {
        return transitions.empty() && battles.empty() && dialogues.empty() && audio_cues.empty() && camera_cues.empty();
    }
};

// The setup row owns the immutable program. Movement and animation phase belong to the live actor.
struct FieldRoutePlayback {
    u32 setup_index = 0u;
    u32 pose_ticks = 0u;
    [[nodiscard]] bool operator==(const FieldRoutePlayback&) const noexcept = default;
};

struct FieldActorRecord {
    u32 slot_index = 0u;
    u16 scene_record_id = 0u;
    u8 record_type = 0u;
    u8 flags = kActorFlagInUse;
    u8 option_flags = 0u;
    u8 mode = 0u;
    u8 step = 0u;
    u8 direction = 0u;
    u8 target_direction = 0u;
    u8 timer = 0u;
    u8 counter = 0u;
    u8 move_mode = 3u;
    u8 param = 0u;
    i32 x_fixed = 0;
    i32 y_fixed = 0;
    i32 z_fixed = 0;
    i32 vel_x = 0;
    i32 vel_y = 0;
    i32 vel_z = 0;
    i32 gravity = 0;
    i32 scale_x = kCoordOne;
    i32 scale_y = kCoordOne;
    u8 scale_flag = 0u;
    i16 angle_x = 0;
    i16 angle_y = 0;
    i16 angle_z = 0;
    u8 mirror = 0u;
    u8 rotation = 0u;
    i8 tint_r = 0;
    i8 tint_g = 0;
    i8 tint_b = 0;
    u8 tint_flags = 2u;
    u8 voice_flags = 0u;
    u8 interaction_flags = 0u;
    u8 wait_timer = 0u;
    u8 script_steps = 0u;
    u8 script_count = 0u;
    u8 script_index = 0u;
    u8 callback_index = 0xFFu;
    u8 action_index = kActorActionNone;
    u16 message_id = 0u;
    u16 script_cursor = 0u;
    u16 anim_script_id = 0u;
    u16 anim_pc = 0u;
    Opt<FieldRoutePlayback> route{};
    i16 half_width = 0;
    i16 half_height = 0;
    i32 walk_dest_x = 0;
    i32 walk_dest_y = 0;
    std::array<i32, 2u> args{};
    std::array<u8, 4u> vars{};
    bool is_party_actor = false;
    u32 character_id = 0u;

    [[nodiscard]] constexpr i16 PosZInt() const noexcept { return static_cast<i16>(z_fixed >> kCoordShift); }
    void SetPosZInt(i16 z) noexcept { z_fixed = static_cast<i32>(z) * kCoordOne; }
    [[nodiscard]] constexpr bool InUse() const noexcept { return (flags & kActorFlagInUse) != 0u; }
    [[nodiscard]] constexpr bool IsHidden() const noexcept { return (flags & kActorFlagHidden) != 0u; }
};

// Typed generational SlotMap actor pool enforcing Classic1to1 (30) vs UnlockedModern (uncapped).
class ActorPool {
public:
    explicit ActorPool(FieldLimits limits = FieldLimits::UnlockedModern()) noexcept : m_limits(limits) {}

    void SetLimits(FieldLimits limits) noexcept { m_limits = limits; }
    [[nodiscard]] const FieldLimits& Limits() const noexcept { return m_limits; }

    void Clear() noexcept;
    [[nodiscard]] bool CanSpawn() const noexcept;
    [[nodiscard]] Opt<ActorHandle> Spawn(FieldActorRecord record);
    bool Despawn(ActorHandle handle) noexcept;

    [[nodiscard]] FieldActorRecord* Find(ActorHandle handle) noexcept { return m_actors.Find(handle); }
    [[nodiscard]] const FieldActorRecord* Find(ActorHandle handle) const noexcept { return m_actors.Find(handle); }
    [[nodiscard]] FieldActorRecord* FindBySlot(u32 slot_index) noexcept;
    [[nodiscard]] const FieldActorRecord* FindBySlot(u32 slot_index) const noexcept;
    [[nodiscard]] Opt<ActorHandle> HandleForSlot(u32 slot_index) const noexcept;

    [[nodiscard]] usize ActiveCount() const noexcept { return m_actors.Size(); }
    [[nodiscard]] Span<const FieldActorRecord> Values() const noexcept { return m_actors.Values(); }

    // Exact Actor_IsInRange / Actor_FindInRange parity over live SlotMap actors.
    [[nodiscard]] static bool IsActorInRange(const FieldActorRecord& rec, i32 pos_x, i32 pos_y, i16 z,
                                             i32 reach) noexcept;
    [[nodiscard]] Opt<u32> FindActorSlotInRange(i32 pos_x, i32 pos_y, i16 z, i32 reach,
                                                Opt<u32> exclude_slot = {}) const noexcept;

private:
    FieldLimits m_limits = FieldLimits::UnlockedModern();
    ::core::memory::SlotMap<FieldActorRecord, FieldActorTag> m_actors{};
    std::vector<ActorHandle> m_slot_handles{};
};

struct ScriptRuntimeContext {
    FieldMapGrid* map = nullptr;
    ActorPool* actors = nullptr;
    FieldCamera* camera = nullptr;
    sim_world::WorldFlagStore* flags = nullptr;
    const sim_party::PartySimulationState* party = nullptr;
    u16 area_id = 0u;
    u8 cell_type = 0u;
    u8 scenario_id = 0u;
    u8 scenario_step = 0u;
    u8 scenario_flags = 0u;
    u8 script_scenario_id = 0u;
    u8 leader_character_id = 0u;
    u8 leader_facing = 0u;
    i32 leader_x_fixed = 0;
    i32 leader_y_fixed = 0;
    u16 game_flags = 0u;
    bool message_busy = false;
    bool window_effect_busy = false;
    bool battle_busy = false;
    bool xa_idle = true;
    std::function<void(u8 area_script_index)> on_area_script{};
    FieldEventBatch* events = nullptr;
};

struct AreaSetupResult {
    u32 actors_spawned = 0u;
    u32 actors_dropped_by_cap = 0u;
    u32 branches_evaluated = 0u;
    u32 blocker_cells_marked = 0u;
    u8 final_script_scenario_id = 0u;
};

// Exact retail setup-record opcode byte lengths matching s_ScriptOpcodeLengths[16].
inline constexpr std::array<u8, 16u> kSetupRecordLengths{{
    0x11u,
    0x10u,
    0x13u,
    0x12u,
    0x11u,
    0x12u,
    0x10u,
    0x11u,
    0x0Cu,
    0x0Du,
    0x0Eu,
    0x0Eu,
    0x02u,
    0x04u,
    0x07u,
    0x00u,
}};

class AreaSetupVm {
public:
    // Evaluates any of the 17 retail SCRIPT_TEST_* predicates against ScriptRuntimeContext.
    [[nodiscard]] static bool EvaluateTest(u8 test_id, u8 arg, const ScriptRuntimeContext& ctx) noexcept;

    // Executes an area setup stream (0x00..0xFF) spawning actors into ctx.actors.
    [[nodiscard]] static AreaSetupResult ExecuteStream(Span<const u8> stream, ScriptRuntimeContext& ctx);
};

class ActorScriptVm {
public:
    // Exact Script_ReadValue parity (SCRIPT_TEST_SCENE_RECORD..SCRIPT_TEST_VITAL_ITEM).
    [[nodiscard]] static i32 ReadValue(u8 value_id, const FieldActorRecord& actor,
                                       const ScriptRuntimeContext& ctx) noexcept;

    // Exact Script_FindLabel parity over the 256-entry retail opcode length table.
    [[nodiscard]] static u16 FindLabel(u16 cursor, u8 wanted_id, Span<const u8> bytecode) noexcept;

    // Exact Script_Run + Script_OpsUpdateFlow + all opcode families parity for one tick.
    // Returns the resulting facing (or kActorNoFacing).
    [[nodiscard]] static u8 Step(FieldActorRecord& actor, Span<const u8> bytecode, ScriptRuntimeContext& ctx);

    // A compact walk consumes one opcode, then continues for the specified number of half cells.
    [[nodiscard]] static bool IsRouteWalk(u8 opcode) noexcept;
    static void AdvanceRoute(FieldActorRecord& actor, Span<const u8> program, ScriptRuntimeContext& ctx);

    // Exact retail opcode byte length table matching s_ActorScriptLengths[256].
    [[nodiscard]] static u8 OpcodeLength(u8 opcode) noexcept;
};

} // namespace bof3::sim_field
