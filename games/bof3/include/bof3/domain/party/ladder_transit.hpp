#pragma once

#include <bof3/types.hpp>
#include <bof3/walk_step.hpp>

namespace bof3::party_ladder {

using Facing = WalkStep::Facing;

enum class Up : u8 { Grab, Leave, Enter, Fade, Climb, Rise, ExitBegin, Exit };
enum class Down : u8 { Begin, Approach, Turn, Wait, Lower, Leave, Enter, Fade, Descend, Dismount };

struct Rules {
    i32 step{16}, span{512}, fade{8};
    u32 reach{32}, frame_ticks{2}, frames{4};
    i32 follow_gap{128}, jump_gravity{-8};
    u32 turn_frames{4}, walk_anim_offset{8};
    u32 grab_left_anim{0x3Cu}, grab_right_anim{0x3Du};
    u32 dismount_left_anim{0x37u}, dismount_right_anim{0x34u};
    u32 turn_left_anim{0x3Eu}, turn_right_anim{0x3Fu};
    u32 jump_right_anim{0x3Au}, jump_left_anim{0x3Bu};
};

struct TransitEffects {
    void (*advance)(), (*select)(u32), (*animate)(), (*change_area)();
    i32 (*shift)(i32), (*floor)(), (*target)(), (*grip)(), (*fade)(i32);
    void (*place)(i32 down, i32 height, u32 reach), (*grab)(), (*rise_begin)(), (*clear_entry)();
    i32 (*rise)(), (*exit_begin)(), (*exit)();
    void (*begin)();
    i32 (*approach)(), (*turn)(), (*wait)(), (*lower)();
    void (*touch)(i32 floor, u32 ticks);
    i32 (*frame_due)();
    u32 (*pose)();
    void (*delay)(u32), (*release)();
};

inline void ascend_step(Rules rule, Up step, const TransitEffects& fx) {
    switch (step) {
    case Up::Grab:
        fx.grab();
        fx.advance();
        break;
    case Up::Leave: {
        const i32 z = fx.shift(rule.step);
        if (z > fx.floor() + rule.span) fx.change_area();
        fx.animate();
        break;
    }
    case Up::Enter:
        fx.place(false, fx.floor() - rule.span, rule.reach);
        break;
    case Up::Fade:
        if (fx.fade(rule.fade)) fx.advance();
        break;
    case Up::Climb: {
        const i32 z = fx.shift(rule.step);
        const i32 floor = fx.target();
        if (z >= floor - fx.grip()) {
            fx.rise_begin();
            fx.advance();
        } else
            fx.animate();
        break;
    }
    case Up::Rise:
        if (fx.rise()) fx.advance();
        break;
    case Up::ExitBegin:
        if (fx.exit_begin()) fx.advance();
        break;
    case Up::Exit:
        if (fx.exit()) fx.clear_entry();
        break;
    }
}

inline void descend_entry_step(Down step, const TransitEffects& fx) {
    const auto select = [&](Down next) { fx.select(static_cast<u32>(next)); };
    switch (step) {
    case Down::Begin:
        fx.begin();
        select(Down::Approach);
        break;
    case Down::Approach:
        if (fx.approach()) select(Down::Turn);
        break;
    case Down::Turn:
        if (fx.turn()) select(Down::Wait);
        break;
    case Down::Wait:
        if (fx.wait()) select(Down::Lower);
        break;
    case Down::Lower:
        if (fx.lower()) select(Down::Leave);
        break;
    default:
        break;
    }
}

inline void descend_travel_step(Rules rule, Down step, const TransitEffects& fx) {
    switch (step) {
    case Down::Leave: {
        const i32 z = fx.shift(-rule.step);
        if (z < fx.target() - rule.span) fx.change_area();
        fx.animate();
        break;
    }
    case Down::Enter:
        fx.place(true, fx.floor() + rule.span, 0);
        break;
    case Down::Fade:
        if (fx.fade(rule.fade)) fx.advance();
        break;
    case Down::Descend: {
        const i32 z = fx.shift(-rule.step);
        // The first sample tests contact. The second samples the live landing position.
        if (z < fx.floor()) {
            fx.touch(fx.floor(), rule.frame_ticks);
            fx.select(static_cast<u32>(Down::Dismount));
        }
        fx.animate();
        break;
    }
    case Down::Dismount:
        if (!fx.frame_due()) break;
        if (fx.pose() == rule.frames) {
            fx.clear_entry();
            fx.release();
        } else
            fx.delay(rule.frame_ticks);
        break;
    default:
        break;
    }
}

inline void descend_step(const Rules& rule, Down step, const TransitEffects& fx) {
    if (step <= Down::Lower) {
        descend_entry_step(step, fx);
        return;
    }
    descend_travel_step(rule, step, fx);
}

} // namespace bof3::party_ladder
