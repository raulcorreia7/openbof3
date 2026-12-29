#include <bof3/systems/script/actor_script_vm.hpp>

#include <array>

namespace bof3::script {
namespace internal {

constexpr usize kLabelTableSize = 256u;

struct LabelTable {
    std::array<u16, kLabelTableSize> offsets{};
    bool built = false;
    bool usable = false;

    void EnsureBuilt(Span<const u8> code) noexcept;
    [[nodiscard]] Opt<u16> Lookup(Span<const u8> code, u8 label_id) noexcept;
};

} // namespace internal

namespace {

constexpr u8 kLowNibbleMask = 0x0Fu;
constexpr u8 kFacingMask = 0x07u;
constexpr u16 kLabelFlag = 0x4000u;
constexpr u16 kLabelModeMask = 0xC000u;
constexpr u16 kByteMaskU16 = 0xFFu;
constexpr u32 kByteShift = 8u;
constexpr u32 kWalkFacingShift = 3u;
constexpr f32 kHalfCell = 0.5f;

constexpr usize kArgOff3 = 3u;
constexpr usize kArgOff4 = 4u;
constexpr usize kArgOff5 = 5u;
constexpr usize kLen3 = 3u;
constexpr usize kLen5 = 5u;

constexpr u8 kGrpWalkMin = 0x10u;
constexpr u8 kGrpWalkMax = 0x4Fu;
constexpr u8 kGrpFace = 0x60u;

constexpr u8 kOpFlowEndZero = 0x00u;
constexpr u8 kOpFlowJump = 0x01u;
constexpr u8 kOpFlowLoop = 0x02u;
constexpr u8 kOpFlowCallArea = 0x03u;
constexpr u8 kOpFlowIfVarEq = 0x04u;
constexpr u8 kOpFlowIfVarsEq = 0x05u;
constexpr u8 kOpFlowIfVarLt = 0x06u;
constexpr u8 kOpFlowIfVarsLt = 0x07u;
constexpr u8 kOpFlowIfVarMask = 0x08u;
constexpr u8 kOpFlowIfVarsMask = 0x09u;
constexpr u8 kOpFlowSkipLabel = 0x0Au;
constexpr u8 kOpFlowEndRewind = 0x0Bu;
constexpr u8 kOpFlowShowBattlers = 0x0Cu;
constexpr u8 kOpFlowSetPos = 0x0Du;
constexpr u8 kOpFlowRunScript = 0x0Eu;
constexpr u8 kOpFlowRunTalk = 0x0Fu;

constexpr u8 kOpFaceBaseMax = 0x64u;
constexpr u8 kOpFaceAxis34 = 0x65u;
constexpr u8 kFaceAxisBase34 = 0x34u;
constexpr u8 kFaceAxisBase10 = 0x10u;
constexpr usize kFaceBankCount = 5u;
constexpr std::array<u8, kFaceBankCount> kFaceBases{{0x00u, 0x14u, 0x1Cu, 0x24u, 0x2Cu}};

constexpr u8 kOpStageSetActive = 0x80u;
constexpr u8 kOpStageClearActive = 0x81u;
constexpr u8 kOpStageFadeWhite = 0x82u;
constexpr u8 kOpStageFadeBlack = 0x83u;
constexpr u8 kOpStageSetTarget = 0x84u;
constexpr u8 kOpStageCamScroll = 0x85u;
constexpr u8 kOpStageSetRecord = 0x86u;
constexpr u8 kOpStageTintDark = 0x87u;
constexpr u8 kOpStageTintLight = 0x88u;
constexpr u8 kOpStageStartXa = 0x89u;
constexpr u8 kOpStageSoundStub = 0x8Au;
constexpr u8 kOpStageWaitXa = 0x8Bu;
constexpr u8 kOpStageSpawnAt = 0x8Cu;

constexpr u8 kOpSpawnAtActorFirst = 0x98u;
constexpr u8 kOpSpawnWaitAlive = 0x9Fu;
constexpr u8 kSpawnHelperTypeCount = 6u;
constexpr u8 kSelVarFirst = 3u;
constexpr u8 kSelVarLast = 6u;
constexpr u8 kSelScenarioState = 7u;
constexpr u8 kSelActiveScript = 10u;
constexpr u8 kSelConstOne = 13u;

constexpr usize kFacingCount = 8u;
constexpr std::array<Vec2, kFacingCount> kFacingStepVec{{
    {-1.0f, -1.0f},
    {0.0f, -1.0f},
    {1.0f, -1.0f},
    {1.0f, 0.0f},
    {1.0f, 1.0f},
    {0.0f, 1.0f},
    {-1.0f, 1.0f},
    {-1.0f, 0.0f},
}};

inline void AdvancePc(ActorScriptState& st, usize base, usize delta) noexcept {
    st.pc = static_cast<u16>(base + delta);
}

[[nodiscard]] u8 ReadU8(Span<const u8> code, usize pos) noexcept {
    return pos < code.size() ? code[pos] : 0u;
}

[[nodiscard]] u16 ReadBeU16(Span<const u8> code, usize pos) noexcept {
    return static_cast<u16>((static_cast<u16>(ReadU8(code, pos)) << kByteShift) | ReadU8(code, pos + 1u));
}

[[nodiscard]] u16 ResolveJumpTarget(Span<const u8> code, u16 raw, internal::LabelTable& labels) noexcept {
    if ((raw & kLabelFlag) != 0u) {
        if (const auto found = labels.Lookup(code, static_cast<u8>(raw & kByteMaskU16)); found.has_value()) {
            return *found;
        }
    }
    return raw;
}

[[nodiscard]] i32 ScriptValue(u8 selector, const ActorScriptState& state, const ActorScriptHost& host) noexcept {
    if (selector >= kSelVarFirst && selector <= kSelVarLast) return host.vars[selector - kSelVarFirst];
    if (selector == kSelScenarioState) return static_cast<i8>(state.scenario_state);
    if (selector == kSelActiveScript) return state.active_script;
    if (selector == kSelConstOne) return 1;
    // Standalone route programs also address the shared variables directly.
    return selector < kSelVarFirst ? host.vars[selector] : kByteMaskU16;
}

[[nodiscard]] bool EvalFlowCondition(u8 op, i32 lhs, i32 rhs) noexcept {
    if (op == kOpFlowIfVarEq || op == kOpFlowIfVarsEq) return rhs == lhs;
    if (op == kOpFlowIfVarLt || op == kOpFlowIfVarsLt) return rhs < lhs;
    return (rhs & lhs) != 0u;
}

void ExecFlowBranch(Span<const u8> code, u8 op, usize pc, ActorScriptState& state, ActorScriptHost& host,
                    internal::LabelTable& labels) {
    host.RecordModule(ActorScriptModule::FlowBranch);
    const u8 lhs_raw = ReadU8(code, pc + 1u);
    const i32 rhs = ScriptValue(ReadU8(code, pc + 2u), state, host);
    const bool lhs_is_var = (op == kOpFlowIfVarsEq || op == kOpFlowIfVarsLt || op == kOpFlowIfVarsMask);
    const i32 lhs = lhs_is_var ? ScriptValue(lhs_raw, state, host) : lhs_raw;
    const bool take_then = EvalFlowCondition(op, lhs, rhs);
    const u16 raw_tgt = ReadBeU16(code, pc + (take_then ? kArgOff3 : kArgOff5));
    state.pc = ResolveJumpTarget(code, raw_tgt, labels);
}

void ExecFlowLoop(Span<const u8> code, usize pc, ActorScriptState& state, ActorScriptHost& host) {
    host.RecordModule(ActorScriptModule::FlowLoop);
    if (state.loop_count == 0u) {
        if (code[pc + 2u] == 0u) {
            AdvancePc(state, pc, kLen3);
            return;
        }
        state.loop_count = code[pc + 2u];
    } else if (--state.loop_count == 0u) {
        AdvancePc(state, pc, kLen3);
        return;
    }
    const auto offset = static_cast<i8>(code[pc + 1u]);
    const i32 target = std::max(0, static_cast<i32>(pc) + offset);
    state.pc = static_cast<u16>(target);
}

void ExecFlowSetPos(Span<const u8> code, usize pc, ActorScriptState& state, ActorScriptHost& host) {
    host.RecordModule(ActorScriptModule::FlowPosition);
    const f32 px = static_cast<f32>(ReadU8(code, pc + 1u)) + (ReadU8(code, pc + 2u) != 0u ? kHalfCell : 0.0f);
    const f32 pz =
        static_cast<f32>(ReadU8(code, pc + kArgOff3)) + (ReadU8(code, pc + kArgOff4) != 0u ? kHalfCell : 0.0f);
    state.position.x = px;
    state.position.z = pz;
    AdvancePc(state, pc, kLen5);
}

bool ExecFlowExtended(Span<const u8> code, u8 op, usize pc, ActorScriptState& state, ActorScriptHost& host,
                      ActorStepOutcome& out) {
    switch (op) {
    case kOpFlowSkipLabel:
        host.RecordModule(ActorScriptModule::FlowJump);
        AdvancePc(state, pc, 2u);
        return true;
    case kOpFlowEndRewind:
        host.RecordModule(ActorScriptModule::FlowJump);
        state.pc = 0u;
        out.yielded = true;
        return false;
    case kOpFlowShowBattlers:
        host.RecordModule(ActorScriptModule::FlowRunScript);
        state.show_battlers = ReadU8(code, pc + 1u) != 0u;
        host.Emit(
            ActorScriptEvent{.kind = ActorScriptEvent::Kind::ShowBattlers, .param_a = state.show_battlers ? 1u : 0u});
        AdvancePc(state, pc, 2u);
        return true;
    case kOpFlowSetPos:
        ExecFlowSetPos(code, pc, state, host);
        return true;
    case kOpFlowRunScript:
    case kOpFlowRunTalk: {
        host.RecordModule(ActorScriptModule::FlowRunScript);
        state.route_locked = true;
        state.active_script = code[pc + 1u];
        const bool begin_at_row = (code[pc + kArgOff3] & 2u) != 0u;
        if (op == kOpFlowRunTalk) {
            host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::RunTalkScript,
                                       .param_a = state.active_script,
                                       .param_b = begin_at_row ? code[pc + kArgOff4] : 0u});
        }
        AdvancePc(state, pc, begin_at_row ? kLen5 : kArgOff4);
        out.yielded = op == kOpFlowRunTalk;
        return !out.yielded;
    }
    default:
        AdvancePc(state, pc, 1u);
        return true;
    }
}

} // namespace

namespace internal {

bool ExecFlowWithLabels(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                        ActorStepOutcome& out, LabelTable& labels) {
    const usize pc = state.pc;
    switch (op) {
    case kOpFlowEndZero:
        state.ended = true;
        out.ended = true;
        return false;
    case kOpFlowJump: {
        host.RecordModule(ActorScriptModule::FlowJump);
        const u16 offset = ReadBeU16(code, pc + 1u);
        state.pc = (offset & kLabelModeMask) == kLabelFlag ? ResolveJumpTarget(code, offset, labels)
                                                           : static_cast<u16>(pc + offset);
        return true;
    }
    case kOpFlowLoop:
        ExecFlowLoop(code, pc, state, host);
        return true;
    case kOpFlowCallArea:
        host.RecordModule(ActorScriptModule::FlowCallArea);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::CallAreaScript, .param_a = ReadU8(code, pc + 1u)});
        AdvancePc(state, pc, 2u);
        out.yielded = true;
        return false;
    case kOpFlowIfVarEq:
    case kOpFlowIfVarsEq:
    case kOpFlowIfVarLt:
    case kOpFlowIfVarsLt:
    case kOpFlowIfVarMask:
    case kOpFlowIfVarsMask:
        ExecFlowBranch(code, op, pc, state, host, labels);
        return true;
    default:
        return ExecFlowExtended(code, op, pc, state, host, out);
    }
}

} // namespace internal

bool ActorScriptVM::ExecWalkAndWait(u8 op, ActorScriptState& state, ActorScriptHost& host, ActorStepOutcome& out) {
    if (op >= kGrpWalkMin && op <= kGrpWalkMax) {
        host.RecordModule(ActorScriptModule::WalkStep);
        const u8 facing = static_cast<u8>(((op - kGrpWalkMin) >> kWalkFacingShift) & kFacingMask);
        const u8 steps = op & kFacingMask;
        state.direction = facing;
        const Vec2 delta = kFacingStepVec[facing];
        state.moving = steps != 0u;
        const u16 ticks_per_step = facing == 2u || facing == 6u ? 32u : 16u;
        state.wait_ticks = static_cast<u16>(steps * ticks_per_step);
        state.velocity = state.moving ? Vec3{delta.x, 0.0f, delta.y} / static_cast<f32>(ticks_per_step) : Vec3{0.0f};
        out.facing_override = facing;
        ++state.pc;
        out.yielded = true;
        return false;
    }
    host.RecordModule(ActorScriptModule::RouteWait);
    state.route_wait = static_cast<u8>(op & kLowNibbleMask);
    state.wait_ticks = state.route_wait;
    ++state.pc;
    out.yielded = true;
    return false;
}

bool ActorScriptVM::ExecFace(u8 op, ActorScriptState& state, ActorScriptHost& host) {
    state.route_locked = true;
    if (op <= kOpFaceBaseMax || op > kOpFaceAxis34 + 1u) {
        host.RecordModule(ActorScriptModule::FaceSelect);
        state.active_script =
            static_cast<u8>(kFaceBases[op <= kOpFaceBaseMax ? op - kGrpFace : 0] + (state.direction & kFacingMask));
    } else {
        host.RecordModule(ActorScriptModule::FaceAxis);
        if ((state.direction & 1u) == 0u) state.direction = static_cast<u8>((state.direction + 1u) & kFacingMask);
        const u8 base = op == kOpFaceAxis34 ? kFaceAxisBase34 : kFaceAxisBase10;
        state.active_script = static_cast<u8>(base + (state.direction >> 1u));
    }
    ++state.pc;
    return true;
}

bool ActorScriptVM::ExecStage(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                              ActorStepOutcome& out) {
    const usize pc = state.pc;
    switch (op) {
    case kOpStageSetActive:
        host.RecordModule(ActorScriptModule::StageScriptLock);
        state.script_active = true;
        AdvancePc(state, pc, 1u);
        return true;
    case kOpStageClearActive:
        host.RecordModule(ActorScriptModule::StageScriptLock);
        state.script_active = false;
        AdvancePc(state, pc, 1u);
        return true;
    case kOpStageFadeWhite:
    case kOpStageFadeBlack: {
        host.RecordModule(ActorScriptModule::StageFade);
        const bool white = op == kOpStageFadeWhite;
        if (auto* emitter = host.prim_emitter) {
            const i32 shade = white ? 255 : 0;
            emitter->FreePaletteFadeByOwner(state.actor_id);
            state.palette_fade_slot = emitter->AllocPaletteFade(state.actor_id, shade, shade, shade, 0u);
        }
        host.Emit({.kind = white ? ActorScriptEvent::Kind::FadeWhite : ActorScriptEvent::Kind::FadeBlack});
        AdvancePc(state, pc, 1u);
        return true;
    }
    case kOpStageSetTarget:
        host.RecordModule(ActorScriptModule::StageCameraScroll);
        host.camera_target =
            Vec3{static_cast<f32>(ReadU8(code, pc + 1u)), 0.0f, static_cast<f32>(ReadU8(code, pc + 2u))};
        AdvancePc(state, pc, kLen3);
        return true;
    case kOpStageCamScroll:
        if (host.scroll_locked) {
            out.yielded = true;
            return false;
        }
        host.RecordModule(ActorScriptModule::StageCameraScroll);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::CameraScroll, .target_pos = host.camera_target});
        AdvancePc(state, pc, 1u);
        return true;
    case kOpStageSetRecord:
        host.RecordModule(ActorScriptModule::StageScriptLock);
        state.active_script = ReadU8(code, pc + 1u);
        AdvancePc(state, pc, 2u);
        out.yielded = true;
        return false;
    case kOpStageTintDark:
        host.RecordModule(ActorScriptModule::StageTint);
        state.hidden = false;
        state.tint = Vec3{0.5f, 0.5f, 0.5f};
        AdvancePc(state, pc, 1u);
        return true;
    case kOpStageTintLight:
        host.RecordModule(ActorScriptModule::StageTint);
        state.hidden = true;
        state.tint = Vec3{1.0f, 1.0f, 1.0f};
        AdvancePc(state, pc, 1u);
        return true;
    case kOpStageStartXa:
        host.RecordModule(ActorScriptModule::StageXaAudio);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::StartXa, .param_a = ReadBeU16(code, pc + 1u)});
        AdvancePc(state, pc, kLen3);
        return true;
    case kOpStageSoundStub:
        host.RecordModule(ActorScriptModule::StageXaAudio);
        AdvancePc(state, pc, kLen3);
        return true;
    case kOpStageWaitXa:
        host.RecordModule(ActorScriptModule::StageXaAudio);
        if (!host.xa_idle) {
            out.yielded = true;
            return false;
        }
        AdvancePc(state, pc, 1u);
        return true;
    case kOpStageSpawnAt:
        host.RecordModule(ActorScriptModule::SpawnHelper);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::SpawnHelper,
                                   .param_a = ReadU8(code, pc + 1u),
                                   .target_pos = state.position});
        AdvancePc(state, pc, 2u);
        return true;
    default:
        AdvancePc(state, pc, 1u);
        return true;
    }
}

bool ActorScriptVM::ExecSpawn(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                              ActorStepOutcome& out) {
    const usize pc = state.pc;
    host.RecordModule(ActorScriptModule::SpawnHelper);
    if (op == kOpSpawnWaitAlive) {
        if (host.spawned_alive) {
            out.yielded = true;
            return false;
        }
        AdvancePc(state, pc, 1u);
        return true;
    }
    const u8 helper_type = static_cast<u8>(op & kFacingMask);
    if (helper_type >= kSpawnHelperTypeCount) {
        ++state.pc;
        return true;
    }
    const i8 dx = static_cast<i8>(ReadU8(code, pc + 1u));
    const i8 dy = static_cast<i8>(ReadU8(code, pc + 2u));
    host.Emit(ActorScriptEvent{
        .kind = ActorScriptEvent::Kind::SpawnHelper,
        .param_a = helper_type,
        .param_b = (op >= kOpSpawnAtActorFirst) ? 1u : 0u,
        .target_pos =
            Vec3{state.position.x + static_cast<f32>(dx), state.position.y, state.position.z + static_cast<f32>(dy)},
    });
    AdvancePc(state, pc, kLen3);
    return true;
}

} // namespace bof3::script
