#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/walk_step.hpp>

namespace bof3::party_ladder {

using Facing = WalkStep::Facing;

enum class Up : u8 { Grab, Leave, Enter, Fade, Climb, Rise, ExitBegin, Exit };
enum class Down : u8 { Begin, Approach, Turn, Wait, Lower, Leave, Enter, Fade, Descend, Dismount };

struct Rules {
    static constexpr i32 kDefaultStep = 16;
    static constexpr i32 kDefaultSpan = 512;
    static constexpr i32 kDefaultFade = 8;
    static constexpr u32 kDefaultReach = 32u;
    static constexpr u32 kDefaultFrames = 4u;
    static constexpr i32 kDefaultFollowGap = 128;
    static constexpr i32 kDefaultJumpGravity = -8;
    static constexpr u32 kDefaultTurnFrames = 4u;
    static constexpr u32 kDefaultWalkAnimOffset = 8u;
    static constexpr u32 kDefaultGrabLeftAnim = 0x3Cu;
    static constexpr u32 kDefaultGrabRightAnim = 0x3Du;
    static constexpr u32 kDefaultDismountLeftAnim = 0x37u;
    static constexpr u32 kDefaultDismountRightAnim = 0x34u;
    static constexpr u32 kDefaultTurnLeftAnim = 0x3Eu;
    static constexpr u32 kDefaultTurnRightAnim = 0x3Fu;
    static constexpr u32 kDefaultJumpRightAnim = 0x3Au;
    static constexpr u32 kDefaultJumpLeftAnim = 0x3Bu;

    i32 step{kDefaultStep}, span{kDefaultSpan}, fade{kDefaultFade};
    u32 reach{kDefaultReach}, frame_ticks{2}, frames{kDefaultFrames};
    i32 follow_gap{kDefaultFollowGap}, jump_gravity{kDefaultJumpGravity};
    u32 turn_frames{kDefaultTurnFrames}, walk_anim_offset{kDefaultWalkAnimOffset};
    u32 grab_left_anim{kDefaultGrabLeftAnim}, grab_right_anim{kDefaultGrabRightAnim};
    u32 dismount_left_anim{kDefaultDismountLeftAnim}, dismount_right_anim{kDefaultDismountRightAnim};
    u32 turn_left_anim{kDefaultTurnLeftAnim}, turn_right_anim{kDefaultTurnRightAnim};
    u32 jump_right_anim{kDefaultJumpRightAnim}, jump_left_anim{kDefaultJumpLeftAnim};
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

inline void AscendStep(Rules rule, Up step, const TransitEffects& fx) {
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

inline void DescendEntryStep(Down step, const TransitEffects& fx) {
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

inline void DescendTravelStep(Rules rule, Down step, const TransitEffects& fx) {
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

inline void DescendStep(const Rules& rule, Down step, const TransitEffects& fx) {
    if (step <= Down::Lower) {
        DescendEntryStep(step, fx);
        return;
    }
    DescendTravelStep(rule, step, fx);
}

} // namespace bof3::party_ladder
