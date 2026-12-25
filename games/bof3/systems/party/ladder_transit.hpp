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

void AscendStep(Rules rule, Up step, const TransitEffects& fx);
void DescendEntryStep(Down step, const TransitEffects& fx);
void DescendTravelStep(Rules rule, Down step, const TransitEffects& fx);
void DescendStep(const Rules& rule, Down step, const TransitEffects& fx);

} // namespace bof3::party_ladder
