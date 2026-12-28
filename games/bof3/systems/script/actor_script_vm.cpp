#include <bof3/systems/script/actor_script_vm.hpp>

#include <array>
#include <cstring>

namespace bof3::script {
namespace {

inline void AdvancePc(ActorScriptState& st, usize base, usize delta) noexcept {
    st.pc = static_cast<u16>(base + delta);
}

constexpr u8 kGroupMask = 0xF0u;
constexpr u8 kLowNibbleMask = 0x0Fu;
constexpr u8 kFacingMask = 0x07u;
constexpr u8 kVarIndexMask = 0x03u;
constexpr u16 kLabelFlag = 0x4000u;
constexpr u16 kByteMaskU16 = 0xFFu;
constexpr u32 kByteShift = 8u;
constexpr u32 kWalkFacingShift = 3u;
constexpr f32 kHalfCell = 0.5f;

constexpr usize kArgOff3 = 3u;
constexpr usize kArgOff4 = 4u;
constexpr usize kArgOff5 = 5u;
constexpr usize kLen3 = 3u;
constexpr usize kLen5 = 5u;

constexpr u8 kGrpFlow = 0x00u;
constexpr u8 kGrpWalkMin = 0x10u;
constexpr u8 kGrpWalkMax = 0x4Fu;
constexpr u8 kGrpRouteWait = 0x50u;
constexpr u8 kGrpFace = 0x60u;
constexpr u8 kGrpStage = 0x80u;
constexpr u8 kGrpSpawn = 0x90u;
constexpr u8 kGrpVar = 0xA0u;
constexpr u8 kGrpSound = 0xB0u;
constexpr u8 kGrpAppearance = 0xC0u;
constexpr u8 kGrpWait = 0xD0u;
constexpr u8 kGrpControl = 0xE0u;
constexpr u8 kGrpMotion = 0xF0u;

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

[[nodiscard]] u8 ReadU8(Span<const u8> code, usize pos) noexcept {
    return pos < code.size() ? code[pos] : 0u;
}

[[nodiscard]] u16 ReadBeU16(Span<const u8> code, usize pos) noexcept {
    return static_cast<u16>((static_cast<u16>(ReadU8(code, pos)) << kByteShift) | ReadU8(code, pos + 1u));
}

constexpr usize kLabelTableSize = 256u;
constexpr usize kMaxIndexedBytecodeSize = 65535u;
constexpr usize kLen4 = 4u;
constexpr usize kLen6 = 6u;
constexpr usize kLen7 = 7u;

constexpr u8 kOpSoundB0 = 0xB0u;
constexpr u8 kOpSoundB5 = 0xB5u;
constexpr u8 kOpSoundB8 = 0xB8u;
constexpr u8 kOpSoundB9 = 0xB9u;
constexpr u8 kOpSoundBA = 0xBAu;
constexpr u8 kOpSoundBB = 0xBBu;
constexpr u8 kOpSoundBC = 0xBCu;
constexpr u8 kOpSoundBD = 0xBDu;
constexpr u8 kOpSoundBE = 0xBEu;

constexpr u8 kOpAppC0 = 0xC0u;
constexpr u8 kOpAppC1 = 0xC1u;
constexpr u8 kOpAppC2 = 0xC2u;
constexpr u8 kOpAppC3 = 0xC3u;
constexpr u8 kOpAppC4 = 0xC4u;
constexpr u8 kOpAppC6 = 0xC6u;
constexpr u8 kOpAppC8 = 0xC8u;
constexpr u8 kOpAppCC = 0xCCu;
constexpr u8 kOpAppCD = 0xCDu;
constexpr u8 kOpAppCE = 0xCEu;

constexpr u8 kOpWaitDE = 0xDEu;
constexpr u8 kOpCtrlE0 = 0xE0u;
constexpr u8 kOpCtrlE1 = 0xE1u;
constexpr u8 kOpCtrlE2 = 0xE2u;
constexpr u8 kOpMotionF6 = 0xF6u;
constexpr u8 kOpMotionF7 = 0xF7u;
constexpr u8 kOpMotionF8 = 0xF8u;

[[nodiscard]] usize FlowOrStageLength(u8 op) noexcept {
    if ((op & kGroupMask) == kGrpFlow) {
        if (op == kOpFlowJump || op == kOpFlowLoop || op == kOpFlowRunScript || op == kOpFlowRunTalk) return kLen3;
        if (op == kOpFlowCallArea || op == kOpFlowSkipLabel || op == kOpFlowShowBattlers) return 2u;
        if (op >= kOpFlowIfVarEq && op <= kOpFlowIfVarsMask) return kLen7;
        if (op == kOpFlowSetPos) return kLen5;
        return 1u;
    }
    if (op == kOpStageSetRecord || op == kOpStageSpawnAt) return 2u;
    if (op == kOpStageSetTarget || op == kOpStageStartXa || op == kOpStageSoundStub) return kLen3;
    return 1u;
}

[[nodiscard]] usize SoundOrAppLength(u8 op) noexcept {
    if ((op & kGroupMask) == kGrpSound) {
        if ((op >= kOpSoundB0 && op <= kOpSoundB5) || op == kOpSoundBE) return 2u;
        if (op == kOpSoundB9) return kLen3;
        if (op == kOpSoundB8 || op == kOpSoundBC || op == kOpSoundBD) return kLen4;
        if (op == kOpSoundBA || op == kOpSoundBB) return kLen5;
        return 1u;
    }
    if (op == kOpAppC0) return kLen5;
    if (op == kOpAppC1 || op == kOpAppC2 || op == kOpAppC6) return kLen4;
    if (op == kOpAppC3 || op == kOpAppC4) return kLen6;
    if (op == kOpAppC8) return kLen3;
    if (op == kOpAppCC || op == kOpAppCD || op == kOpAppCE) return 1u;
    return 2u;
}

[[nodiscard]] usize InstructionLength(u8 op) noexcept {
    const u8 group = op & kGroupMask;
    if (group == kGrpFlow || group == kGrpStage) return FlowOrStageLength(op);
    if (group == kGrpSpawn) return op == kOpSpawnWaitAlive ? 1u : kLen3;
    if (group == kGrpVar) return (op & kVarIndexMask) <= 1u ? 2u : 1u;
    if (group == kGrpSound || group == kGrpAppearance) return SoundOrAppLength(op);
    if (group == kGrpWait) return op == kOpWaitDE ? 2u : 1u;
    if (group == kGrpControl) {
        if (op == kOpCtrlE0) return 2u;
        if (op == kOpCtrlE1 || op == kOpCtrlE2) return kLen3;
        return 1u;
    }
    if (group == kGrpMotion) {
        if (op == kOpMotionF6 || op == kOpMotionF8) return 2u;
        if (op == kOpMotionF7) return kLen4;
        return 1u;
    }
    return 1u;
}

struct LabelTable {
    std::array<u16, kLabelTableSize> offsets; // Filled lazily on first label jump.
    bool built = false;
    bool usable = false;

    void EnsureBuilt(Span<const u8> code) noexcept {
        if (built) return;
        built = true;
        if (code.size() < 2u || code.size() > kMaxIndexedBytecodeSize) return;
        usable = true;
        offsets.fill(0u);
        usize pc = 0u;
        while (pc < code.size()) {
            const u8 op = code[pc];
            if (op == kOpFlowSkipLabel) {
                if (pc + 1u < code.size()) {
                    const u8 lbl = code[pc + 1u];
                    if (offsets[lbl] == 0u) {
                        offsets[lbl] = static_cast<u16>(pc + 2u);
                    }
                }
                pc += 2u;
                continue;
            }
            pc += InstructionLength(op);
        }
    }

    [[nodiscard]] Opt<u16> Lookup(Span<const u8> code, u8 label_id) noexcept {
        EnsureBuilt(code);
        if (!usable) return ActorScriptVM::FindLabel(code, label_id);
        const u16 off = offsets[label_id];
        return off != 0u ? Opt<u16>{off} : std::nullopt;
    }
};

[[nodiscard]] u16 ResolveJumpTarget(Span<const u8> code, u16 raw, LabelTable& labels) noexcept {
    if ((raw & kLabelFlag) != 0u) {
        const auto found = labels.Lookup(code, static_cast<u8>(raw & kByteMaskU16));
        if (found.has_value()) return *found;
    }
    return raw;
}

[[nodiscard]] bool EvalFlowCondition(u8 op, u8 lhs, u8 rhs) noexcept {
    if (op == kOpFlowIfVarEq || op == kOpFlowIfVarsEq) return rhs == lhs;
    if (op == kOpFlowIfVarLt || op == kOpFlowIfVarsLt) return rhs < lhs;
    return (rhs & lhs) != 0u;
}

void ExecFlowBranch(Span<const u8> code, u8 op, usize pc, ActorScriptState& state, ActorScriptHost& host,
                    LabelTable& labels) {
    host.RecordModule(ActorScriptModule::FlowBranch);
    const u8 lhs_raw = ReadU8(code, pc + 1u);
    const u8 rhs = host.vars[ReadU8(code, pc + 2u) & kVarIndexMask];
    const bool lhs_is_var = (op == kOpFlowIfVarsEq || op == kOpFlowIfVarsLt || op == kOpFlowIfVarsMask);
    const u8 lhs = lhs_is_var ? host.vars[lhs_raw & kVarIndexMask] : lhs_raw;
    const bool take_then = EvalFlowCondition(op, lhs, rhs);
    const u16 raw_tgt = ReadBeU16(code, pc + (take_then ? kArgOff3 : kArgOff5));
    state.pc = ResolveJumpTarget(code, raw_tgt, labels);
}

void ExecFlowLoop(Span<const u8> code, usize pc, ActorScriptState& state, ActorScriptHost& host) {
    host.RecordModule(ActorScriptModule::FlowLoop);
    const u8 offset = ReadU8(code, pc + 1u);
    const u8 times = ReadU8(code, pc + 2u);
    if (state.loop_count == 0u) state.loop_count = times;
    if (state.loop_count > 1u) {
        --state.loop_count;
        state.pc = state.pc >= offset ? static_cast<u16>(state.pc - offset) : 0u;
    } else {
        state.loop_count = 0u;
        AdvancePc(state, pc, kLen3);
    }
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
        state.ended = true;
        out.ended = true;
        return false;
    case kOpFlowShowBattlers:
        host.RecordModule(ActorScriptModule::FlowRunScript);
        state.show_battlers = ReadU8(code, pc + 1u) != 0u;
        AdvancePc(state, pc, 2u);
        return true;
    case kOpFlowSetPos:
        ExecFlowSetPos(code, pc, state, host);
        return true;
    case kOpFlowRunScript:
        host.RecordModule(ActorScriptModule::FlowRunScript);
        state.active_script = ReadU8(code, pc + 1u);
        AdvancePc(state, pc, kLen3);
        return true;
    case kOpFlowRunTalk:
        host.RecordModule(ActorScriptModule::FlowRunScript);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::RunTalkScript, .param_a = ReadU8(code, pc + 1u)});
        AdvancePc(state, pc, kLen3);
        return true;
    default:
        AdvancePc(state, pc, 1u);
        return true;
    }
}

bool ExecFlowWithLabels(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                        ActorStepOutcome& out, LabelTable& labels) {
    const usize pc = state.pc;
    switch (op) {
    case kOpFlowEndZero:
        state.ended = true;
        out.ended = true;
        return false;
    case kOpFlowJump:
        host.RecordModule(ActorScriptModule::FlowJump);
        state.pc = ResolveJumpTarget(code, ReadBeU16(code, pc + 1u), labels);
        return true;
    case kOpFlowLoop:
        ExecFlowLoop(code, pc, state, host);
        return true;
    case kOpFlowCallArea:
        host.RecordModule(ActorScriptModule::FlowCallArea);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::CallAreaScript, .param_a = ReadU8(code, pc + 1u)});
        AdvancePc(state, pc, 2u);
        return true;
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

} // namespace

bool ActorScriptVM::DispatchHighGroup(Span<const u8> bytecode, u8 group, u8 op, ActorScriptState& state,
                                      ActorScriptHost& host, ActorStepOutcome& out) {
    switch (group) {
    case kGrpSound:
        return ExecSound(bytecode, op, state, host);
    case kGrpAppearance:
        return ExecAppearance(bytecode, op, state, host, out);
    case kGrpWait:
        return ExecWait(bytecode, op, state, host, out);
    case kGrpControl:
        return ExecControl(bytecode, op, state, host, out);
    case kGrpMotion:
        return ExecMotion(bytecode, op, state, host, out);
    default:
        ++state.pc;
        return true;
    }
}

bool ActorScriptVM::DispatchOp(Span<const u8> bytecode, u8 op, ActorScriptState& state, ActorScriptHost& host,
                               ActorStepOutcome& out) {
    const u8 group = op & kGroupMask;
    if (group == kGrpFlow) return ExecFlow(bytecode, op, state, host, out);
    if (group >= kGrpWalkMin && group <= kGrpRouteWait) return ExecWalkAndWait(op, state, host, out);
    if (group == kGrpFace) return ExecFace(op, state, host);
    if (group == kGrpStage) return ExecStage(bytecode, op, state, host, out);
    if (group == kGrpSpawn) return ExecSpawn(bytecode, op, state, host, out);
    if (group == kGrpVar) return ExecVar(bytecode, op, state, host, out);
    return DispatchHighGroup(bytecode, group, op, state, host, out);
}

Opt<u16> ActorScriptVM::FindLabel(Span<const u8> bytecode, u8 label_id) noexcept {
    if (bytecode.size() < 2u) return std::nullopt;
    usize pc = 0u;
    while (pc < bytecode.size()) {
        const u8 op = bytecode[pc];
        if (op == kOpFlowSkipLabel) {
            if (pc + 1u < bytecode.size() && bytecode[pc + 1u] == label_id) {
                return static_cast<u16>(pc + 2u);
            }
            pc += 2u;
            continue;
        }
        pc += InstructionLength(op);
    }
    return std::nullopt;
}

bool ActorScriptVM::ExecFlow(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                             ActorStepOutcome& out) {
    LabelTable labels{};
    return ExecFlowWithLabels(code, op, state, host, out, labels);
}

bool ActorScriptVM::ExecWalkAndWait(u8 op, ActorScriptState& state, ActorScriptHost& host, ActorStepOutcome& out) {
    if (op >= kGrpWalkMin && op <= kGrpWalkMax) {
        host.RecordModule(ActorScriptModule::WalkStep);
        const u8 facing = static_cast<u8>(((op - kGrpWalkMin) >> kWalkFacingShift) & kFacingMask);
        const u8 steps = static_cast<u8>((op & kFacingMask) + 1u);
        state.direction = facing;
        const Vec2 delta = kFacingStepVec[facing];
        state.position.x += delta.x * static_cast<f32>(steps);
        state.position.z += delta.y * static_cast<f32>(steps);
        state.moving = true;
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
    if (op <= kOpFaceBaseMax) {
        host.RecordModule(ActorScriptModule::FaceSelect);
        state.active_script = static_cast<u8>(kFaceBases[op - kGrpFace] + (state.direction & kFacingMask));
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
        host.RecordModule(ActorScriptModule::StageFade);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::FadeWhite});
        AdvancePc(state, pc, 1u);
        return true;
    case kOpStageFadeBlack:
        host.RecordModule(ActorScriptModule::StageFade);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::FadeBlack});
        AdvancePc(state, pc, 1u);
        return true;
    case kOpStageSetTarget:
        host.RecordModule(ActorScriptModule::StageCameraScroll);
        host.camera_target =
            Vec3{static_cast<f32>(ReadU8(code, pc + 1u)), 0.0f, static_cast<f32>(ReadU8(code, pc + 2u))};
        AdvancePc(state, pc, kLen3);
        return true;
    case kOpStageCamScroll:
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
        state.tint = Vec3{0.5f, 0.5f, 0.5f};
        AdvancePc(state, pc, 1u);
        return true;
    case kOpStageTintLight:
        host.RecordModule(ActorScriptModule::StageTint);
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

ActorStepOutcome ActorScriptVM::Step(Span<const u8> bytecode, ActorScriptState& state, ActorScriptHost& host) {
    ActorStepOutcome out{};
    if (state.ended || bytecode.empty()) {
        out.ended = state.ended;
        return out;
    }
    if (state.wait_ticks > 0u) {
        --state.wait_ticks;
        out.yielded = true;
        return out;
    }

    LabelTable labels{};
    while (state.pc < bytecode.size() && out.ops_executed < kMaxOpsPerTick) {
        const u8 op = bytecode[state.pc];
        ++out.ops_executed;
        if (host.hooks.on_opcode != nullptr) {
            const ActorHookDecision decision =
                host.hooks.on_opcode(host.hooks.userdata, bytecode, op, state, host, out);
            if (decision == ActorHookDecision::Yield) {
                out.yielded = true;
                break;
            }
            if (decision == ActorHookDecision::Handled) {
                if (state.ended) {
                    out.ended = true;
                    break;
                }
                continue;
            }
        }
        const bool cont = ((op & kGroupMask) == kGrpFlow) ? ExecFlowWithLabels(bytecode, op, state, host, out, labels)
                                                          : DispatchOp(bytecode, op, state, host, out);
        if (!cont) break;
    }

    if (state.pc >= bytecode.size()) {
        state.ended = true;
        out.ended = true;
    }
    return out;
}

} // namespace bof3::script
