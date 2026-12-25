#include <bof3/systems/field/actor_motion.hpp>
#include <bof3/systems/field/actor_turn.hpp>
#include <bof3/systems/field/block_motion.hpp>
#include <bof3/systems/field/field_requests.hpp>
#include <bof3/systems/field/movement_step.hpp>
#include <bof3/systems/field/route_wait.hpp>

namespace bof3 {

// --- ActorMotion ---

ActorMotion::Point ActorMotion::DefaultApplyVelocity(Point position, i32 velocity_x, i32 velocity_y) noexcept {
    constexpr u32 kGridMask = 0xFFFF8000u;
    if (velocity_x > 0) {
        position.x = static_cast<i32>(static_cast<u32>(position.x) + static_cast<u32>(velocity_x));
    }
    position.x = static_cast<i32>(static_cast<u32>(position.x) & kGridMask);
    if (velocity_y > 0) {
        position.y = static_cast<i32>(static_cast<u32>(position.y) + static_cast<u32>(velocity_y));
    }
    position.y = static_cast<i32>(static_cast<u32>(position.y) & kGridMask);
    return position;
}

ActorMotion::ResetState ActorMotion::DefaultReset(ResetState) noexcept {
    ResetState state{};
    state.self.scale_x = kFullScaleFixed;
    state.self.scale_y = kFullScaleFixed;
    state.current.callback_index = kNoCallbackIndex;
    return state;
}

// --- ActorTurn / TurnRamps ---

bool ActorTurn::DefaultRampActive(u32 mode) noexcept {
    return mode == kTurnRampMode;
}

ActorTurn::Ramp ActorTurn::DefaultClear(Ramp ramp) noexcept {
    ramp.flags = 0;
    ramp.frames_xy = 0;
    ramp.frames_z = 0;
    ramp.unk_03 = 0;
    return ramp;
}

ActorTurn::RampStep ActorTurn::DefaultStep(Ramp ramp) noexcept {
    RampStep result{ramp, false, false};
    if (ramp.frames_xy != 0) {
        result.ramp.frames_xy = static_cast<i8>(static_cast<u8>(static_cast<u8>(ramp.frames_xy) - 1u));
        result.step_xy = true;
    }
    if (ramp.frames_z != 0) {
        result.ramp.frames_z = static_cast<i8>(static_cast<u8>(static_cast<u8>(ramp.frames_z) - 1u));
        result.step_z = true;
    }
    return result;
}

ActorTurn::Turn ActorTurn::DefaultRandom(u32 direction, u32 roll) noexcept {
    const u32 facing = direction & 7u;
    const u32 next = (roll & 7u) | 1u;
    if (facing == next) return Turn{direction, false};
    return Turn{next, true};
}

void TurnRamps::Start(usize slot, i32 frames_xy, i32 frames_z, ActorTurn::Angle delta) noexcept {
    if (auto* ramp = find(slot)) {
        ramp->frames_xy = static_cast<i8>(frames_xy);
        ramp->frames_z = static_cast<i8>(frames_z);
        ramp->delta = delta;
    }
}

bool TurnRamps::Moving(usize slot) const noexcept {
    const auto* ramp = find(slot);
    return ramp && ramp->frames_xy + ramp->frames_z != 0;
}

ActorTurn::Angle TurnRamps::Advance(usize slot, const ActorTurn& rule) noexcept {
    auto* ramp = find(slot);
    if (!ramp) return {};
    const auto step = rule.step(*ramp);
    *ramp = step.ramp;
    return {step.step_xy ? ramp->delta.x : 0, step.step_xy ? ramp->delta.y : 0, step.step_z ? ramp->delta.z : 0};
}

// --- FieldRequests ---

bool FieldRequests::DefaultCanAccept(AcceptInput in) noexcept {
    if (((in.flags | in.walk_flags) & kWalkBusyAll) != 0u) return false;
    if (in.party_size <= 1u || (in.second_mode != 1u && in.second_mode != kWaitFaceMode) ||
        in.party_size != kFullPartySize || in.third_mode == 1u || in.third_mode == kWaitFaceMode)
        return true;
    return false;
}

bool FieldRequests::DefaultLeaderSwitch(SwitchInput in) noexcept {
    if (in.party_size < 2u) return false;
    if (((in.flags | in.walk_flags) & kWalkAcceptLock) != 0u || !in.pressed) return false;
    return in.can_switch_leader && in.can_switch_leader(in.context);
}

bool FieldRequests::DefaultMenuRequest(MenuInput in) noexcept {
    if (!in.pressed) return false;
    return (in.flags & kMenuLock) == 0u;
}

bool FieldRequests::DefaultCameraLook(LookInput in) noexcept {
    if ((in.flags & kCameraLock) != 0u) return false;
    return in.view_held;
}

bool FieldRequests::DefaultSceneCamera(SceneInput in) noexcept {
    if ((in.flags & kCameraLock) != 0u) return false;
    if ((in.request_flags & kSceneLoadBlocks) != 0u) return false;
    return in.start_pressed;
}

// --- RouteWait ---

RouteWait::Timer RouteWait::DefaultAdvance(u32 ticks) noexcept {
    return Timer{ticks ? ticks - 1 : 0, !ticks};
}

RouteWait::Facing RouteWait::DefaultAlternative(Facing, std::span<const u8> preferred, usize attempt) noexcept {
    if (attempt >= preferred.size() || preferred[attempt] >= static_cast<u32>(Facing::None)) return Facing::None;
    return static_cast<Facing>(preferred[attempt]);
}

RouteWait::Facing RouteWait::DefaultRotate(Facing facing) noexcept {
    constexpr auto kCount = static_cast<u32>(Facing::None);
    constexpr u32 kQuarterTurnDivisor = 4u;
    if (facing >= Facing::None) return Facing::None;
    return static_cast<Facing>((static_cast<u32>(facing) + kCount / kQuarterTurnDivisor) % kCount);
}

RouteWait::Step RouteWait::DefaultRespond(Contact contact) noexcept {
    if (!contact.clear || !contact.walking) return Step::Blocked;
    if (!contact.waiting) return Step::Move;
    return contact.scripted ? Step::Restore : Step::Resume;
}

RouteWait::Update RouteWait::DefaultSynchronize(Activity activity) noexcept {
    if (activity.slope) return Update{activity.walking && activity.moving ? Motion::Slope : Motion::Keep};
    if (activity.locked) return Update{Motion::Stop};
    return Update{Motion::Update, activity.unset || !activity.matches, activity.unset};
}

// --- BlockMotion ---

namespace {

void VisitBlockCells(i32 fixed_x, i32 fixed_y, auto visit) noexcept {
    const i32 x = fixed_x >> BlockMotion::kFixedShift;
    const i32 y = fixed_y >> BlockMotion::kFixedShift;
    const bool right = static_cast<u16>(fixed_x) != 0u;
    const bool below = static_cast<u16>(fixed_y) != 0u;
    const auto nx = static_cast<i16>(x + 1);
    const auto ny = static_cast<i16>(y + 1);
    visit(x, y, 0u);
    if (right) visit(nx, y, BlockMotion::kShiftRightCell);
    if (below) visit(x, ny, BlockMotion::kShiftBelowCell);
    if (right && below) visit(nx, ny, BlockMotion::kShiftDiagCell);
}

} // namespace

bool BlockMotion::DefaultSolid(u32 code) noexcept {
    const u32 low = code & kByteMask;
    const u32 high = code & kCellTypeMask;
    return low != 0u && low != kCellCodeThreshold && high != kCellCodeHazard && high != kCellCodeAltBlocked &&
           low != kCellCodeSplit;
}

BlockMotion::Response BlockMotion::DefaultPushResponse(bool blocked) noexcept {
    return blocked ? Response::Shatter : Response::Slide;
}

BlockMotion::Push BlockMotion::DefaultPush(u32 facing, i32 offset_x, i32 offset_y, i32 pos_x, i32 pos_y) noexcept {
    const i32 vx = offset_x * kPushSpeed;
    const i32 vy = offset_y * kPushSpeed;
    const auto step = static_cast<i32>(kPushTicks);
    return Push{facing, vx, vy, kPushTicks, pos_x + vx * step, pos_y + vy * step};
}

BlockMotion::Slide BlockMotion::DefaultSlide(i32 x, i32 y, i32 vx, i32 vy, u32 timer, bool angel_area) noexcept {
    const u32 next = static_cast<u8>(timer - 1u);
    const auto moved_x = x + vx;
    const auto moved_y = y + vy;
    Slide result{moved_x, moved_y, next, next == 0u, FlagAction::None};
    if (result.finished && angel_area) {
        result.flag = moved_x == kAngelX && moved_y == kAngelY ? FlagAction::Set : FlagAction::Clear;
    }
    return result;
}

BlockMotion::Shatter BlockMotion::DefaultShatter(u32 timer) noexcept {
    const u32 next = static_cast<u8>(timer - 1u);
    return Shatter{next, next == 0u};
}

BlockMotion::Start BlockMotion::DefaultStart(u32 mode, u32 param) noexcept {
    return Start{kFacingUp,   kTintDelta,
                 kTintDelta,  kTintDelta,
                 kVoiceFlags, static_cast<u8>(param),
                 0u,          static_cast<u8>(mode + 1u)};
}

bool BlockMotion::DefaultBlocked(PathProbe probe) noexcept {
    const u32 index = static_cast<u32>(probe.find(probe.x, probe.y, 1)) & kByteMask;
    if (index != kByteMask) probe.signal(index);

    const auto base_x = static_cast<i32>(static_cast<u32>(probe.x) & kWholeFixedMask);
    const auto base_y = static_cast<i32>(static_cast<u32>(probe.y) & kWholeFixedMask);
    const i32 cell_x = static_cast<i16>(static_cast<u16>(static_cast<u32>(base_x) >> kFixedShift));
    const i32 cell_y = static_cast<i16>(static_cast<u16>(static_cast<u32>(base_y) >> kFixedShift));
    const i32 next_x = static_cast<i16>(static_cast<u16>(cell_x) + 1u);
    const i32 next_y = static_cast<i16>(static_cast<u16>(cell_y) + 1u);
    const auto one_x = static_cast<i32>(static_cast<u32>(base_x) + kFixedOne);
    const auto one_y = static_cast<i32>(static_cast<u32>(base_y) + kFixedOne);

    if (probe.solid(cell_x, cell_y)) return true;
    const i32 dist0 = static_cast<i16>(probe.height(base_x, base_y));
    if (probe.solid(next_x, cell_y)) return true;
    const i32 dist1 = static_cast<i16>(probe.height(one_x, base_y));
    if (probe.solid(cell_x, next_y)) return true;
    const i32 dist2 = static_cast<i16>(probe.height(base_x, one_y));
    if (probe.solid(next_x, next_y)) return true;
    const i32 dist3 = static_cast<i16>(probe.height(one_x, one_y));
    return dist0 != dist1 || dist0 != dist2 || dist0 != dist3;
}

u32 BlockMotion::DefaultClaim(i32 fixed_x, i32 fixed_y, CellEffects fx) noexcept {
    u32 saved{};
    VisitBlockCells(fixed_x, fixed_y, [&](i32 x, i32 y, u32 shift) {
        fx.height_set(x, y, kBlockHeight);
        saved |= (fx.cell_get(x, y) & kByteMask) << shift;
        fx.cell_set(x, y, kBlockCode);
    });
    return saved;
}

void BlockMotion::DefaultRelease(i32 fixed_x, i32 fixed_y, u32 saved, CellEffects fx) noexcept {
    VisitBlockCells(fixed_x, fixed_y, [&](i32 x, i32 y, u32 shift) {
        fx.height_set(x, y, 0u);
        fx.cell_set(x, y, (saved >> shift) & kByteMask);
    });
}

// --- MovementStep ---

MovementStep::InitSetup MovementStep::DefaultInit(u8 size, i8 dir_x, i8 dir_y, i16 vz_start) noexcept {
    InitSetup result{};
    if (size == 0) return result;

    const auto abs_x = dir_x < 0 ? -static_cast<i32>(dir_x) : static_cast<i32>(dir_x);
    const auto abs_y = dir_y < 0 ? -static_cast<i32>(dir_y) : static_cast<i32>(dir_y);
    const auto span = abs_x >= abs_y ? abs_x : abs_y;
    result.active = true;
    result.timer = 0;
    result.span = static_cast<u8>(span);
    result.param = static_cast<u8>(span != 0 ? span - 1 : 0);
    result.counter = static_cast<u8>(kStepScaleBase / size);
    result.vel_z = static_cast<i32>(vz_start) * kVerticalFixedScale;
    return result;
}

bool MovementStep::DefaultCameraOwner(u32 owner) noexcept {
    return (owner & kByteMask) == kCameraOwnerId;
}

MovementStep::Velocity MovementStep::DefaultInitVelocity(i8 dir_x, i8 dir_y, u8 counter, u8 span) noexcept {
    if (span == 0) return Velocity{};
    const auto divisor = static_cast<i32>(counter) * static_cast<i32>(span);
    return Velocity{static_cast<i32>(dir_x) * kHalfCellFixed / divisor,
                    static_cast<i32>(dir_y) * kHalfCellFixed / divisor};
}

MovementStep::Camera MovementStep::DefaultInitCamera(u8 size, i8 dir_x, i8 dir_y, i32 party_x, i32 party_y) noexcept {
    Camera result{};
    result.speed = static_cast<i16>(static_cast<i32>(size) * kCameraSpeedScale);
    result.height_delta = 0;
    result.scroll_x =
        static_cast<i32>(static_cast<u32>(party_x) + static_cast<u32>(static_cast<i32>(dir_x) * kHalfCellFixed));
    result.scroll_y =
        static_cast<i32>(static_cast<u32>(party_y) + static_cast<u32>(static_cast<i32>(dir_y) * kHalfCellFixed));
    return result;
}

MovementStep::Advance MovementStep::DefaultAdvance(StepInput state) noexcept {
    Advance result{};
    result.pos_x = static_cast<i32>(static_cast<u32>(state.pos_x) + static_cast<u32>(state.vel_x));
    result.pos_y = static_cast<i32>(static_cast<u32>(state.pos_y) + static_cast<u32>(state.vel_y));
    const auto dz = state.vel_z >> kVerticalFixedShift;
    result.pos_z = static_cast<i16>(static_cast<u16>(static_cast<i32>(state.pos_z) + dz));
    result.counter = static_cast<u8>(state.counter - 1u);
    result.vel_z = static_cast<i32>(static_cast<u32>(state.vel_z) + static_cast<u32>(static_cast<i32>(state.vz_delta)));
    return result;
}

MovementStep::Surface MovementStep::DefaultSurface(SurfaceInput state) noexcept {
    Surface result{};
    result.pos_z = state.pos_z;
    result.mirror = static_cast<u8>(state.flags & 1u);
    if (state.vel_z < 0 && state.height > state.pos_z) {
        result.clamped = true;
        result.pos_z = state.height;
        if ((state.flags & 2u) != 0) {
            result.stop = true;
            return result;
        }
    }
    if (state.vel_z <= 0 && state.start_vel_z >= 0 && state.landing_script != kNoLandingScript) {
        result.landing = true;
        if (state.mode != kMirrorPreserveMode) result.set_mirror = true;
    }
    return result;
}

MovementStep::Refresh MovementStep::DefaultRefresh(u8 counter, u8 param) noexcept {
    if (counter != 0) return Refresh::None;
    return param != 0 ? Refresh::Restart : Refresh::Finish;
}

MovementStep::Restart MovementStep::DefaultRestart(u8 param, u8 scale) noexcept {
    return Restart{static_cast<u8>(kStepScaleBase / scale), static_cast<u8>(param - 1u)};
}

} // namespace bof3
