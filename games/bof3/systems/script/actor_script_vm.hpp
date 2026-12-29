#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <vector>

namespace bof3::script {

using ::core::i32;
using ::core::Opt;
using ::core::Span;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
using ::core::Vec3;
inline constexpr usize kActorScriptVarCount = 4u;
inline constexpr usize kActorScriptModuleCount = 25u; // RW-20 25-module actor script VM
inline constexpr u8 kActorScriptNoFacing = 0xFFu;

// Semantic module identifiers covering all 25 RW-20 retail actor script modules.
enum class ActorScriptModule : u8 {
    FlowJump = 0,
    FlowLoop = 1,
    FlowBranch = 2,
    FlowCallArea = 3,
    FlowPosition = 4,
    FlowRunScript = 5,
    WalkStep = 6,
    RouteWait = 7,
    FaceSelect = 8,
    FaceAxis = 9,
    StageScriptLock = 10,
    StageFade = 11,
    StageCameraScroll = 12,
    StageTint = 13,
    StageXaAudio = 14,
    SpawnHelper = 15,
    VarOps = 16,
    SoundSe = 17,
    SoundBgmSeq = 18,
    AppearancePalette = 19,
    AppearanceScaleTurn = 20,
    WaitSync = 21,
    WaitCellPalette = 22,
    ControlActor = 23,
    MotionRoute = 24,
};

struct ActorScriptState {
    static constexpr u16 kMaxTurnSteps = 8u;
    static constexpr u16 kMaxVarWaitTicks = 256u;

    u64 actor_id = 0u;
    u16 pc = 0u;
    u16 loop_count = 0u;
    u16 wait_ticks = 0u;
    u16 turn_steps = 0u;
    u16 var_wait_ticks = 0u;
    u8 route_wait = 0u;
    u8 direction = 5u;
    u8 active_script = 0u;
    u8 actor_mode = 0u;
    u8 scenario_state = 0u;
    i32 palette_fade_slot = story::PsxPrimEmitter::kInvalidFadeSlot;
    Vec3 position{0.0f};
    Vec3 velocity{0.0f};
    Vec2 scale{1.0f, 1.0f};
    Vec3 tint{1.0f, 1.0f, 1.0f};
    u8 transparency_flags = 0u;
    bool hidden = false;
    bool moving = false;
    bool route_locked = false;
    bool script_active = false;
    bool ended = false;
    bool show_battlers = true;
};

struct ActorScriptEvent {
    enum class Kind : u8 {
        None = 0,
        PlaySe,
        PlayBgm,
        FadeOutBgm,
        StartXa,
        FadeWhite,
        FadeBlack,
        CameraScroll,
        SpawnHelper,
        CallAreaScript,
        SetCellPalette,
        ClearCellPalette,
        WarpArea,
        RunTalkScript,
        SnapParty,
        MoveParty,
        ShowBattlers,
        OpenSaveBrowser,
        StartBattle,
        GrantGene,
        SetFlag,
    };

    Kind kind = Kind::None;
    u32 param_a = 0u;
    u32 param_b = 0u;
    Vec3 target_pos{0.0f};
};

struct ActorScriptHost;
struct ActorStepOutcome;

enum class ActorHookDecision : u8 {
    Continue = 0, // Proceed with built-in opcode dispatch or event recording.
    Handled = 1,  // Hook handled the opcode or event; skip default handling.
    Yield = 2,    // Hook handled the opcode and yields the VM for this tick.
};

struct ActorScriptHooks {
    void* userdata = nullptr;
    // Invoked before built-in dispatch for each opcode at state.pc.
    ActorHookDecision (*on_opcode)(void* userdata, Span<const u8> bytecode, u8 op, ActorScriptState& state,
                                   ActorScriptHost& host, ActorStepOutcome& out) = nullptr;
    // Invoked when an ActorScriptEvent is emitted; returning Handled suppresses appending to host.events.
    ActorHookDecision (*on_event)(void* userdata, const ActorScriptEvent& ev, ActorScriptHost& host) = nullptr;
};

struct ActorScriptHost {
    std::array<u8, kActorScriptVarCount> vars{};
    Vec3 camera_target{0.0f};
    Vec3 party_position{0.0f};
    u8 leader_facing = 5u;
    bool message_busy = false;
    bool window_busy = false;
    bool battle_busy = false;
    bool xa_idle = true;
    bool spawned_alive = false;
    bool party_slot_moving = false;
    bool scroll_locked = false;
    story::PsxPrimEmitter* prim_emitter = nullptr;
    ActorScriptHooks hooks{};
    std::vector<ActorScriptEvent> events{};
    std::array<u32, kActorScriptModuleCount> module_hits{};

    void Emit(ActorScriptEvent ev) {
        if (hooks.on_event != nullptr && hooks.on_event(hooks.userdata, ev, *this) == ActorHookDecision::Handled) {
            return;
        }
        events.push_back(ev);
    }
    void RecordModule(ActorScriptModule mod) noexcept { ++module_hits[static_cast<usize>(mod)]; }
};

struct ActorStepOutcome {
    u8 facing_override = kActorScriptNoFacing;
    bool yielded = false;
    bool ended = false;
    u32 ops_executed = 0u;
};

// Complete 25-module retail ActorScriptVM (RW-20) driving field entities, cameras, flags, and warps.
class ActorScriptVM {
public:
    static constexpr u32 kMaxOpsPerTick = 64u;

    [[nodiscard]] static ActorStepOutcome Step(Span<const u8> bytecode, ActorScriptState& state, ActorScriptHost& host);

    [[nodiscard]] static Opt<u16> FindLabel(Span<const u8> bytecode, u8 label_id) noexcept;

private:
    static bool DispatchOp(Span<const u8> bytecode, u8 op, ActorScriptState& state, ActorScriptHost& host,
                           ActorStepOutcome& out);
    static bool DispatchHighGroup(Span<const u8> bytecode, u8 group, u8 op, ActorScriptState& state,
                                  ActorScriptHost& host, ActorStepOutcome& out);
    static bool ExecFlow(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                         ActorStepOutcome& out);
    static bool ExecWalkAndWait(u8 op, ActorScriptState& state, ActorScriptHost& host, ActorStepOutcome& out);
    static bool ExecFace(u8 op, ActorScriptState& state, ActorScriptHost& host);
    static bool ExecStage(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                          ActorStepOutcome& out);
    static bool ExecSpawn(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                          ActorStepOutcome& out);
    static bool ExecVar(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                        ActorStepOutcome& out);
    static bool ExecSound(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host);
    static bool ExecAppearance(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                               ActorStepOutcome& out);
    static bool ExecWait(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                         ActorStepOutcome& out);
    static bool ExecControl(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                            ActorStepOutcome& out);
    static bool ExecMotion(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                           ActorStepOutcome& out);
};

} // namespace bof3::script
