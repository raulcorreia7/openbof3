#include <bof3/compat/epilogue_state.hpp>
#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <initializer_list>

#ifdef COMPAT_NATIVE_EPILOGUE_STATE
  #include "session_chapter.h"

extern "C" bof3::i32 compat_check_chapters(void);

ChapterStart session_chapter_start(bof3::u32 chapter, bof3::i32 advance) {
    return bof3::transition::chapter_start({}, chapter, advance != 0);
}
#endif

namespace {
using namespace bof3::compat;
} // namespace

bool check_epilogue_state() {
    for (bof3::u32 cur : {0u, 1u, 15u, 16u, 19u, 255u}) {
        for (bof3::u32 lim : {0u, 1u, 15u, 17u, 19u, 255u}) {
            const auto expected = portable_is_scenario_at_most(static_cast<bof3::u8>(cur), static_cast<bof3::u8>(lim));
            if (is_scenario_at_most(static_cast<bof3::u8>(cur), static_cast<bof3::u8>(lim)) != expected) return false;
        }
    }

    // Return point boundary around 0x107fff / 0x108000, area 187 (Adult Camp), cell 0xA1, flag 119.
    if (!test_return_point(10, 0x40, 1, 0xa1, 0x50000, 0x108000, true, 45, 0x200000, 0x300000, true).triggered)
        return false;
    if (test_return_point(187, 0x40, 1, 0xa1, 0x50000, 0x108000, true, 45, 0x200000, 0x300000, true).triggered)
        return false;
    if (test_return_point(10, 0x40, 1, 0xa1, 0x50000, 0x107fff, true, 45, 0x200000, 0x300000, true).triggered)
        return false;

    if (step_toggle_lock(0, true) != ToggleLockResult{0, true, false}) return false;
    if (step_toggle_lock(5, true) != ToggleLockResult{4, false, true}) return false;

    constexpr std::array chapters{16u, 17u, 18u, 19u};
    const bool triggers_clear = std::ranges::all_of(chapters, [](bof3::u32 ch) {
        return epilogue_trigger(ch, false, 0x100000, 0x200000) == 0 &&
               epilogue_trigger(ch, true, 0x100000, 0x200000) == 0;
    });

#ifdef COMPAT_NATIVE_EPILOGUE_STATE
    if (!triggers_clear || !compat_check_chapters()) return false;
    using Flow = bof3::ChapterFlow;
    constexpr Flow custom{
        [](bof3::u32 chapter, Flow::Route) noexcept { return Flow::Opening{chapter + 1000, 3, 5, 120, 9}; }};
    const auto opening = bof3::transition::chapter_start(custom, 15, true);
    if (opening.chapter != 1015 || opening.scene != 3 || opening.step != 5 || opening.timer != 120 ||
        opening.local_flags != 9 || session_chapter_start(15, 1).chapter != 17)
        return false;
    for (bof3::u32 slot = 0; slot < 4u; ++slot) {
        const auto selector = static_cast<bof3::u8>(slot << 2);
        for (bof3::u8 cur : {bof3::u8{0}, bof3::u8{7}, bof3::u8{255}}) {
            for (bof3::u8 exp : {bof3::u8{0}, bof3::u8{7}, bof3::u8{255}}) {
                if ((compat_script_var_eq_slot(slot, cur, exp) != 0) != portable_is_script_var_equal(cur, exp))
                    return false;
                if (compat_script_var_is_equal(selector, cur, exp) != portable_script_var_is_equal_op(cur, exp))
                    return false;
            }
            bof3::u32 out_slot = 99u;
            if (compat_script_var_set(selector, cur, &out_slot) != cur || out_slot != slot) return false;
            if (compat_script_var_inc(selector, cur, &out_slot) != static_cast<bof3::u8>(cur + 1u) || out_slot != slot)
                return false;
        }
    }
    if (compat_test_never() != 0) return false;
    for (bof3::u8 f : {bof3::u8{0x00}, bof3::u8{0x15}, bof3::u8{0x80}}) {
        if (compat_request_chapter_advance(f) != static_cast<bof3::u8>(f | 0x80u)) return false;
    }
    for (bof3::u32 area : {10u, 187u}) {
        for (bof3::u8 req : {bof3::u8{0}, bof3::u8{0x40}}) {
            for (bof3::u32 room : {0u, 1u}) {
                for (bof3::u8 code : {bof3::u8{0}, bof3::u8{0xa1}}) {
                    for (bof3::i32 cy : {0x107fff, 0x108000}) {
                        for (bool ev : {false, true}) {
                            if (test_return_point(area, req, room, code, 0x50000, cy, ev, 45, 0x100000, 0x200000,
                                                  true) != portable_test_return_point(area, req, room, code, 0x50000,
                                                                                      cy, ev, 45, 0x100000, 0x200000,
                                                                                      true))
                                return false;
                        }
                    }
                }
            }
        }
    }
    for (bof3::u8 t : {bof3::u8{0}, bof3::u8{1}, bof3::u8{30}}) {
        for (bool f : {false, true}) {
            if (step_toggle_lock(t, f) != portable_step_toggle_lock(t, f)) return false;
        }
    }
    std::puts("Matched native SCENA16-19 triggers and RW-04/RW-06 progress/return/lock primitives");
    return true;
#else
    return triggers_clear;
#endif
}
