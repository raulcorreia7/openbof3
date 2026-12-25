#include <bof3/script/actor_script_vm.hpp>

#include <array>

namespace bof3::script {
namespace {

constexpr u8 kGroupMask = 0xF0u;
constexpr u8 kLowNibbleMask = 0x0Fu;
constexpr u8 kFacingMask = 0x07u;
constexpr u8 kVarIndexMask = 0x03u;
constexpr u8 kOppositeFacingXor = 0x04u;
constexpr u16 kLabelFlag = 0x4000u;
constexpr u16 kByteMaskU16 = 0xFFu;
constexpr u32 kByteShift = 8u;
constexpr u32 kWalkFacingShift = 3u;
constexpr u32 kVarSlotShift = 2u;
constexpr f32 kHalfCell = 0.5f;
constexpr f32 kScaleStepUnit = 1.0f / 256.0f;
constexpr f32 kTintStepUnit = 1.0f / 255.0f;
constexpr u16 kDefaultCellPaletteId = 0x10u;

// Operand byte offsets & instruction lengths.
constexpr usize kArgOff3 = 3u;
constexpr usize kArgOff4 = 4u;
constexpr usize kArgOff5 = 5u;
constexpr usize kLen3 = 3u;
constexpr usize kLen4 = 4u;
constexpr usize kLen5 = 5u;
constexpr usize kLen6 = 6u;

// Group prefixes.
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

// Retail actor script opcodes (from decomp/src/engine/actor/ops/ops.h).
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

constexpr u8 kOpSoundSeMin = 0xB0u;
constexpr u8 kOpSoundSeMax = 0xB3u;
constexpr u8 kOpSoundPlayBgm = 0xB4u;
constexpr u8 kOpSoundFadeBgm = 0xB5u;
constexpr u8 kOpSoundPlaySeq = 0xB8u;
constexpr u8 kOpSoundStopSeq = 0xB9u;
constexpr u8 kOpSoundFadeSeq = 0xBAu;
constexpr u8 kOpSoundDecresc = 0xBBu;
constexpr u8 kOpSoundQueueVol = 0xBCu;
constexpr u8 kOpSoundPlayCue = 0xBDu;
constexpr u8 kOpSoundStartBgm = 0xBEu;

constexpr u8 kOpAppStartFade = 0xC0u;
constexpr u8 kOpAppAddFade = 0xC1u;
constexpr u8 kOpAppSubFade = 0xC2u;
constexpr u8 kOpAppAddScale = 0xC3u;
constexpr u8 kOpAppSubScale = 0xC4u;
constexpr u8 kOpAppSetTrans = 0xC5u;
constexpr u8 kOpAppAddTint = 0xC6u;
constexpr u8 kOpAppTurnTo = 0xC8u;
constexpr u8 kOpAppWaitMove = 0xCCu;
constexpr u8 kOpAppFreeFade = 0xCDu;
constexpr u8 kOpAppTurnParty = 0xCEu;

constexpr u8 kOpWaitSnapParty = 0xD0u;
constexpr u8 kOpWaitPartyMove = 0xD5u;
constexpr u8 kOpWaitUnlockScroll = 0xD8u;
constexpr u8 kOpWaitMessage = 0xD9u;
constexpr u8 kOpWaitWindow = 0xDAu;
constexpr u8 kOpWaitMoveCellPal = 0xDBu;
constexpr u8 kOpWaitSetCellPal = 0xDCu;
constexpr u8 kOpWaitClrCellPal = 0xDDu;
constexpr u8 kOpWaitCallArea = 0xDEu;
constexpr u8 kOpWaitBattle = 0xDFu;

constexpr u8 kOpCtrlFaceParty = 0xE0u;
constexpr u8 kOpCtrlStartSel = 0xE1u;
constexpr u8 kOpCtrlSetWait = 0xE2u;
constexpr u8 kOpCtrlReleaseRoute = 0xE4u;
constexpr u8 kOpCtrlEndScript = 0xE5u;
constexpr u8 kOpCtrlClearActor = 0xE6u;
constexpr u8 kOpCtrlToggleHide = 0xEBu;
constexpr u8 kOpCtrlToggleLock = 0xEDu;
constexpr u8 kOpCtrlMarkMoving = 0xEFu;

constexpr u8 kOpMotClearActive = 0xF0u;
constexpr u8 kOpMotSetActive = 0xF1u;
constexpr u8 kOpMotStopMoving = 0xF5u;
constexpr u8 kOpMotSetScenState = 0xF6u;
constexpr u8 kOpMotWalkTo = 0xF7u;
constexpr u8 kOpMotSetActorMode = 0xF8u;
constexpr u8 kOpMotSetCellPal = 0xFBu;
constexpr u8 kOpMotClrCellPal = 0xFCu;
constexpr u8 kOpMotHoldWait = 0xFFu;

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

[[nodiscard]] u16 ResolveJumpTarget(Span<const u8> code, u16 raw) noexcept {
    if ((raw & kLabelFlag) != 0u) {
        const auto found = ActorScriptVM::FindLabel(code, static_cast<u8>(raw & kByteMaskU16));
        if (found.has_value()) {
            return *found;
        }
    }
    return raw;
}

} // namespace

Opt<u16> ActorScriptVM::FindLabel(Span<const u8> bytecode, u8 label_id) noexcept {
    for (usize i = 0u; i + 1u < bytecode.size(); ++i) {
        if (bytecode[i] == kOpFlowSkipLabel && bytecode[i + 1u] == label_id) {
            return static_cast<u16>(i + 2u);
        }
    }
    return std::nullopt;
}

namespace {

[[nodiscard]] bool EvalFlowCondition(u8 op, u8 lhs, u8 rhs) noexcept {
    if (op == kOpFlowIfVarEq || op == kOpFlowIfVarsEq) return rhs == lhs;
    if (op == kOpFlowIfVarLt || op == kOpFlowIfVarsLt) return rhs < lhs;
    return (rhs & lhs) != 0u;
}

void ExecFlowBranch(Span<const u8> code, u8 op, usize pc, ActorScriptState& state, ActorScriptHost& host) {
    host.RecordModule(ActorScriptModule::FlowBranch);
    const u8 lhs_raw = ReadU8(code, pc + 1u);
    const u8 rhs = host.vars[ReadU8(code, pc + 2u) & kVarIndexMask];
    const bool lhs_is_var = (op == kOpFlowIfVarsEq || op == kOpFlowIfVarsLt || op == kOpFlowIfVarsMask);
    const u8 lhs = lhs_is_var ? host.vars[lhs_raw & kVarIndexMask] : lhs_raw;
    const u16 then_tgt = ResolveJumpTarget(code, ReadBeU16(code, pc + kArgOff3));
    const u16 else_tgt = ResolveJumpTarget(code, ReadBeU16(code, pc + kArgOff5));
    state.pc = EvalFlowCondition(op, lhs, rhs) ? then_tgt : else_tgt;
}

} // namespace

bool ActorScriptVM::ExecFlow(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                             ActorStepOutcome& out) {
    const usize pc = state.pc;
    switch (op) {
    case kOpFlowEndZero:
        state.ended = true;
        out.ended = true;
        return false;
    case kOpFlowJump:
        host.RecordModule(ActorScriptModule::FlowJump);
        state.pc = ResolveJumpTarget(code, ReadBeU16(code, pc + 1u));
        return true;
    case kOpFlowLoop: {
        host.RecordModule(ActorScriptModule::FlowLoop);
        const u8 offset = ReadU8(code, pc + 1u);
        const u8 times = ReadU8(code, pc + 2u);
        if (state.loop_count == 0u) state.loop_count = times;
        if (state.loop_count > 1u) {
            --state.loop_count;
            state.pc = state.pc >= offset ? static_cast<u16>(state.pc - offset) : 0u;
        } else {
            state.loop_count = 0u;
            state.pc = static_cast<u16>(pc + kLen3);
        }
        return true;
    }
    case kOpFlowCallArea: {
        host.RecordModule(ActorScriptModule::FlowCallArea);
        const u8 idx = ReadU8(code, pc + 1u);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::CallAreaScript, .param_a = idx});
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    }
    case kOpFlowIfVarEq:
    case kOpFlowIfVarsEq:
    case kOpFlowIfVarLt:
    case kOpFlowIfVarsLt:
    case kOpFlowIfVarMask:
    case kOpFlowIfVarsMask:
        ExecFlowBranch(code, op, pc, state, host);
        return true;
    case kOpFlowSkipLabel:
        host.RecordModule(ActorScriptModule::FlowJump);
        state.pc = static_cast<u16>(pc + 2u);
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
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    case kOpFlowSetPos: {
        host.RecordModule(ActorScriptModule::FlowPosition);
        const f32 px = static_cast<f32>(ReadU8(code, pc + 1u)) + (ReadU8(code, pc + 2u) != 0u ? kHalfCell : 0.0f);
        const f32 pz =
            static_cast<f32>(ReadU8(code, pc + kArgOff3)) + (ReadU8(code, pc + kArgOff4) != 0u ? kHalfCell : 0.0f);
        state.position.x = px;
        state.position.z = pz;
        state.pc = static_cast<u16>(pc + kLen5);
        return true;
    }
    case kOpFlowRunScript:
        host.RecordModule(ActorScriptModule::FlowRunScript);
        state.active_script = ReadU8(code, pc + 1u);
        state.pc = static_cast<u16>(pc + kLen3);
        return true;
    case kOpFlowRunTalk: {
        host.RecordModule(ActorScriptModule::FlowRunScript);
        const u8 talk_id = ReadU8(code, pc + 1u);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::RunTalkScript, .param_a = talk_id});
        state.pc = static_cast<u16>(pc + kLen3);
        return true;
    }
    default:
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    }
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
        if ((state.direction & 1u) == 0u) {
            state.direction = static_cast<u8>((state.direction + 1u) & kFacingMask);
        }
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
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpStageClearActive:
        host.RecordModule(ActorScriptModule::StageScriptLock);
        state.script_active = false;
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpStageFadeWhite:
        host.RecordModule(ActorScriptModule::StageFade);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::FadeWhite});
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpStageFadeBlack:
        host.RecordModule(ActorScriptModule::StageFade);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::FadeBlack});
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpStageSetTarget:
        host.RecordModule(ActorScriptModule::StageCameraScroll);
        host.camera_target =
            Vec3{static_cast<f32>(ReadU8(code, pc + 1u)), 0.0f, static_cast<f32>(ReadU8(code, pc + 2u))};
        state.pc = static_cast<u16>(pc + kLen3);
        return true;
    case kOpStageCamScroll:
        host.RecordModule(ActorScriptModule::StageCameraScroll);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::CameraScroll, .target_pos = host.camera_target});
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpStageSetRecord:
        host.RecordModule(ActorScriptModule::StageScriptLock);
        state.active_script = ReadU8(code, pc + 1u);
        state.pc = static_cast<u16>(pc + 2u);
        out.yielded = true;
        return false;
    case kOpStageTintDark:
        host.RecordModule(ActorScriptModule::StageTint);
        state.tint = Vec3{0.5f, 0.5f, 0.5f};
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpStageTintLight:
        host.RecordModule(ActorScriptModule::StageTint);
        state.tint = Vec3{1.0f, 1.0f, 1.0f};
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpStageStartXa:
        host.RecordModule(ActorScriptModule::StageXaAudio);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::StartXa, .param_a = ReadBeU16(code, pc + 1u)});
        state.pc = static_cast<u16>(pc + kLen3);
        return true;
    case kOpStageSoundStub:
        host.RecordModule(ActorScriptModule::StageXaAudio);
        state.pc = static_cast<u16>(pc + kLen3);
        return true;
    case kOpStageWaitXa:
        host.RecordModule(ActorScriptModule::StageXaAudio);
        if (!host.xa_idle) {
            out.yielded = true;
            return false;
        }
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpStageSpawnAt:
        host.RecordModule(ActorScriptModule::SpawnHelper);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::SpawnHelper,
                                   .param_a = ReadU8(code, pc + 1u),
                                   .target_pos = state.position});
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    default:
        state.pc = static_cast<u16>(pc + 1u);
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
        state.pc = static_cast<u16>(pc + 1u);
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
    state.pc = static_cast<u16>(pc + kLen3);
    return true;
}

bool ActorScriptVM::ExecVar(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                            ActorStepOutcome& out) {
    host.RecordModule(ActorScriptModule::VarOps);
    const usize pc = state.pc;
    const u8 sub_op = op & kVarIndexMask;
    const u8 var_idx = static_cast<u8>((op >> kVarSlotShift) & kVarIndexMask);
    const u8 imm = ReadU8(code, pc + 1u);
    switch (sub_op) {
    case 0u:
        host.vars[var_idx] = imm;
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    case 1u:
        if (host.vars[var_idx] != imm) {
            out.yielded = true;
            return false;
        }
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    case 2u:
        host.vars[var_idx] = static_cast<u8>(host.vars[var_idx] + 1u);
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    default:
        out.yielded = true;
        return false;
    }
}

bool ActorScriptVM::ExecSound(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host) {
    const usize pc = state.pc;
    if (op >= kOpSoundSeMin && op <= kOpSoundSeMax) {
        host.RecordModule(ActorScriptModule::SoundSe);
        const u32 page = static_cast<u32>(op - kOpSoundSeMin) << kByteShift;
        const u32 se_id = page | ReadU8(code, pc + 1u);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::PlaySe, .param_a = se_id});
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    }
    host.RecordModule(ActorScriptModule::SoundBgmSeq);
    switch (op) {
    case kOpSoundPlayBgm:
    case kOpSoundStartBgm:
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::PlayBgm, .param_a = ReadU8(code, pc + 1u)});
        state.pc = static_cast<u16>(pc + 2u);
        break;
    case kOpSoundFadeBgm:
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::FadeOutBgm, .param_a = ReadU8(code, pc + 1u)});
        state.pc = static_cast<u16>(pc + 2u);
        break;
    case kOpSoundPlaySeq:
    case kOpSoundQueueVol:
    case kOpSoundPlayCue:
        state.pc = static_cast<u16>(pc + kLen4);
        break;
    case kOpSoundStopSeq:
        state.pc = static_cast<u16>(pc + kLen3);
        break;
    case kOpSoundFadeSeq:
    case kOpSoundDecresc:
        state.pc = static_cast<u16>(pc + kLen5);
        break;
    default:
        state.pc = static_cast<u16>(pc + 1u);
        break;
    }
    return true;
}

bool ActorScriptVM::ExecAppearance(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                                   ActorStepOutcome& out) {
    const usize pc = state.pc;
    switch (op) {
    case kOpAppStartFade: {
        host.RecordModule(ActorScriptModule::AppearancePalette);
        if (host.prim_emitter != nullptr) {
            state.palette_fade_slot = host.prim_emitter->AllocPaletteFade(
                state.actor_id, ReadU8(code, pc + 1u), ReadU8(code, pc + 2u), ReadU8(code, pc + kArgOff3), 1u);
        }
        state.pc = static_cast<u16>(pc + kLen5);
        return true;
    }
    case kOpAppAddFade:
    case kOpAppSubFade:
    case kOpAppAddTint: {
        host.RecordModule(ActorScriptModule::AppearancePalette);
        const f32 sign = op == kOpAppSubFade ? -1.0f : 1.0f;
        state.tint.x += sign * static_cast<f32>(ReadU8(code, pc + 1u)) * kTintStepUnit;
        state.tint.y += sign * static_cast<f32>(ReadU8(code, pc + 2u)) * kTintStepUnit;
        state.tint.z += sign * static_cast<f32>(ReadU8(code, pc + kArgOff3)) * kTintStepUnit;
        state.pc = static_cast<u16>(pc + kLen4);
        return true;
    }
    case kOpAppAddScale:
    case kOpAppSubScale: {
        host.RecordModule(ActorScriptModule::AppearanceScaleTurn);
        const f32 sign = op == kOpAppSubScale ? -1.0f : 1.0f;
        const f32 sx = static_cast<f32>(ReadBeU16(code, pc + 2u)) * kScaleStepUnit;
        const f32 sy = static_cast<f32>(ReadBeU16(code, pc + kArgOff4)) * kScaleStepUnit;
        state.scale.x += sign * sx;
        state.scale.y += sign * sy;
        state.pc = static_cast<u16>(pc + kLen6);
        return true;
    }
    case kOpAppSetTrans:
        host.RecordModule(ActorScriptModule::AppearancePalette);
        state.transparency_flags = ReadU8(code, pc + 1u);
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    case kOpAppTurnTo: {
        host.RecordModule(ActorScriptModule::AppearanceScaleTurn);
        const u8 target = ReadU8(code, pc + 1u) & kFacingMask;
        const i8 delta = static_cast<i8>(ReadU8(code, pc + 2u));
        if (state.direction != target) {
            state.direction = static_cast<u8>((static_cast<i32>(state.direction) + delta) & kFacingMask);
            out.yielded = true;
            return false;
        }
        state.pc = static_cast<u16>(pc + kLen3);
        return true;
    }
    case kOpAppWaitMove:
        host.RecordModule(ActorScriptModule::AppearanceScaleTurn);
        if (state.moving) {
            out.yielded = true;
            return false;
        }
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpAppFreeFade:
        host.RecordModule(ActorScriptModule::AppearancePalette);
        if (host.prim_emitter != nullptr && state.palette_fade_slot != overlays::PsxPrimEmitter::kInvalidFadeSlot) {
            host.prim_emitter->FreePaletteFade(state.palette_fade_slot);
            state.palette_fade_slot = overlays::PsxPrimEmitter::kInvalidFadeSlot;
        }
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpAppTurnParty:
        host.RecordModule(ActorScriptModule::AppearanceScaleTurn);
        state.direction = static_cast<u8>((host.leader_facing ^ kOppositeFacingXor) & kFacingMask);
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    default:
        host.RecordModule(ActorScriptModule::AppearanceScaleTurn);
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    }
}

bool ActorScriptVM::ExecWait(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                             ActorStepOutcome& out) {
    const usize pc = state.pc;
    switch (op) {
    case kOpWaitSnapParty:
        host.RecordModule(ActorScriptModule::WaitSync);
        host.party_position = host.camera_target;
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpWaitPartyMove:
        host.RecordModule(ActorScriptModule::WaitSync);
        if (host.party_slot_moving) {
            out.yielded = true;
            return false;
        }
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpWaitUnlockScroll:
        host.RecordModule(ActorScriptModule::WaitSync);
        host.scroll_locked = false;
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpWaitMessage:
        host.RecordModule(ActorScriptModule::WaitSync);
        if (host.message_busy) {
            out.yielded = true;
            return false;
        }
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpWaitWindow:
        host.RecordModule(ActorScriptModule::WaitSync);
        if (host.window_busy) {
            out.yielded = true;
            return false;
        }
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpWaitMoveCellPal:
    case kOpWaitSetCellPal: {
        host.RecordModule(ActorScriptModule::WaitCellPalette);
        if (op == kOpWaitMoveCellPal) {
            state.position += state.velocity;
        }
        const u16 cx = static_cast<u16>(state.position.x >= 0.0f ? state.position.x : 0.0f);
        const u16 cy = static_cast<u16>(state.position.z >= 0.0f ? state.position.z : 0.0f);
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->CellSetPalette(cx, cy, kDefaultCellPaletteId);
        }
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::SetCellPalette, .param_a = cx, .param_b = cy});
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    }
    case kOpWaitClrCellPal: {
        host.RecordModule(ActorScriptModule::WaitCellPalette);
        const u16 cx = static_cast<u16>(state.position.x >= 0.0f ? state.position.x : 0.0f);
        const u16 cy = static_cast<u16>(state.position.z >= 0.0f ? state.position.z : 0.0f);
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->CellClearPalette(cx, cy);
        }
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::ClearCellPalette, .param_a = cx, .param_b = cy});
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    }
    case kOpWaitCallArea:
        host.RecordModule(ActorScriptModule::WaitSync);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::CallAreaScript, .param_a = ReadU8(code, pc + 1u)});
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    case kOpWaitBattle:
        host.RecordModule(ActorScriptModule::WaitSync);
        if (host.battle_busy) {
            out.yielded = true;
            return false;
        }
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    default:
        host.RecordModule(ActorScriptModule::WaitSync);
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    }
}

bool ActorScriptVM::ExecControl(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                                ActorStepOutcome& out) {
    host.RecordModule(ActorScriptModule::ControlActor);
    const usize pc = state.pc;
    switch (op) {
    case kOpCtrlFaceParty:
        state.direction = static_cast<u8>((host.leader_facing ^ kOppositeFacingXor) & kFacingMask);
        state.wait_ticks = ReadU8(code, pc + 1u);
        state.moving = true;
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    case kOpCtrlStartSel:
        state.active_script = ReadU8(code, pc + 1u);
        state.wait_ticks = ReadU8(code, pc + 2u);
        state.pc = static_cast<u16>(pc + kLen3);
        return true;
    case kOpCtrlSetWait:
        state.wait_ticks = ReadBeU16(code, pc + 1u);
        state.pc = static_cast<u16>(pc + kLen3);
        out.yielded = true;
        return false;
    case kOpCtrlReleaseRoute:
        state.route_locked = false;
        state.wait_ticks = 0u;
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpCtrlEndScript:
    case kOpCtrlClearActor:
        state.ended = true;
        state.moving = false;
        out.ended = true;
        return false;
    case kOpCtrlToggleHide:
        state.hidden = !state.hidden;
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpCtrlToggleLock:
        state.route_locked = !state.route_locked;
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpCtrlMarkMoving:
        state.moving = true;
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    default:
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    }
}

bool ActorScriptVM::ExecMotion(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                               ActorStepOutcome& out) {
    host.RecordModule(ActorScriptModule::MotionRoute);
    const usize pc = state.pc;
    switch (op) {
    case kOpMotClearActive:
        state.script_active = false;
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpMotSetActive:
        state.script_active = true;
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpMotStopMoving:
        state.moving = false;
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    case kOpMotSetScenState:
        state.scenario_state = ReadU8(code, pc + 1u);
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    case kOpMotWalkTo: {
        state.position.x = static_cast<f32>(ReadU8(code, pc + 1u));
        state.position.z = static_cast<f32>(ReadU8(code, pc + 2u));
        state.wait_ticks = ReadU8(code, pc + kArgOff3);
        state.moving = true;
        state.pc = static_cast<u16>(pc + kLen4);
        out.yielded = true;
        return false;
    }
    case kOpMotSetActorMode:
        state.actor_mode = ReadU8(code, pc + 1u);
        state.pc = static_cast<u16>(pc + 2u);
        return true;
    case kOpMotSetCellPal: {
        const u16 cx = static_cast<u16>(state.position.x >= 0.0f ? state.position.x : 0.0f);
        const u16 cy = static_cast<u16>(state.position.z >= 0.0f ? state.position.z : 0.0f);
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->CellSetPalette(cx, cy, kDefaultCellPaletteId);
        }
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::SetCellPalette, .param_a = cx, .param_b = cy});
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    }
    case kOpMotClrCellPal: {
        const u16 cx = static_cast<u16>(state.position.x >= 0.0f ? state.position.x : 0.0f);
        const u16 cy = static_cast<u16>(state.position.z >= 0.0f ? state.position.z : 0.0f);
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->CellClearPalette(cx, cy);
        }
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::ClearCellPalette, .param_a = cx, .param_b = cy});
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    }
    case kOpMotHoldWait:
        out.yielded = true;
        return false;
    default:
        state.pc = static_cast<u16>(pc + 1u);
        return true;
    }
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

    while (state.pc < bytecode.size() && out.ops_executed < kMaxOpsPerTick) {
        const u8 op = bytecode[state.pc];
        const u8 group = op & kGroupMask;
        ++out.ops_executed;
        bool cont = false;
        if (group == kGrpFlow) {
            cont = ExecFlow(bytecode, op, state, host, out);
        } else if (group >= kGrpWalkMin && group <= kGrpRouteWait) {
            cont = ExecWalkAndWait(op, state, host, out);
        } else if (group == kGrpFace) {
            cont = ExecFace(op, state, host);
        } else if (group == kGrpStage) {
            cont = ExecStage(bytecode, op, state, host, out);
        } else if (group == kGrpSpawn) {
            cont = ExecSpawn(bytecode, op, state, host, out);
        } else if (group == kGrpVar) {
            cont = ExecVar(bytecode, op, state, host, out);
        } else if (group == kGrpSound) {
            cont = ExecSound(bytecode, op, state, host);
        } else if (group == kGrpAppearance) {
            cont = ExecAppearance(bytecode, op, state, host, out);
        } else if (group == kGrpWait) {
            cont = ExecWait(bytecode, op, state, host, out);
        } else if (group == kGrpControl) {
            cont = ExecControl(bytecode, op, state, host, out);
        } else if (group == kGrpMotion) {
            cont = ExecMotion(bytecode, op, state, host, out);
        } else {
            ++state.pc;
            cont = true;
        }
        if (!cont) {
            break;
        }
    }

    if (state.pc >= bytecode.size()) {
        state.ended = true;
        out.ended = true;
    }
    return out;
}

} // namespace bof3::script
