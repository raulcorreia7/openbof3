#pragma once

#include <bof3/types.hpp>

namespace bof3::compat {

// Portable equivalents of RW-04/RW-06 core scenario progress, script variable, return-point, lock-toggle,
// and SCENA16-SCENA19 no-op step/arrive guards.

struct ReturnPointResult {
    bool triggered = false;
    u32 area_id = 0;
    i32 x = 0;
    i32 y = 0;
    bool pending_after = false;
    bool event119_after = false;

    constexpr bool operator==(const ReturnPointResult&) const noexcept = default;
};

struct ToggleLockResult {
    u8 timer_after = 0;
    bool cleared_actor = false;
    bool flag28_after = false;

    constexpr bool operator==(const ToggleLockResult&) const noexcept = default;
};

constexpr bool portable_is_scenario_at_most(u8 current_scenario, u8 limit) noexcept {
    return current_scenario <= limit;
}

constexpr bool portable_is_script_var_equal(u8 current_value, u8 expected) noexcept {
    return current_value == expected;
}

constexpr u32 portable_script_var_index(u8 selector) noexcept {
    return (selector & 0x0cu) >> 2;
}

constexpr i32 portable_script_var_is_equal_op(u8 current_value, u8 expected) noexcept {
    return current_value == expected ? 1 : -1;
}

constexpr ReturnPointResult portable_test_return_point(u32 area_id, u8 request_flags, u32 room, u8 cell_code,
                                                       i32 candidate_x, i32 candidate_y, bool event119, u32 ret_area,
                                                       i32 ret_x, i32 ret_y, bool pending_before) noexcept {
    (void)candidate_x;
    if (area_id != 187u && request_flags == 0x40u && room == 1u && cell_code == 0xa1u && candidate_y > 0x107fff &&
        event119) {
        return {true, ret_area, ret_x, ret_y, false, false};
    }
    return {false, 0u, 0, 0, pending_before, event119};
}

constexpr ToggleLockResult portable_step_toggle_lock(u8 timer, bool flag28_before) noexcept {
    if (timer == 0u) return {0u, true, false};
    return {static_cast<u8>(timer - 1u), false, flag28_before};
}

constexpr i32 portable_epilogue_trigger(u32 chapter, bool is_arrive, i32 x, i32 y) noexcept {
    (void)chapter;
    (void)is_arrive;
    (void)x;
    (void)y;
    return 0;
}

#ifdef COMPAT_NATIVE_EPILOGUE_STATE
extern "C" {
struct compat_return_point_result {
    i32 triggered;
    u32 area_id;
    i32 x;
    i32 y;
    i32 pending_after;
    i32 event119_after;
};

struct compat_toggle_lock_result {
    u8 timer_after;
    i32 cleared_actor;
    i32 flag28_after;
};

i32 compat_is_scenario_at_most(u8 current_scenario, u8 limit);
i32 compat_script_var_eq_slot(u32 slot, u8 current_value, u8 expected);
u8 compat_script_var_set(u8 selector, u8 value, u32* out_slot);
i32 compat_script_var_is_equal(u8 selector, u8 current_value, u8 expected);
u8 compat_script_var_inc(u8 selector, u8 current_value, u32* out_slot);
i32 compat_test_never(void);
u8 compat_request_chapter_advance(u8 flags_before);
struct compat_return_point_result compat_test_return_point(u32 area_id, u8 request_flags, u32 room, u8 cell_code,
                                                           i32 candidate_x, i32 candidate_y, i32 event119, u32 ret_area,
                                                           i32 ret_x, i32 ret_y, i32 pending_before);
struct compat_toggle_lock_result compat_step_toggle_lock(u8 timer, i32 flag28_before);
i32 compat_epilogue_trigger(u32 chapter, i32 is_arrive, i32 x, i32 y);
}

inline bool is_scenario_at_most(u8 current_scenario, u8 limit) noexcept {
    return compat_is_scenario_at_most(current_scenario, limit) != 0;
}

inline ReturnPointResult test_return_point(u32 area_id, u8 request_flags, u32 room, u8 cell_code, i32 candidate_x,
                                           i32 candidate_y, bool event119, u32 ret_area, i32 ret_x, i32 ret_y,
                                           bool pending_before) noexcept {
    const auto r = compat_test_return_point(area_id, request_flags, room, cell_code, candidate_x, candidate_y,
                                            event119 ? 1 : 0, ret_area, ret_x, ret_y, pending_before ? 1 : 0);
    return {r.triggered != 0, r.area_id, r.x, r.y, r.pending_after != 0, r.event119_after != 0};
}

inline ToggleLockResult step_toggle_lock(u8 timer, bool flag28_before) noexcept {
    const auto r = compat_step_toggle_lock(timer, flag28_before ? 1 : 0);
    return {r.timer_after, r.cleared_actor != 0, r.flag28_after != 0};
}

inline i32 epilogue_trigger(u32 chapter, bool is_arrive, i32 x, i32 y) noexcept {
    return compat_epilogue_trigger(chapter, is_arrive ? 1 : 0, x, y);
}
#else
constexpr bool is_scenario_at_most(u8 current_scenario, u8 limit) noexcept {
    return portable_is_scenario_at_most(current_scenario, limit);
}
constexpr ReturnPointResult test_return_point(u32 area_id, u8 request_flags, u32 room, u8 cell_code, i32 candidate_x,
                                              i32 candidate_y, bool event119, u32 ret_area, i32 ret_x, i32 ret_y,
                                              bool pending_before) noexcept {
    return portable_test_return_point(area_id, request_flags, room, cell_code, candidate_x, candidate_y, event119,
                                      ret_area, ret_x, ret_y, pending_before);
}
constexpr ToggleLockResult step_toggle_lock(u8 timer, bool flag28_before) noexcept {
    return portable_step_toggle_lock(timer, flag28_before);
}
constexpr i32 epilogue_trigger(u32 chapter, bool is_arrive, i32 x, i32 y) noexcept {
    return portable_epilogue_trigger(chapter, is_arrive, x, y);
}
#endif

} // namespace bof3::compat
