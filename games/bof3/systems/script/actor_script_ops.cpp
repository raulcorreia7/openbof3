#include <bof3/systems/script/actor_script_vm.hpp>

#include <algorithm>

namespace bof3::script {
namespace {

inline void AdvancePc(ActorScriptState& st, usize base, usize delta) noexcept {
    st.pc = static_cast<u16>(base + delta);
}

constexpr u8 kFacingMask = 0x07u;
constexpr u8 kVarIndexMask = 0x03u;
constexpr u8 kOppositeFacingXor = 0x04u;
constexpr u8 kTurnDirectionBit = 0x80u;
constexpr u8 kTurnWaitMask = 0x0Fu;
constexpr u8 kTransparencyFlagsMask = 0x83u;
constexpr u32 kMotionCueSeBase = 0x200u;
constexpr u32 kByteShift = 8u;
constexpr u32 kVarSlotShift = 2u;
constexpr f32 kScaleStepUnit = 1.0f / 256.0f;
constexpr f32 kTintStepUnit = 1.0f / 255.0f;
constexpr u16 kDefaultCellPaletteId = 0x10u;

constexpr usize kArgOff3 = 3u;
constexpr usize kArgOff4 = 4u;
constexpr usize kArgOff5 = 5u;
constexpr usize kArgOff6 = 6u;
constexpr usize kArgOff7 = 7u;
constexpr usize kArgOff9 = 9u;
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
constexpr u8 kOpAppScaleMove = 0xC7u;
constexpr u8 kOpAppSelectScene = 0xCBu;
constexpr u8 kOpAppTurnTo = 0xC8u;
constexpr u8 kOpAppWaitMove = 0xCCu;
constexpr u8 kOpAppFreeFade = 0xCDu;
constexpr u8 kOpAppTurnParty = 0xCEu;

constexpr u8 kOpWaitSnapParty = 0xD0u;
constexpr u8 kOpWaitCue = 0xD1u;
constexpr u8 kOpMovePartySlot = 0xD4u;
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
constexpr u8 kOpCtrlStartDirection = 0xE3u;
constexpr u8 kOpCtrlSelectRoute = 0xE7u;
constexpr u8 kOpCtrlRunActor = 0xE9u;
constexpr u8 kOpCtrlSetTint = 0xEAu;
constexpr u8 kOpCtrlReleaseRoute = 0xE4u;
constexpr u8 kOpCtrlEndScript = 0xE5u;
constexpr u8 kOpCtrlClearActor = 0xE6u;
constexpr u8 kOpCtrlToggleHide = 0xEBu;
constexpr u8 kOpCtrlToggleLock = 0xEDu;
constexpr u8 kOpCtrlMarkMoving = 0xEFu;

constexpr u8 kOpMotClearActive = 0xF0u;
constexpr u8 kOpMotSetActive = 0xF1u;
constexpr u8 kOpMotMove = 0xF2u;
constexpr u8 kOpMotRamp = 0xF3u;
constexpr u8 kOpMotVertical = 0xF4u;
constexpr u8 kOpMotWaitRoute = 0xF9u;
constexpr u8 kOpMotSetHeight = 0xFAu;
constexpr u8 kOpMotWaitReady = 0xFDu;
constexpr u8 kOpMotPlayCue = 0xFEu;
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

[[nodiscard]] f32 SignedFixed(Span<const u8> code, usize pos) noexcept {
    return static_cast<f32>(static_cast<i16>(ReadBeU16(code, pos))) * kScaleStepUnit;
}

void SetFade(ActorScriptState& state, ActorScriptHost& host, i32 r, i32 g, i32 b, u32 flags) {
    auto* emitter = host.prim_emitter;
    if (emitter == nullptr) return;
    emitter->FreePaletteFadeByOwner(state.actor_id);
    state.palette_fade_slot = emitter->AllocPaletteFade(state.actor_id, r, g, b, flags);
}

bool MoveTo(ActorScriptState& state, ActorStepOutcome& out, Vec3 target, u8 ticks, usize next) {
    state.pc = static_cast<u16>(next);
    state.wait_ticks = std::max<u16>(ticks, 1u);
    state.velocity = (target - state.position) / static_cast<f32>(state.wait_ticks);
    state.moving = true;
    out.yielded = true;
    return false;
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
        state.scale.x += sign * SignedFixed(code, pc + 2u);
        state.scale.y += sign * SignedFixed(code, pc + kArgOff4);
        AdvancePc(state, pc, kLen6);
        return true;
    }
    if (op == kOpAppScaleMove) {
        state.scale += Vec2{SignedFixed(code, pc + 1u), SignedFixed(code, pc + kArgOff3)};
        state.position +=
            Vec3{SignedFixed(code, pc + kArgOff5), SignedFixed(code, pc + kArgOff9), SignedFixed(code, pc + kArgOff7)};
    }
    if (op == kOpAppSelectScene) state.active_script = code[pc + kArgOff3];
    if (op == kOpAppTurnTo || op == kOpAppTurnParty) {
        const bool party = op == kOpAppTurnParty;
        const u8 target = (party ? host.leader_facing ^ kOppositeFacingXor : code[pc + 1u]) & kFacingMask;
        const u8 turn = party ? 2u : code[pc + 2u];
        if (state.direction != target && turn != 0u) {
            const bool forward = party ? state.direction < target : (turn & kTurnDirectionBit) != 0u;
            state.direction = static_cast<u8>((state.direction + (forward ? 1u : kFacingMask)) & kFacingMask);
            state.active_script = state.direction;
            if (state.direction != target) {
                state.wait_ticks = turn & kTurnWaitMask;
                out.facing_override = state.direction;
                out.yielded = true;
                return false;
            }
        }
        state.direction = target;
        out.facing_override = target;
    }
    if (op == kOpAppWaitMove) {
        if (state.moving) {
            out.yielded = true;
            return false;
        }
        AdvancePc(state, pc, 1u);
        return true;
    }
    state.pc = static_cast<u16>(code.size());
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
        // TestNever returns zero operand bytes, so it never waits.
        state.var_wait_ticks = 0u;
        ++state.pc;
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
    case kOpSoundFadeSeq:
        host.Emit({.kind = ActorScriptEvent::Kind::PlayBgm, .param_a = code[pc + 1u], .param_b = code[pc + 2u]});
        state.pc = static_cast<u16>(code.size());
        break;
    case kOpSoundStopSeq:
    case kOpSoundDecresc:
        host.Emit({.kind = ActorScriptEvent::Kind::FadeOutBgm, .param_a = code[pc + 1u], .param_b = code[pc + 2u]});
        state.pc = static_cast<u16>(code.size());
        break;
    case kOpSoundQueueVol:
    case kOpSoundPlayCue:
        host.Emit(
            {.kind = ActorScriptEvent::Kind::PlaySe,
             .param_a = ReadBeU16(code, pc + 1u),
             .param_b = op == kOpSoundQueueVol ? static_cast<u32>(ReadBeU16(code, pc + kArgOff3)) : code[pc + kArgOff3],
             .target_pos = state.position});
        state.pc = static_cast<u16>(code.size());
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
        SetFade(state, host, code[pc + 1u], code[pc + 2u], code[pc + kArgOff3], code[pc + kArgOff4]);
        AdvancePc(state, pc, kLen5);
        return true;
    case kOpAppAddFade:
    case kOpAppSubFade:
    case kOpAppAddTint: {
        host.RecordModule(ActorScriptModule::AppearancePalette);
        if (op != kOpAppAddTint && host.prim_emitter != nullptr) {
            const auto* fade = host.prim_emitter->GetPaletteFade(state.palette_fade_slot);
            if (fade != nullptr && fade->owner_id == state.actor_id) {
                const i32 delta = op == kOpAppSubFade ? -1 : 1;
                SetFade(state, host, fade->red + delta * code[pc + 1u], fade->green + delta * code[pc + 2u],
                        fade->blue + delta * code[pc + kArgOff3], fade->flags);
            }
        }
        const f32 sign = op == kOpAppSubFade ? -1.0f : 1.0f;
        state.tint.x += sign * static_cast<f32>(ReadU8(code, pc + 1u)) * kTintStepUnit;
        state.tint.y += sign * static_cast<f32>(ReadU8(code, pc + 2u)) * kTintStepUnit;
        state.tint.z += sign * static_cast<f32>(ReadU8(code, pc + kArgOff3)) * kTintStepUnit;
        AdvancePc(state, pc, kLen4);
        return true;
    }
    case kOpAppSetTrans:
        host.RecordModule(ActorScriptModule::AppearancePalette);
        state.transparency_flags = code[pc + 1u] & kTransparencyFlagsMask;
        AdvancePc(state, pc, 2u);
        return true;
    case kOpAppFreeFade:
        host.RecordModule(ActorScriptModule::AppearancePalette);
        if (host.prim_emitter != nullptr && state.palette_fade_slot != story::PsxPrimEmitter::kInvalidFadeSlot) {
            host.prim_emitter->FreePaletteFadeByOwner(state.actor_id);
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
        host.Emit(ActorScriptEvent{.kind = ActorScriptEvent::Kind::SnapParty, .target_pos = host.camera_target});
        AdvancePc(state, pc, 1u);
        return true;
    case kOpWaitCue:
        if (!host.battle_busy && state.active_script == code[pc + kArgOff3])
            host.Emit({.kind = ActorScriptEvent::Kind::PlaySe,
                       .param_a = ReadBeU16(code, pc + 1u),
                       .param_b = code[pc + kArgOff4],
                       .target_pos = state.position});
        break;
    case kOpMovePartySlot: {
        const Vec3 delta{SignedFixed(code, pc + 1u), SignedFixed(code, pc + kArgOff5),
                         SignedFixed(code, pc + kArgOff3)};
        const Vec3 dest = state.position + delta;
        host.Emit(ActorScriptEvent{
            .kind = ActorScriptEvent::Kind::MoveParty, .param_a = code[pc + kArgOff7], .target_pos = dest});
        return MoveTo(state, out, dest, code[pc + kArgOff7], code.size());
    }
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
        out.yielded = true;
        return false;
    case kOpWaitBattle:
        return WaitIfBusy(host.battle_busy, pc, state, out);
    default:
        break;
    }
    state.pc = static_cast<u16>(code.size());
    return true;
}

bool ActorScriptVM::ExecControl(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                                ActorStepOutcome& out) {
    host.RecordModule(ActorScriptModule::ControlActor);
    const usize pc = state.pc;
    switch (op) {
    case kOpCtrlStartDirection:
    case kOpCtrlFaceParty:
        if (op == kOpCtrlFaceParty)
            state.direction = static_cast<u8>((host.leader_facing ^ kOppositeFacingXor) & kFacingMask);
        state.active_script = state.direction;
        out.facing_override = state.direction;
        host.Emit({.kind = ActorScriptEvent::Kind::RunTalkScript, .param_a = code[pc + 1u]});
        AdvancePc(state, pc, 2u);
        out.yielded = true;
        return false;
    case kOpCtrlStartSel:
        state.active_script = ReadU8(code, pc + 1u);
        host.Emit({.kind = ActorScriptEvent::Kind::RunTalkScript, .param_a = code[pc + 2u]});
        AdvancePc(state, pc, kLen3);
        out.yielded = true;
        return false;
    case kOpCtrlSetWait:
        state.wait_ticks = ReadBeU16(code, pc + 1u);
        AdvancePc(state, pc, kLen3);
        out.yielded = true;
        return false;
    case kOpCtrlSelectRoute:
        state.active_script = code[pc + 1u];
        state.moving = false;
        state.velocity = Vec3{0.0f};
        AdvancePc(state, pc, 2u);
        return true;
    case kOpCtrlRunActor: {
        const f32 rise = SignedFixed(code, pc + kArgOff3);
        const f32 gravity = SignedFixed(code, pc + kArgOff5);
        if (!state.moving) {
            state.velocity = {static_cast<f32>(static_cast<i8>(code[pc + 1u])) * kScaleStepUnit, rise,
                              static_cast<f32>(static_cast<i8>(code[pc + 2u])) * kScaleStepUnit};
            state.moving = true;
        }
        state.position += state.velocity;
        state.velocity.y += gravity;
        if (gravity < 0 && (state.velocity.y > 0 || state.position.y > 0)) {
            out.yielded = true;
            return false;
        }
        state.position.y = 0;
        state.velocity = Vec3{0.0f};
        state.moving = false;
        state.active_script = code[pc + kArgOff7];
        state.pc = static_cast<u16>(code.size());
        return true;
    }
    case kOpCtrlSetTint:
        SetFade(state, host, code[pc + 1u], code[pc + 2u], code[pc + kArgOff3], code[pc + kArgOff4]);
        state.tint = Vec3{code[pc + 1u], code[pc + 2u], code[pc + kArgOff3]} * kTintStepUnit;
        AdvancePc(state, pc, kLen5);
        return true;
    case kOpCtrlReleaseRoute:
        state.route_locked = false;
        state.wait_ticks = 0u;
        AdvancePc(state, pc, 1u);
        return true;
    case kOpCtrlEndScript:
    case kOpCtrlClearActor:
        state.hidden |= op == kOpCtrlClearActor;
        state.script_active = false;
        state.route_locked = false;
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
        state.pc = static_cast<u16>(code.size());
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
        state.velocity = Vec3{0.0f};
        AdvancePc(state, pc, 1u);
        return true;
    case kOpMotSetScenState:
        state.scenario_state = ReadU8(code, pc + 1u);
        AdvancePc(state, pc, 2u);
        return true;
    case kOpMotWalkTo: {
        const f32 x = static_cast<f32>(ReadBeU16(code, pc + 1u)) * kScaleStepUnit;
        const f32 z = static_cast<f32>(ReadBeU16(code, pc + kArgOff3)) * kScaleStepUnit;
        state.direction = code[pc + kArgOff6] & kFacingMask;
        out.facing_override = state.direction;
        return MoveTo(state, out, {x, state.position.y, z}, code[pc + kArgOff5], code.size());
    }
    case kOpMotMove:
    case kOpMotRamp:
    case kOpMotSetHeight: {
        constexpr std::array<Vec2, 8> kDirections{
            {{-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}}};
        state.direction = code[pc + 1u] & kFacingMask;
        out.facing_override = state.direction;
        const u8 steps = code[pc + 2u];
        const Vec2 delta = kDirections[state.direction] * static_cast<f32>(steps);
        const f32 height =
            op == kOpMotMove ? state.position.y : static_cast<f32>(static_cast<i16>(ReadBeU16(code, pc + kArgOff3)));
        if (op == kOpMotSetHeight) state.position.y = height;
        if (steps == 0u) {
            state.pc = static_cast<u16>(code.size());
            return true;
        }
        return MoveTo(state, out, {state.position.x + delta.x, height, state.position.z + delta.y}, steps, code.size());
    }
    case kOpMotVertical:
        return MoveTo(
            state, out,
            {state.position.x, static_cast<f32>(static_cast<i16>(ReadBeU16(code, pc + 1u))), state.position.z},
            code[pc + kArgOff3], code.size());
    case kOpMotWaitRoute:
    case kOpMotWaitReady:
        if (state.moving) {
            out.yielded = true;
            return false;
        }
        state.pc = static_cast<u16>(code.size());
        return true;
    case kOpMotPlayCue:
        if (!host.battle_busy && state.active_script == code[pc + 2u])
            host.Emit({.kind = ActorScriptEvent::Kind::PlaySe, .param_a = kMotionCueSeBase | code[pc + 1u]});
        AdvancePc(state, pc, kLen3);
        return true;
    case kOpMotSetActorMode:
        state.actor_mode = code[pc + 1u];
        state.pc = static_cast<u16>(code.size());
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
