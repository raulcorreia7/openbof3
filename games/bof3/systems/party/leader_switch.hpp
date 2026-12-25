#pragma once

#include <bof3/assets/schema/types.hpp>

#include <array>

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

[[nodiscard]] u32 CameraStepsDefault(f64 dx, f64 dy) noexcept;
[[nodiscard]] i32 CameraHeightDeltaDefault(i32 rise, u32 steps) noexcept;
bool TestSpot(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step);
bool TestPath(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step);
[[nodiscard]] bool PlaceMember(const std::array<Offset, kSwitchOffsetCount>& offsets, i32 max_step_height,
                               const SwitchEffects& fx, u32 member, u32 slot, u32 facing);
void GatherSwitchMembers(const std::array<Offset, kSwitchOffsetCount>& offsets, i32 max_step_height,
                         const SwitchEffects& fx);
void SpinDarkenMembers(u32 spin_frames, const SwitchEffects& fx);
void PlaceSwitchMembers(const std::array<Offset, kSwitchOffsetCount>& offsets, i32 max_step_height, u32 spin_frames,
                        u32 camera_speed, u32 (*steps_fn)(f64, f64) noexcept, const SwitchEffects& fx);
void SpinRestoreMembers(const SwitchEffects& fx);

} // namespace bof3::party_modes
