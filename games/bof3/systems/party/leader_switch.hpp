#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace bof3::party_modes {

struct Offset {
    i32 x, y;
};

enum class SwitchStep : u8 { Gather, SpinDarken, PlaceMembers, SpinRestore, End };

struct Camera {
    f64 x, y;
    i32 height;
};

struct SwitchEffects {
    u32 (*party_size)();
    u32 (*leader_facing)();
    f64 (*leader_x)();
    f64 (*leader_y)();
    i32 (*leader_height)();
    bool (*leader_on_map)();
    u32 (*saved_flags)();
    void (*select_member)(u32 slot);
    void (*select_leader)(bool reset_state);
    u32 (*member_mode)(u32 slot);
    u32 (*member_width)(u32 slot);
    u32 (*member_facing)(u32 slot);
    i32 (*member_tint)(u32 slot);
    i32 (*read_height)(f64 x, f64 y);
    bool (*probe_spot)(f64 x, f64 y, u32 width, i32 height);
    void (*stage_xy)(f64 x, f64 y);
    void (*stage_height)(i32 height);
    f64 (*staged_x)();
    f64 (*staged_y)();
    u32 (*save_and_clear_timer)();
    void (*restore_timer)(u32 saved);
    void (*mark_switching)(u32 slot);
    void (*advance_step)();
    void (*set_step)(u32 step);
    u32 (*spin_leader)(i32 delta);
    u32 (*leader_timer)();
    void (*set_member_tint)(u32 slot, i32 level);
    void (*finish_member)(u32 slot);
    void (*swap_members)(u32 first, u32 second);
    void (*load_member)(u32 slot, u32 saved_flags);
    void (*set_follower_facing)(u32 slot, u32 facing);
    void (*set_member_xy)(u32 slot, f64 x, f64 y);
    void (*set_member_height)(u32 slot, i32 height);
    void (*select_script)(u32 facing);
    Camera (*camera)();
    void (*apply_camera)(u32 speed, f64 target_x, f64 target_y, i32 rise, u32 steps);
    void (*set_leader_timer)(u32 ticks);
    bool (*camera_moving)();
    void (*finish_switch)();
};

// Eight facing directions x two follower positions, in half-cells.
inline constexpr usize kSwitchOffsetCount = 16u;
inline constexpr f64 kCameraStepsPerCell = 8.0;
inline constexpr u32 kFacingMask = 7u;
inline constexpr u32 kOppositeFacingXor = 4u;
inline constexpr u32 kSwitchMemberMode = 3u;
inline constexpr u32 kTintFrameShift = 5u;

inline constexpr std::array<Offset, kSwitchOffsetCount> kDefaultSwitchOffsets{{
    {0, 3},
    {3, 0},
    {-2, 2},
    {1, 4},
    {-3, 0},
    {0, 3},
    {-2, -2},
    {-4, 1},
    {0, -3},
    {-3, 0},
    {2, -2},
    {-1, -4},
    {3, 0},
    {0, -3},
    {2, 2},
    {4, -1},
}};

[[nodiscard]] inline u32 CameraStepsDefault(f64 dx, f64 dy) noexcept {
    const f64 span = std::max(std::fabs(dx), std::fabs(dy));
    return static_cast<u32>(std::floor(span * kCameraStepsPerCell));
}

[[nodiscard]] inline i32 CameraHeightDeltaDefault(i32 rise, u32 steps) noexcept {
    return steps ? rise / static_cast<i32>(steps) : 0;
}

inline bool TestSpot(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step) {
    const i32 value = fx.read_height(x, y);
    const u32 saved = fx.save_and_clear_timer();
    if (fx.probe_spot(x, y, width, value)) return false;
    if (std::abs(fx.leader_height() - value) <= max_step) {
        fx.stage_xy(x, y);
        fx.stage_height(fx.read_height(x, y));
        fx.restore_timer(saved);
        return true;
    }
    return false;
}

inline bool TestPath(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step) {
    const f64 lx = fx.leader_x();
    const f64 ly = fx.leader_y();
    const i32 span_x = static_cast<i32>(std::floor(std::fabs(x - lx) * 2.0));
    const i32 span_y = static_cast<i32>(std::floor(std::fabs(y - ly) * 2.0));
    const i32 dir_x = (std::floor(x) > std::floor(lx)) - (std::floor(x) < std::floor(lx));
    const i32 dir_y = (std::floor(y) > std::floor(ly)) - (std::floor(y) < std::floor(ly));
    for (i32 i = 0; i <= span_x; ++i) {
        const f64 px = fx.leader_x() + dir_x * (i * 0.5);
        const i32 value = fx.read_height(px, y);
        if (std::abs(fx.leader_height() - value) > max_step) return false;
        if (fx.probe_spot(px, y, width, value)) return false;
    }
    for (i32 i = 0; i <= span_y; ++i) {
        const f64 py = fx.leader_y() + dir_y * (i * 0.5);
        const i32 value = fx.read_height(x, py);
        if (std::abs(fx.leader_height() - value) > max_step) return false;
        if (fx.probe_spot(x, py, width, value)) return false;
    }
    return true;
}

// A follower tries its formation offset before falling back to the leader.
// Probe calls can move the selected actor, so read staged coordinates after each call.
[[nodiscard]] inline bool PlaceMember(const std::array<Offset, kSwitchOffsetCount>& offsets, i32 max_step_height,
                                      const SwitchEffects& fx, u32 member, u32 slot, u32 facing) {
    if (!fx.leader_on_map() && slot != 0) {
        const auto off = offsets[(facing & kFacingMask) * 2u + ((slot - 1u) & 1u)];
        if (TestSpot(fx, fx.leader_x() + off.x * 0.5, fx.leader_y() + off.y * 0.5, fx.member_width(member),
                     max_step_height) &&
            TestPath(fx, fx.staged_x(), fx.staged_y(), fx.member_width(member), max_step_height))
            return true;
    }
    return TestSpot(fx, fx.leader_x(), fx.leader_y(), fx.member_width(member), max_step_height);
}

inline void GatherSwitchMembers(const std::array<Offset, kSwitchOffsetCount>& offsets, i32 max_step_height,
                                const SwitchEffects& fx) {
    u32 count = fx.party_size();
    const u32 facing = fx.leader_facing();
    for (u32 i = 0; i < count; ++i) {
        fx.select_member(i);
        const u32 slot = i == 0 ? count - 1 : i - 1;
        if (PlaceMember(offsets, max_step_height, fx, i, slot, facing) && i != 0) fx.mark_switching(i);
        count = fx.party_size();
    }
    fx.select_leader(false);
    for (u32 i = 1; i < fx.party_size(); ++i) {
        if (fx.member_mode(i) == kSwitchMemberMode) {
            fx.advance_step();
            return;
        }
    }
    fx.set_step(static_cast<u32>(SwitchStep::End));
}

inline void SpinDarkenMembers(u32 spin_frames, const SwitchEffects& fx) {
    const u32 frames = fx.spin_leader(1);
    const i32 limit = -static_cast<i32>(frames << kTintFrameShift);
    for (u32 i = 1; i < fx.party_size(); ++i) {
        fx.select_member(i);
        if (fx.member_mode(i) == kSwitchMemberMode && limit < fx.member_tint(i)) fx.set_member_tint(i, limit);
    }
    fx.select_leader(false);
    if (fx.leader_timer() == spin_frames) fx.advance_step();
}

inline void PlaceSwitchMembers(const std::array<Offset, kSwitchOffsetCount>& offsets, i32 max_step_height,
                               u32 spin_frames, u32 camera_speed, u32 (*steps_fn)(f64, f64) noexcept,
                               const SwitchEffects& fx) {
    const u32 saved = fx.saved_flags();
    u32 prev = 0;
    for (u32 i = 1; i < fx.party_size(); ++i) {
        if (fx.member_mode(i) == kSwitchMemberMode) {
            fx.swap_members(prev, i);
            prev = i;
        }
    }
    for (u32 i = 0; i < fx.party_size(); ++i) {
        if (fx.member_mode(i) != kSwitchMemberMode) continue;
        fx.load_member(i, saved);
        if (i != 0) fx.set_follower_facing(i, fx.leader_facing() ^ kOppositeFacingXor);
        (void)PlaceMember(offsets, max_step_height, fx, i, i, fx.member_facing(i));
        const f64 px = fx.staged_x();
        const f64 py = fx.staged_y();
        fx.set_member_xy(i, px, py);
        fx.set_member_height(i, fx.read_height(px, py));
        fx.select_script(fx.member_facing(i));
    }
    fx.select_leader(true);
    const auto cam = fx.camera();
    const f64 lx = fx.leader_x();
    const f64 ly = fx.leader_y();
    fx.apply_camera(camera_speed, lx, ly, fx.leader_height() - cam.height, steps_fn(cam.x - lx, cam.y - ly));
    fx.set_leader_timer(spin_frames);
    fx.advance_step();
}

inline void SpinRestoreMembers(const SwitchEffects& fx) {
    const u32 level = fx.spin_leader(-1);
    const i32 tint = -static_cast<i32>(level << kTintFrameShift);
    for (u32 i = 1; i < fx.party_size(); ++i) {
        fx.select_member(i);
        if (fx.member_mode(i) == kSwitchMemberMode) fx.set_member_tint(i, tint);
    }
    fx.select_leader(true);
    if (fx.leader_timer() == 0) {
        for (u32 i = 1; i < fx.party_size(); ++i) {
            fx.select_member(i);
            if (fx.member_mode(i) == kSwitchMemberMode) fx.finish_member(i);
        }
        fx.select_leader(false);
        fx.advance_step();
    }
}

} // namespace bof3::party_modes
