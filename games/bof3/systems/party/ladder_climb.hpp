#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/party/ladder_transit.hpp>

namespace bof3::party_ladder {

enum class ClimbStep : u8 { Grab, Mount, Ladder, Dismount };
enum class MountPhase : u8 { ApproachBegin, Approach, Turn, TurnWait, Lower };
enum class DismountPhase : u8 { Begin, Rise, ExitBegin, Exit };
enum class ClimbInput : u8 { None, Up, Down, JumpOff };
enum class ClimbMode : u8 { Leader, Follower };

struct FollowerGuide {
    bool target_climbing{};
    i32 target_height{}, self_height{};
};

struct ClimbEffects {
    Facing (*facing)();
    void (*flip_facing)();
    u32 (*span)();
    bool (*leader)(), (*can_scroll)(), (*anim_frame_due)();
    u32 (*timer)(), (*set_timer)(u32);
    u32 (*counter)(), (*set_counter)(u32);
    i32 (*height)(), (*set_height)(i32), (*shift_height)(i32);
    i32 (*floor_height)(), (*ahead_height)(), (*grip)(), (*rise_step)();
    void (*set_step)(ClimbStep), (*set_phase)(u32);
    u32 (*prepare_walk)(u32 rate);
    void (*move)(), (*request_anim)(u32), (*select_anim)(u32);
    void (*anim_loop)();
    bool (*anim_step_once)();
    void (*clear_palette)(), (*restore_palette)();
    void (*scroll_advance)(i32), (*scroll_walk)();
    void (*finish_exit)(), (*leave_bottom)(), (*begin_jump_fall)(i32 gravity);
    ClimbInput (*leader_input)();
    FollowerGuide (*follower_guide)();
};

[[nodiscard]] ClimbInput FollowerActionStep(const Rules& rule, FollowerGuide guide) noexcept;
void GrabStep(Rules rule, const ClimbEffects& fx);
void MountApproachBeginStep(const Rules& rule, const ClimbEffects& fx);
bool MountApproachStep(Rules rule, const ClimbEffects& fx);
bool MountTurnStep(Rules rule, const ClimbEffects& fx);
bool MountTurnWaitStep(Rules rule, const ClimbEffects& fx);
bool MountLowerStep(Rules rule, const ClimbEffects& fx);
void DismountBeginStep(Rules rule, const ClimbEffects& fx);
bool DismountRiseStep(Rules rule, const ClimbEffects& fx);
bool DismountExitBeginStep(const Rules& rule, const ClimbEffects& fx);
bool DismountExitStep(Rules, const ClimbEffects& fx);
void ClimbUpStep(Rules rule, const ClimbEffects& fx);
void ClimbDownStep(const Rules& rule, const ClimbEffects& fx);
void JumpOffStep(Rules rule, const ClimbEffects& fx);

} // namespace bof3::party_ladder
