#include <bof3/systems/script/actor_script_vm.hpp>

namespace bof3::script {
namespace {

inline void AdvancePc(ActorScriptState& st, usize base, usize delta) noexcept {
    st.pc = static_cast<u16>(base + delta);
}

constexpr u8 kFacingMask = 0x07u;
constexpr u8 kVarIndexMask = 0x03u;
constexpr u8 kOppositeFacingXor = 0x04u;
constexpr u32 kByteShift = 8u;
constexpr u32 kVarSlotShift = 2u;
constexpr f32 kScaleStepUnit = 1.0f / 256.0f;
constexpr f32 kTintStepUnit = 1.0f / 255.0f;
constexpr u16 kDefaultCellPaletteId = 0x10u;

constexpr usize kArgOff3 = 3u;
constexpr usize kArgOff4 = 4u;
constexpr usize kLen3 = 3u;
constexpr usize kLen4 = 4u;
constexpr usize kLen5 = 5u;
constexpr usize kLen6 = 6u;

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

[[nodiscard]] u8 ReadU8(Span<const u8> code, usize pos) noexcept {
    return pos < code.size() ? code[pos] : 0u;
}

[[nodiscard]] u16 ReadBeU16(Span<const u8> code, usize pos) noexcept {
    return static_cast<u16>((static_cast<u16>(ReadU8(code, pos)) << kByteShift) | ReadU8(code, pos + 1u));
}

void EmitCellPalette(ActorScriptState& state, ActorScriptHost& host, bool clear) {
    const u16 cx = static_cast<u16>(state.position.x >= 0.0f ? state.position.x : 0.0f);
    const u16 cy = static_cast<u16>(state.position.z >= 0.0f ? state.position.z : 0.0f);
    if (host.prim_emitter != nullptr) {
        if (clear) {
            host.prim_emitter->CellClearPalette(cx, cy);
        } else {
            host.prim_emitter->CellSetPalette(cx, cy, kDefaultCellPaletteId);
        }
    }
    host.Emit(ActorScriptEvent{
        .kind = clear ? ActorScriptEvent::Kind::ClearCellPalette : ActorScriptEvent::Kind::SetCellPalette,
        .param_a = cx,
        .param_b = cy,
    });
}

bool ExecAppearanceScaleOrTurn(Span<const u8> code, u8 op, usize pc, ActorScriptState& state, ActorScriptHost& host,
                               ActorStepOutcome& out) {
    host.RecordModule(ActorScriptModule::AppearanceScaleTurn);
    if (op == kOpAppAddScale || op == kOpAppSubScale) {
        const f32 sign = op == kOpAppSubScale ? -1.0f : 1.0f;
        state.scale.x += sign * static_cast<f32>(ReadBeU16(code, pc + 2u)) * kScaleStepUnit;
        state.scale.y += sign * static_cast<f32>(ReadBeU16(code, pc + kArgOff4)) * kScaleStepUnit;
        AdvancePc(state, pc, kLen6);
        return true;
    }
    if (op == kOpAppTurnTo) {
        const u8 target = ReadU8(code, pc + 1u) & kFacingMask;
        const i8 delta = static_cast<i8>(ReadU8(code, pc + 2u));
        if (state.direction != target) {
            if (delta == 0 || state.turn_steps >= ActorScriptState::kMaxTurnSteps) {
                state.direction = target;
                state.turn_steps = 0u;
                AdvancePc(state, pc, kLen3);
                return true;
            }
            ++state.turn_steps;
            state.direction = static_cast<u8>((static_cast<i32>(state.direction) + delta) & kFacingMask);
            out.yielded = true;
            return false;
        }
        state.turn_steps = 0u;
        AdvancePc(state, pc, kLen3);
        return true;
    }
    if (op == kOpAppWaitMove) {
        if (state.moving) {
            out.yielded = true;
            return false;
        }
        AdvancePc(state, pc, 1u);
        return true;
    }
    if (op == kOpAppTurnParty) {
        state.direction = static_cast<u8>((host.leader_facing ^ kOppositeFacingXor) & kFacingMask);
        AdvancePc(state, pc, 1u);
        return true;
    }
    AdvancePc(state, pc, 2u);
    return true;
}

bool WaitIfBusy(bool busy, usize pc, ActorScriptState& state, ActorStepOutcome& out) noexcept {
    if (busy) {
        out.yielded = true;
        return false;
    }
    AdvancePc(state, pc, 1u);
    return true;
}

} // namespace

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
        state.var_wait_ticks = 0u;
        AdvancePc(state, pc, 2u);
        return true;
    case 1u:
        if (host.vars[var_idx] != imm) {
            if (state.var_wait_ticks < ActorScriptState::kMaxVarWaitTicks) {
                ++state.var_wait_ticks;
                out.yielded = true;
                return false;
            }
            state.var_wait_ticks = 0u;
            AdvancePc(state, pc, 2u);
            return true;
        }
        state.var_wait_ticks = 0u;
        AdvancePc(state, pc, 2u);
        return true;
    case 2u:
        host.vars[var_idx] = static_cast<u8>(host.vars[var_idx] + 1u);
        state.var_wait_ticks = 0u;
        AdvancePc(state, pc, 1u);
        return true;
    default:
        if (state.var_wait_ticks < ActorScriptState::kMaxVarWaitTicks) {
            ++state.var_wait_ticks;
            out.yielded = true;
            return false;
        }
        state.var_wait_ticks = 0u;
        AdvancePc(state, pc, 1u);
        return true;
    }
}

bool ActorScriptVM::ExecSound(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host) {
    const usize pc = state.pc;
    if (op >= kOpSoundSeMin && op <= kOpSoundSeMax) {
        host.RecordModule(ActorScriptModule::SoundSe);
        const u32 page = static_cast<u32>(op - kOpSoundSeMin) << kByteShift;
        const u32 se_id = page | ReadU8(code, pc + 1u);
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::PlaySe, .param_a = se_id});
        AdvancePc(state, pc, 2u);
        return true;
    }
    host.RecordModule(ActorScriptModule::SoundBgmSeq);
    switch (op) {
    case kOpSoundPlayBgm:
    case kOpSoundStartBgm:
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::PlayBgm, .param_a = ReadU8(code, pc + 1u)});
        AdvancePc(state, pc, 2u);
        break;
    case kOpSoundFadeBgm:
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::FadeOutBgm, .param_a = ReadU8(code, pc + 1u)});
        AdvancePc(state, pc, 2u);
        break;
    case kOpSoundPlaySeq:
    case kOpSoundQueueVol:
    case kOpSoundPlayCue:
        AdvancePc(state, pc, kLen4);
        break;
    case kOpSoundStopSeq:
        AdvancePc(state, pc, kLen3);
        break;
    case kOpSoundFadeSeq:
    case kOpSoundDecresc:
        AdvancePc(state, pc, kLen5);
        break;
    default:
        AdvancePc(state, pc, 1u);
        break;
    }
    return true;
}

bool ActorScriptVM::ExecAppearance(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                                   ActorStepOutcome& out) {
    const usize pc = state.pc;
    switch (op) {
    case kOpAppStartFade:
        host.RecordModule(ActorScriptModule::AppearancePalette);
        if (host.prim_emitter != nullptr) {
            state.palette_fade_slot = host.prim_emitter->AllocPaletteFade(
                state.actor_id, ReadU8(code, pc + 1u), ReadU8(code, pc + 2u), ReadU8(code, pc + kArgOff3), 1u);
        }
        AdvancePc(state, pc, kLen5);
        return true;
    case kOpAppAddFade:
    case kOpAppSubFade:
    case kOpAppAddTint: {
        host.RecordModule(ActorScriptModule::AppearancePalette);
        const f32 sign = op == kOpAppSubFade ? -1.0f : 1.0f;
        state.tint.x += sign * static_cast<f32>(ReadU8(code, pc + 1u)) * kTintStepUnit;
        state.tint.y += sign * static_cast<f32>(ReadU8(code, pc + 2u)) * kTintStepUnit;
        state.tint.z += sign * static_cast<f32>(ReadU8(code, pc + kArgOff3)) * kTintStepUnit;
        AdvancePc(state, pc, kLen4);
        return true;
    }
    case kOpAppSetTrans:
        host.RecordModule(ActorScriptModule::AppearancePalette);
        state.transparency_flags = ReadU8(code, pc + 1u);
        AdvancePc(state, pc, 2u);
        return true;
    case kOpAppFreeFade:
        host.RecordModule(ActorScriptModule::AppearancePalette);
        if (host.prim_emitter != nullptr && state.palette_fade_slot != story::PsxPrimEmitter::kInvalidFadeSlot) {
            host.prim_emitter->FreePaletteFade(state.palette_fade_slot);
            state.palette_fade_slot = story::PsxPrimEmitter::kInvalidFadeSlot;
        }
        AdvancePc(state, pc, 1u);
        return true;
    default:
        return ExecAppearanceScaleOrTurn(code, op, pc, state, host, out);
    }
}

bool ActorScriptVM::ExecWait(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                             ActorStepOutcome& out) {
    const usize pc = state.pc;
    if (op == kOpWaitMoveCellPal || op == kOpWaitSetCellPal || op == kOpWaitClrCellPal) {
        host.RecordModule(ActorScriptModule::WaitCellPalette);
        if (op == kOpWaitMoveCellPal) state.position += state.velocity;
        EmitCellPalette(state, host, op == kOpWaitClrCellPal);
        AdvancePc(state, pc, 1u);
        return true;
    }
    host.RecordModule(ActorScriptModule::WaitSync);
    switch (op) {
    case kOpWaitSnapParty:
        host.party_position = host.camera_target;
        AdvancePc(state, pc, 1u);
        return true;
    case kOpWaitPartyMove:
        return WaitIfBusy(host.party_slot_moving, pc, state, out);
    case kOpWaitUnlockScroll:
        host.scroll_locked = false;
        AdvancePc(state, pc, 1u);
        return true;
    case kOpWaitMessage:
        return WaitIfBusy(host.message_busy, pc, state, out);
    case kOpWaitWindow:
        return WaitIfBusy(host.window_busy, pc, state, out);
    case kOpWaitCallArea:
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::CallAreaScript, .param_a = ReadU8(code, pc + 1u)});
        AdvancePc(state, pc, 2u);
        return true;
    case kOpWaitBattle:
        return WaitIfBusy(host.battle_busy, pc, state, out);
    default:
        AdvancePc(state, pc, 1u);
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
        AdvancePc(state, pc, 2u);
        return true;
    case kOpCtrlStartSel:
        state.active_script = ReadU8(code, pc + 1u);
        state.wait_ticks = ReadU8(code, pc + 2u);
        AdvancePc(state, pc, kLen3);
        return true;
    case kOpCtrlSetWait:
        state.wait_ticks = ReadBeU16(code, pc + 1u);
        AdvancePc(state, pc, kLen3);
        out.yielded = true;
        return false;
    case kOpCtrlReleaseRoute:
        state.route_locked = false;
        state.wait_ticks = 0u;
        AdvancePc(state, pc, 1u);
        return true;
    case kOpCtrlEndScript:
    case kOpCtrlClearActor:
        state.ended = true;
        state.moving = false;
        out.ended = true;
        return false;
    case kOpCtrlToggleHide:
        state.hidden = !state.hidden;
        AdvancePc(state, pc, 1u);
        return true;
    case kOpCtrlToggleLock:
        state.route_locked = !state.route_locked;
        AdvancePc(state, pc, 1u);
        return true;
    case kOpCtrlMarkMoving:
        state.moving = true;
        AdvancePc(state, pc, 1u);
        return true;
    default:
        AdvancePc(state, pc, 1u);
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
        AdvancePc(state, pc, 1u);
        return true;
    case kOpMotSetActive:
        state.script_active = true;
        AdvancePc(state, pc, 1u);
        return true;
    case kOpMotStopMoving:
        state.moving = false;
        AdvancePc(state, pc, 1u);
        return true;
    case kOpMotSetScenState:
        state.scenario_state = ReadU8(code, pc + 1u);
        AdvancePc(state, pc, 2u);
        return true;
    case kOpMotWalkTo:
        state.position.x = static_cast<f32>(ReadU8(code, pc + 1u));
        state.position.z = static_cast<f32>(ReadU8(code, pc + 2u));
        state.wait_ticks = ReadU8(code, pc + kArgOff3);
        state.moving = true;
        AdvancePc(state, pc, kLen4);
        out.yielded = true;
        return false;
    case kOpMotSetActorMode:
        state.actor_mode = ReadU8(code, pc + 1u);
        AdvancePc(state, pc, 2u);
        return true;
    case kOpMotSetCellPal:
    case kOpMotClrCellPal:
        EmitCellPalette(state, host, op == kOpMotClrCellPal);
        AdvancePc(state, pc, 1u);
        return true;
    case kOpMotHoldWait:
        out.yielded = true;
        return false;
    default:
        AdvancePc(state, pc, 1u);
        return true;
    }
}

} // namespace bof3::script
