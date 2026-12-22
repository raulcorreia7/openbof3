#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::chapter_stub {

inline constexpr u8 kDebugActorType = 0x2Fu;

using Callback = void (*)();

struct StubHost {
    void* user{};
    Cursor* cursor{};
    void (*dispatch_frame)(void* user, u8 index){};
    void (*dispatch_state)(void* user, i8 step){};
    void (*dispatch_actor)(void* user, void* entity, u8 index){};
    void (*load_party_archives)(void* user, u8 a, u8 b, u8 c, i32 mode){};
    void (*set_party_size)(void* user, u8 size){};
    void (*member_join)(void* user, u8 char_id){};
};

inline void run_frame(StubHost& h) noexcept {
    h.dispatch_frame(h.user, h.cursor->mode);
}

inline void select_mode_enter_area(StubHost& h) noexcept {
    h.cursor->mode = 1u;
}

inline void mode_enter_area(StubHost& h) noexcept {
    h.cursor->mode = 2u;
}

inline void mode_run(StubHost& h) noexcept {
    h.dispatch_state(h.user, h.cursor->step);
}

inline void set_party_young_trio(StubHost& h) noexcept {
    h.load_party_archives(h.user, kCharRyuYoung, 1u, kCharRei, 0);
    h.set_party_size(h.user, 0u);
    h.member_join(h.user, kCharRyuYoung);
    h.member_join(h.user, 1u);
    h.member_join(h.user, kCharRei);
}

inline i8 test_trigger_none(i32 /*x*/, i32 /*y*/) noexcept {
    return 0;
}

inline void try_debug_spawn(u16 pressed, u8 (*find_free)(void*), void (*mark_spawned)(void*, u8, u8),
                            void* user) noexcept {
    if ((pressed & kPadR1) == 0u) {
        return;
    }
    const u8 slot = find_free(user);
    if (slot != kSlotNone) {
        mark_spawned(user, slot, kDebugActorType);
    }
}

} // namespace bof3::domain::scenario::chapter_stub
