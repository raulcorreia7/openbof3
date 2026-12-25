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

[[nodiscard]] inline ClimbInput FollowerActionStep(const Rules& rule, FollowerGuide guide) noexcept {
    if (guide.target_climbing) {
        const auto diff = static_cast<i64>(guide.self_height) - guide.target_height;
        const auto gap = diff < 0 ? -diff : diff;
        if (gap <= rule.follow_gap) return ClimbInput::None;
        return guide.target_height < guide.self_height ? ClimbInput::Down : ClimbInput::Up;
    }
    return guide.target_height < guide.self_height ? ClimbInput::JumpOff : ClimbInput::Up;
}

inline void GrabStep(Rules rule, const ClimbEffects& fx) {
    fx.request_anim(fx.facing() == Facing::West ? rule.grab_left_anim : rule.grab_right_anim);
}

inline void MountApproachBeginStep(const Rules& rule, const ClimbEffects& fx) {
    const u32 base = fx.prepare_walk(fx.span() + 2u);
    const u32 total = fx.set_timer((base * 2u) * (fx.span() + 1u));
    (void)fx.set_counter(total >> 1u);
    fx.request_anim(static_cast<u32>(fx.facing()) + rule.walk_anim_offset);
    fx.move();
    (void)fx.set_timer(fx.timer() - 1u);
}

inline bool MountApproachStep(Rules rule, const ClimbEffects& fx) {
    const u32 frames = fx.timer();
    bool ended = false;
    if (frames != 0u) {
        (void)fx.set_timer(frames - 1u);
        fx.move();
        if (fx.timer() == fx.counter()) fx.clear_palette();
    } else {
        ended = true;
        fx.request_anim(static_cast<u32>(fx.facing()));
        (void)fx.set_counter(rule.turn_frames);
    }
    fx.anim_loop();
    return ended;
}

inline bool MountTurnStep(Rules rule, const ClimbEffects& fx) {
    const u32 frames = fx.set_counter(fx.counter() - 1u);
    if (frames == 0u) {
        fx.request_anim(fx.facing() == Facing::East ? rule.dismount_left_anim : rule.dismount_right_anim);
        fx.flip_facing();
        return true;
    }
    static constexpr u32 kEastTurnAnimBase = 7u;
    if (fx.facing() == Facing::East)
        fx.request_anim(kEastTurnAnimBase - frames);
    else
        fx.request_anim(frames + 1u);
    (void)fx.set_timer(1u);
    return false;
}

inline bool MountTurnWaitStep(Rules rule, const ClimbEffects& fx) {
    if (!fx.anim_step_once()) return false;
    fx.request_anim(fx.facing() == Facing::West ? rule.turn_left_anim : rule.turn_right_anim);
    return true;
}

inline bool MountLowerStep(Rules rule, const ClimbEffects& fx) {
    const i32 z = fx.height();
    const i32 ground = fx.ahead_height();
    const i32 hold = fx.grip();
    bool landed = false;
    if (ground - hold < z) {
        (void)fx.shift_height(-fx.rise_step());
    } else {
        // Re-sample ahead height on contact to match live terrain reads.
        const i32 target = fx.ahead_height();
        (void)fx.set_height(target - fx.grip());
        fx.request_anim(fx.facing() == Facing::West ? rule.grab_left_anim : rule.grab_right_anim);
        landed = true;
    }
    if (fx.leader() && fx.can_scroll()) fx.scroll_advance(fx.height());
    if (fx.anim_frame_due()) (void)fx.anim_step_once();
    return landed;
}

inline void DismountBeginStep(Rules rule, const ClimbEffects& fx) {
    fx.clear_palette();
    fx.request_anim(fx.facing() == Facing::West ? rule.dismount_left_anim : rule.dismount_right_anim);
}

inline bool DismountRiseStep(Rules rule, const ClimbEffects& fx) {
    bool done = false;
    if (fx.height() < fx.ahead_height()) {
        (void)fx.shift_height(fx.rise_step());
    } else {
        (void)fx.set_height(fx.ahead_height());
        fx.request_anim(fx.facing() == Facing::West ? rule.turn_left_anim : rule.turn_right_anim);
        done = true;
    }
    if (fx.leader() && fx.can_scroll()) fx.scroll_advance(fx.height());
    if (fx.anim_frame_due()) (void)fx.anim_step_once();
    return done;
}

inline bool DismountExitBeginStep(const Rules& rule, const ClimbEffects& fx) {
    if (!fx.anim_step_once()) return false;
    const u32 base = fx.prepare_walk(fx.span() + 2u);
    const u32 total = fx.set_timer((base * 2u) * (fx.span() + 1u));
    (void)fx.set_counter(total >> 1u);
    fx.request_anim(static_cast<u32>(fx.facing()) + rule.walk_anim_offset);
    fx.move();
    (void)fx.set_timer(fx.timer() - 1u);
    return true;
}

inline bool DismountExitStep(Rules, const ClimbEffects& fx) {
    const u32 frames = fx.timer();
    if (frames == 0u) {
        fx.request_anim(static_cast<u32>(fx.facing()));
        fx.finish_exit();
        return true;
    }
    (void)fx.set_timer(frames - 1u);
    fx.move();
    if (fx.timer() == fx.counter()) fx.restore_palette();
    fx.anim_loop();
    return false;
}

inline void ClimbUpStep(Rules rule, const ClimbEffects& fx) {
    const i32 z = fx.shift_height(rule.step);
    const i32 ground = fx.ahead_height();
    const i32 hold = fx.grip();
    if (z >= ground - hold) fx.set_step(ClimbStep::Dismount);
    fx.anim_loop();
}

inline void ClimbDownStep(const Rules& rule, const ClimbEffects& fx) {
    const i32 z = fx.shift_height(-rule.step);
    const i32 ground = fx.floor_height();
    if (z < ground) {
        (void)fx.set_height(ground);
        fx.select_anim(static_cast<u32>(fx.facing()));
        fx.restore_palette();
        fx.leave_bottom();
    }
    fx.anim_loop();
}

inline void JumpOffStep(Rules rule, const ClimbEffects& fx) {
    fx.flip_facing();
    fx.request_anim(fx.facing() == Facing::East ? rule.jump_right_anim : rule.jump_left_anim);
    fx.restore_palette();
    fx.begin_jump_fall(rule.jump_gravity);
}

} // namespace bof3::party_ladder
