#pragma once

#include <cstdint>

namespace bof3::compat {

// Portable equivalents of RW-04/RW-06 core scenario progress, script variable, return-point, lock-toggle,
// and SCENA16-SCENA19 no-op step/arrive guards.

struct ReturnPointResult {
    bool triggered = false;
    unsigned area_id = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool pending_after = false;
    bool event119_after = false;

    constexpr bool operator==(const ReturnPointResult&) const noexcept = default;
};

struct ToggleLockResult {
    std::uint8_t timer_after = 0;
    bool cleared_actor = false;
    bool flag28_after = false;

    constexpr bool operator==(const ToggleLockResult&) const noexcept = default;
};

constexpr bool portable_is_scenario_at_most(std::uint8_t current_scenario, std::uint8_t limit) noexcept {
    return current_scenario <= limit;
}

constexpr bool portable_is_script_var_equal(std::uint8_t current_value, std::uint8_t expected) noexcept {
    return current_value == expected;
}

constexpr unsigned portable_script_var_index(std::uint8_t selector) noexcept {
    return (selector & 0x0cu) >> 2;
}

constexpr int portable_script_var_is_equal_op(std::uint8_t current_value, std::uint8_t expected) noexcept {
    return current_value == expected ? 1 : -1;
}

constexpr ReturnPointResult portable_test_return_point(unsigned area_id, std::uint8_t request_flags, unsigned room,
                                                       std::uint8_t cell_code, std::int32_t candidate_x,
                                                       std::int32_t candidate_y, bool event119, unsigned ret_area,
                                                       std::int32_t ret_x, std::int32_t ret_y,
                                                       bool pending_before) noexcept {
    (void)candidate_x;
    if (area_id != 187u && request_flags == 0x40u && room == 1u && cell_code == 0xa1u && candidate_y > 0x107fff &&
        event119) {
        return {true, ret_area, ret_x, ret_y, false, false};
    }
    return {false, 0u, 0, 0, pending_before, event119};
}

constexpr ToggleLockResult portable_step_toggle_lock(std::uint8_t timer, bool flag28_before) noexcept {
    if (timer == 0u) return {0u, true, false};
    return {static_cast<std::uint8_t>(timer - 1u), false, flag28_before};
}

constexpr int portable_epilogue_trigger(unsigned chapter, bool is_arrive, std::int32_t x, std::int32_t y) noexcept {
    (void)chapter;
    (void)is_arrive;
    (void)x;
    (void)y;
    return 0;
}

#ifdef BOF3_NATIVE_EPILOGUE_STATE
extern "C" {
struct bof3_return_point_result {
    int triggered;
    unsigned area_id;
    std::int32_t x;
    std::int32_t y;
    int pending_after;
    int event119_after;
};

struct bof3_toggle_lock_result {
    std::uint8_t timer_after;
    int cleared_actor;
    int flag28_after;
};

int bof3_compat_is_scenario_at_most(std::uint8_t current_scenario, std::uint8_t limit);
int bof3_compat_script_var_eq_slot(unsigned slot, std::uint8_t current_value, std::uint8_t expected);
std::uint8_t bof3_compat_script_var_set(std::uint8_t selector, std::uint8_t value, unsigned* out_slot);
int bof3_compat_script_var_is_equal(std::uint8_t selector, std::uint8_t current_value, std::uint8_t expected);
std::uint8_t bof3_compat_script_var_inc(std::uint8_t selector, std::uint8_t current_value, unsigned* out_slot);
int bof3_compat_test_never(void);
std::uint8_t bof3_compat_request_chapter_advance(std::uint8_t flags_before);
struct bof3_return_point_result bof3_compat_test_return_point(unsigned area_id, std::uint8_t request_flags,
                                                              unsigned room, std::uint8_t cell_code,
                                                              std::int32_t candidate_x, std::int32_t candidate_y,
                                                              int event119, unsigned ret_area, std::int32_t ret_x,
                                                              std::int32_t ret_y, int pending_before);
struct bof3_toggle_lock_result bof3_compat_step_toggle_lock(std::uint8_t timer, int flag28_before);
int bof3_compat_epilogue_trigger(unsigned chapter, int is_arrive, std::int32_t x, std::int32_t y);
}

inline bool is_scenario_at_most(std::uint8_t current_scenario, std::uint8_t limit) noexcept {
    return bof3_compat_is_scenario_at_most(current_scenario, limit) != 0;
}

inline ReturnPointResult test_return_point(unsigned area_id, std::uint8_t request_flags, unsigned room,
                                           std::uint8_t cell_code, std::int32_t candidate_x, std::int32_t candidate_y,
                                           bool event119, unsigned ret_area, std::int32_t ret_x, std::int32_t ret_y,
                                           bool pending_before) noexcept {
    const auto r = bof3_compat_test_return_point(area_id, request_flags, room, cell_code, candidate_x, candidate_y,
                                                 event119 ? 1 : 0, ret_area, ret_x, ret_y, pending_before ? 1 : 0);
    return {r.triggered != 0, r.area_id, r.x, r.y, r.pending_after != 0, r.event119_after != 0};
}

inline ToggleLockResult step_toggle_lock(std::uint8_t timer, bool flag28_before) noexcept {
    const auto r = bof3_compat_step_toggle_lock(timer, flag28_before ? 1 : 0);
    return {r.timer_after, r.cleared_actor != 0, r.flag28_after != 0};
}

inline int epilogue_trigger(unsigned chapter, bool is_arrive, std::int32_t x, std::int32_t y) noexcept {
    return bof3_compat_epilogue_trigger(chapter, is_arrive ? 1 : 0, x, y);
}
#else
constexpr bool is_scenario_at_most(std::uint8_t current_scenario, std::uint8_t limit) noexcept {
    return portable_is_scenario_at_most(current_scenario, limit);
}
constexpr ReturnPointResult test_return_point(unsigned area_id, std::uint8_t request_flags, unsigned room,
                                              std::uint8_t cell_code, std::int32_t candidate_x,
                                              std::int32_t candidate_y, bool event119, unsigned ret_area,
                                              std::int32_t ret_x, std::int32_t ret_y, bool pending_before) noexcept {
    return portable_test_return_point(area_id, request_flags, room, cell_code, candidate_x, candidate_y, event119,
                                      ret_area, ret_x, ret_y, pending_before);
}
constexpr ToggleLockResult step_toggle_lock(std::uint8_t timer, bool flag28_before) noexcept {
    return portable_step_toggle_lock(timer, flag28_before);
}
constexpr int epilogue_trigger(unsigned chapter, bool is_arrive, std::int32_t x, std::int32_t y) noexcept {
    return portable_epilogue_trigger(chapter, is_arrive, x, y);
}
#endif

} // namespace bof3::compat
