#include "scena14_factory.hpp"

#include <array>
#include <utility>

namespace bof3::story::late_adult {
namespace {

constexpr u8 kMirrorDirMask = 3u;
constexpr i32 kMirror1StartFrame = 5;
constexpr i32 kMirror2StartFrame = 10;
constexpr u16 kLaserOriginDelayFrame = 5u;
constexpr u32 kSeLaserFire = 0u;
constexpr u32 kSeLaserEnd = 5u;
constexpr u32 kSeLaserEmit = 6u;
constexpr u32 kSeLaserSolved = 7u;
constexpr i32 kColonySolvedHalfX = 119;
constexpr i32 kColonySolvedTileY = 93;
constexpr u32 kFlagOasisIntroDone = 0x0Au;
constexpr u32 kFlagOasisSecondDone = 0x0Bu;
constexpr u32 kFlagOasisRestDone = 0x0Cu;
constexpr u16 kOasisSecondTimerTicks = 60u;

// Exact mirror step tables from area145_14.c (g_AreaColonyMirror*Steps).
constexpr std::array<MirrorStep, 4> kMirror0Steps{{
    {0x00u, 0x05u, 0x01u, 0x00u},
    {0x02u, 0x07u, 0x00u, 0x00u},
    {0x04u, 0x07u, 0x00u, 0x00u},
    {0x06u, 0x05u, 0x02u, 0x00u},
}};

constexpr std::array<MirrorStep, 4> kMirror1Stage1Steps{{
    {0x07u, 0x0Bu, 0x00u, 0x00u},
    {0x01u, 0x02u, 0x00u, 0x00u},
    {0x03u, 0x0Du, 0x00u, 0x00u},
    {0x05u, 0x0Au, 0x02u, 0x00u},
}};

constexpr std::array<MirrorStep, 4> kMirror1OtherSteps{{
    {0x01u, 0x0Au, 0x01u, 0x00u},
    {0x03u, 0x0Du, 0x00u, 0x00u},
    {0x05u, 0x02u, 0x00u, 0x00u},
    {0x07u, 0x0Bu, 0x00u, 0x00u},
}};

constexpr std::array<MirrorStep, 4> kMirror2Stage1Steps{{
    {0x06u, 0x05u, 0x00u, 0x00u},
    {0x00u, 0x02u, 0x02u, 0x00u},
    {0x02u, 0x02u, 0x02u, 0x00u},
    {0x04u, 0x05u, 0x02u, 0x00u},
}};

constexpr std::array<MirrorStep, 4> kMirror2OtherSteps{{
    {0x02u, 0x05u, 0x02u, 0x00u},
    {0x04u, 0x02u, 0x02u, 0x00u},
    {0x06u, 0x02u, 0x02u, 0x00u},
    {0x00u, 0x05u, 0x00u, 0x00u},
}};

LaserResult TraceMirror2(i32 t, u8 stage, u8 mirror2_dir) noexcept {
    const u8 dir = static_cast<u8>(mirror2_dir & kMirrorDirMask);
    const MirrorStep& step = stage == 1u ? kMirror2Stage1Steps[dir] : kMirror2OtherSteps[dir];
    const i32 elapsed = t - kMirror2StartFrame;
    if (std::cmp_less(elapsed, step.duration)) return LaserResult::Tracing;
    return static_cast<LaserResult>(step.next_stage);
}

LaserResult TraceMirror1(i32 t, u8 stage, u8 mirror1_dir, u8 mirror2_dir) noexcept {
    const u8 dir = static_cast<u8>(mirror1_dir & kMirrorDirMask);
    const MirrorStep& step = stage == 1u ? kMirror1Stage1Steps[dir] : kMirror1OtherSteps[dir];
    const i32 elapsed = t - kMirror1StartFrame;
    if (std::cmp_less(elapsed, step.duration) || step.next_stage == 0u) return LaserResult::Tracing;
    return TraceMirror2(elapsed, step.next_stage, mirror2_dir);
}

} // namespace

void FactoryChapter::Reset(FactoryState& state) noexcept {
    state = {};
}

// 1:1 translation of Area_ContainerYardCheckTrigger (area146_13.c).
bool FactoryChapter::CheckContainerYardTrigger(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                               u8 cell_type, i32 x_int, i32 y_int, u8 facing) noexcept {
    if (cell_type != 1u || !ctx.flags.TestEvent(kEventContainerYardReady)) return false;
    const bool in_x = x_int >= kContainerYardMinX && x_int < kContainerYardMinX + kContainerYardSpan;
    const bool in_y = y_int >= kContainerYardMinY && y_int < kContainerYardMinY + kContainerYardSpan;
    const bool valid_facing = facing == domain::scenario::kFacingUpLeft ||
                              facing == domain::scenario::kFacingDownLeft || facing == domain::scenario::kFacingLeft;
    if (!in_x || !in_y || !valid_facing) return false;
    ctx.vars.bytes[0] = 0u;
    state.yard.trigger_activated = true;
    state.yard.event_2c_started = true;
    if (cb.setup_party != nullptr) cb.setup_party(cb.user, 0);
    return true;
}

void FactoryChapter::RotateColonyMirror(FactoryState& state, u8 mirror_index, u8 dir) noexcept {
    const u8 masked = static_cast<u8>(dir & kMirrorDirMask);
    switch (mirror_index) {
    case 0u:
        state.laser.mirror0_dir = masked;
        break;
    case 1u:
        state.laser.mirror1_dir = masked;
        break;
    case 2u:
        state.laser.mirror2_dir = masked;
        break;
    default:
        break;
    }
}

// 1:1 translation of Area_LaserTraceOrigin / Mirror0..2 (area145_14.c).
LaserResult FactoryChapter::TraceColonyLaser(u16 frame, u8 mirror0_dir, u8 mirror1_dir, u8 mirror2_dir) noexcept {
    if (frame < kLaserOriginDelayFrame) return LaserResult::Tracing;
    if (frame >= ColonyLaserState::kMaxTraceFrame) return LaserResult::TimedOut;
    const i32 elapsed = static_cast<i32>(frame) - kMirror1StartFrame;
    const MirrorStep& step = kMirror0Steps[mirror0_dir & kMirrorDirMask];
    if (std::cmp_less(elapsed, step.duration) || step.next_stage == 0u) return LaserResult::Tracing;
    return TraceMirror1(elapsed, step.next_stage, mirror1_dir, mirror2_dir);
}

void FactoryChapter::StartColonyLaser(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    state.laser.firing = true;
    state.laser.trace_frame = 0u;
    ctx.SetEventBoth(cb, kEventColonyCraneActive);
    if (cb.play_se != nullptr) cb.play_se(cb.user, domain::scenario::AreaSe(kSeLaserFire));
}

LaserResult FactoryChapter::StepColonyLaser(FactoryState& state, LateAdultContext& ctx,
                                            const ChapterCallbacks& cb) noexcept {
    if (!state.laser.firing) return LaserResult::Tracing;
    ++state.laser.trace_frame;
    if (state.laser.trace_frame == kLaserOriginDelayFrame && cb.play_se != nullptr) {
        cb.play_se(cb.user, domain::scenario::AreaSe(kSeLaserEmit));
    }
    const LaserResult res = TraceColonyLaser(state.laser.trace_frame, state.laser.mirror0_dir, state.laser.mirror1_dir,
                                             state.laser.mirror2_dir);
    if (res == LaserResult::Tracing) return res;
    state.laser.firing = false;
    ctx.ClearEventBoth(cb, kEventColonyCraneActive);
    if (res == LaserResult::MissOrHit && !ctx.flags.TestEvent(kEventColonyCalibrated)) {
        state.laser.receiver_hit = true;
        state.laser.barrier_cleared = true;
        ctx.SetEventBoth(cb, kEventColonyCalibrated);
        ctx.SetEventBoth(cb, kEventColonyOverride);
        if (cb.play_se != nullptr) {
            cb.play_se(cb.user, domain::scenario::AreaSe(kSeLaserEnd));
            cb.play_se(cb.user, domain::scenario::AreaSe(kSeLaserSolved));
        }
        ctx.EmitAreaChange(cb, kAreaColonyOutside, domain::scenario::TileHalfCoord(kColonySolvedHalfX),
                           domain::scenario::TileCoord(kColonySolvedTileY),
                           domain::scenario::kAreaEntryLoad | domain::scenario::kFacingUpRight);
    } else if (cb.play_se != nullptr) {
        cb.play_se(cb.user, domain::scenario::AreaSe(kSeLaserEnd));
    }
    return res;
}

bool FactoryChapter::HandleAreaEntry(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                     u16 area_id, u8 cell_type) noexcept {
    if (area_id == kAreaContainerYard || area_id == kAreaFactoryOutside || area_id == kAreaFactoryOutsideSecond ||
        area_id == kAreaFactoryBlockRoom || area_id == kAreaColonyOutside) {
        state.entered_factory = true;
        return true;
    }
    if (area_id != domain::scenario::kAreaOasis) return false;
    state.entered_oasis = true;
    if (!ctx.flags.Test(kFlagOasisIntroDone) && cell_type == 0u) {
        ctx.cursor.step = 1;
        ctx.cursor.sub_step = 0u;
        ctx.cursor.timer = 1u;
        ctx.script_active = true;
        if (cb.run_scenario != nullptr) cb.run_scenario(cb.user, 1);
        if (cb.setup_party != nullptr) cb.setup_party(cb.user, 0);
    } else if (!ctx.flags.Test(kFlagOasisSecondDone) && cell_type == 0u) {
        ctx.cursor.step = 2;
        ctx.cursor.sub_step = 0u;
        ctx.cursor.timer = kOasisSecondTimerTicks;
        ctx.area_draw_flags = 0u;
        if (cb.run_scenario != nullptr) cb.run_scenario(cb.user, 2);
        if (cb.setup_party != nullptr) cb.setup_party(cb.user, 2);
    }
    return true;
}

ChapterStatus FactoryChapter::StepOasisArrival(FactoryState& state, LateAdultContext& ctx,
                                               const ChapterCallbacks& cb) noexcept {
    ScenarioBridge bridge{.ctx = &ctx, .cb = &cb};
    domain::scenario::Host host = bridge.MakeHost();
    const domain::scenario::desert_lift::OasisOps ops = ScenarioBridge::MakeOasisOps();
    domain::scenario::desert_lift::StepOasis(host, ops);
    if (ctx.flags.Test(kFlagOasisRestDone) && !ctx.script_active) {
        state.oasis_rest_done = true;
        state.ready_for_dragnier = state.laser.receiver_hit;
        return state.ready_for_dragnier ? ChapterStatus::Advance : ChapterStatus::Running;
    }
    return ChapterStatus::Running;
}

ChapterStatus FactoryChapter::Step(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    if (state.laser.firing) {
        (void)StepColonyLaser(state, ctx, cb);
        return ChapterStatus::Running;
    }
    if (state.entered_oasis && !state.oasis_rest_done) {
        return StepOasisArrival(state, ctx, cb);
    }
    if (state.yard.trigger_activated && state.laser.receiver_hit && state.oasis_rest_done) {
        state.ready_for_dragnier = true;
        return ChapterStatus::Advance;
    }
    return ChapterStatus::Running;
}

} // namespace bof3::story::late_adult
