#pragma once

#include <bof3/types.hpp>
#include <bof3/walk_step.hpp>

namespace bof3 {

// Owns both inter-area ladder transit (Up/Down) and in-area ladder climbing
// (leader and follower grab, mount, climb, dismount, and jump-off).
// Area scripts may place actors directly into an entry or climb phase, and a
// callback can change the active actor, including its current step.
struct PartyLadder {
    using Facing = WalkStep::Facing;
    enum class Up : u8 { Grab, Leave, Enter, Fade, Climb, Rise, ExitBegin, Exit };
    enum class Down : u8 { Begin, Approach, Turn, Wait, Lower, Leave, Enter, Fade, Descend, Dismount };
    enum class ClimbStep : u8 { Grab, Mount, Ladder, Dismount };
    enum class MountPhase : u8 { ApproachBegin, Approach, Turn, TurnWait, Lower };
    enum class DismountPhase : u8 { Begin, Rise, ExitBegin, Exit };
    enum class ClimbInput : u8 { None, Up, Down, JumpOff };
    enum class ClimbMode : u8 { Leader, Follower };

    struct Rules {
        i32 step{16}, span{512}, fade{8};
        u32 reach{32}, frame_ticks{2}, frames{4};
        i32 follow_gap{128}, jump_gravity{-8};
        u32 turn_frames{4}, walk_anim_offset{8};
        u32 grab_left_anim{0x3Cu}, grab_right_anim{0x3Du};
        u32 dismount_left_anim{0x37u}, dismount_right_anim{0x34u};
        u32 turn_left_anim{0x3Eu}, turn_right_anim{0x3Fu};
        u32 jump_right_anim{0x3Au}, jump_left_anim{0x3Bu};
    } rules;

    struct FollowerGuide {
        bool target_climbing{};
        i32 target_height{}, self_height{};
    };

    struct Effects {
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

    void (*ascend)(Rules, Up, const Effects&) = [](Rules rule, Up step, const Effects& fx) {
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
    };

    void (*descend)(Rules, Down, const Effects&) = [](Rules rule, Down step, const Effects& fx) {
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
                select(Down::Dismount);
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
        }
    };

    ClimbInput (*follower_action)(Rules, FollowerGuide) noexcept = [](Rules rule, FollowerGuide guide) noexcept {
        if (guide.target_climbing) {
            const auto diff = static_cast<i64>(guide.self_height) - guide.target_height;
            const auto gap = diff < 0 ? -diff : diff;
            if (gap <= rule.follow_gap) return ClimbInput::None;
            return guide.target_height < guide.self_height ? ClimbInput::Down : ClimbInput::Up;
        }
        return guide.target_height < guide.self_height ? ClimbInput::JumpOff : ClimbInput::Up;
    };

    void (*grab)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
        fx.request_anim(fx.facing() == Facing::West ? rule.grab_left_anim : rule.grab_right_anim);
    };

    void (*mount_approach_begin)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
        const u32 base = fx.prepare_walk(fx.span() + 2u);
        const u32 total = fx.set_timer((base * 2u) * (fx.span() + 1u));
        (void)fx.set_counter(total >> 1u);
        fx.request_anim(static_cast<u32>(fx.facing()) + rule.walk_anim_offset);
        fx.move();
        (void)fx.set_timer(fx.timer() - 1u);
    };

    bool (*mount_approach)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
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
    };

    bool (*mount_turn)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
        const u32 frames = fx.set_counter(fx.counter() - 1u);
        if (frames == 0u) {
            fx.request_anim(fx.facing() == Facing::East ? rule.dismount_left_anim : rule.dismount_right_anim);
            fx.flip_facing();
            return true;
        }
        if (fx.facing() == Facing::East)
            fx.request_anim(7u - frames);
        else
            fx.request_anim(frames + 1u);
        (void)fx.set_timer(1u);
        return false;
    };

    bool (*mount_turn_wait)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
        if (!fx.anim_step_once()) return false;
        fx.request_anim(fx.facing() == Facing::West ? rule.turn_left_anim : rule.turn_right_anim);
        return true;
    };

    bool (*mount_lower)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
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
    };

    void (*dismount_begin)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
        fx.clear_palette();
        fx.request_anim(fx.facing() == Facing::West ? rule.dismount_left_anim : rule.dismount_right_anim);
    };

    bool (*dismount_rise)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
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
    };

    bool (*dismount_exit_begin)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
        if (!fx.anim_step_once()) return false;
        const u32 base = fx.prepare_walk(fx.span() + 2u);
        const u32 total = fx.set_timer((base * 2u) * (fx.span() + 1u));
        (void)fx.set_counter(total >> 1u);
        fx.request_anim(static_cast<u32>(fx.facing()) + rule.walk_anim_offset);
        fx.move();
        (void)fx.set_timer(fx.timer() - 1u);
        return true;
    };

    bool (*dismount_exit)(Rules, const ClimbEffects&) = [](Rules, const ClimbEffects& fx) {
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
    };

    void (*climb_up)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
        const i32 z = fx.shift_height(rule.step);
        const i32 ground = fx.ahead_height();
        const i32 hold = fx.grip();
        if (z >= ground - hold) fx.set_step(ClimbStep::Dismount);
        fx.anim_loop();
    };

    void (*climb_down)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
        const i32 z = fx.shift_height(-rule.step);
        const i32 ground = fx.floor_height();
        if (z < ground) {
            (void)fx.set_height(ground);
            fx.select_anim(static_cast<u32>(fx.facing()));
            fx.restore_palette();
            fx.leave_bottom();
        }
        fx.anim_loop();
    };

    void (*jump_off)(Rules, const ClimbEffects&) = [](Rules rule, const ClimbEffects& fx) {
        fx.flip_facing();
        fx.request_anim(fx.facing() == Facing::East ? rule.jump_right_anim : rule.jump_left_anim);
        fx.restore_palette();
        fx.begin_jump_fall(rule.jump_gravity);
    };

    void (*mount)(const PartyLadder&, MountPhase, const ClimbEffects&) = [](const PartyLadder& self, MountPhase phase,
                                                                            const ClimbEffects& fx) {
        switch (phase) {
        case MountPhase::ApproachBegin:
            self.mount_approach_begin(self.rules, fx);
            if (fx.leader() && fx.can_scroll()) fx.scroll_walk();
            fx.set_phase(static_cast<u32>(MountPhase::Approach));
            break;
        case MountPhase::Approach:
            if (self.mount_approach(self.rules, fx)) fx.set_phase(static_cast<u32>(MountPhase::Turn));
            break;
        case MountPhase::Turn:
            if (self.mount_turn(self.rules, fx)) fx.set_phase(static_cast<u32>(MountPhase::TurnWait));
            break;
        case MountPhase::TurnWait:
            if (self.mount_turn_wait(self.rules, fx)) fx.set_phase(static_cast<u32>(MountPhase::Lower));
            break;
        case MountPhase::Lower:
            if (self.mount_lower(self.rules, fx)) {
                fx.set_step(ClimbStep::Ladder);
                fx.set_phase(static_cast<u32>(MountPhase::ApproachBegin));
            }
            break;
        }
    };

    void (*dismount)(const PartyLadder&, DismountPhase,
                     const ClimbEffects&) = [](const PartyLadder& self, DismountPhase phase, const ClimbEffects& fx) {
        switch (phase) {
        case DismountPhase::Begin:
            self.dismount_begin(self.rules, fx);
            fx.set_phase(static_cast<u32>(DismountPhase::Rise));
            break;
        case DismountPhase::Rise:
            if (self.dismount_rise(self.rules, fx)) fx.set_phase(static_cast<u32>(DismountPhase::ExitBegin));
            break;
        case DismountPhase::ExitBegin:
            if (self.dismount_exit_begin(self.rules, fx)) {
                if (fx.leader() && fx.can_scroll()) fx.scroll_walk();
                fx.set_phase(static_cast<u32>(DismountPhase::Exit));
            }
            break;
        case DismountPhase::Exit:
            (void)self.dismount_exit(self.rules, fx);
            break;
        }
    };

    void (*climb_ladder)(const PartyLadder&, ClimbMode,
                         const ClimbEffects&) = [](const PartyLadder& self, ClimbMode mode, const ClimbEffects& fx) {
        const ClimbInput input =
            mode == ClimbMode::Leader ? fx.leader_input() : self.follower_action(self.rules, fx.follower_guide());
        switch (input) {
        case ClimbInput::Up:
            self.climb_up(self.rules, fx);
            break;
        case ClimbInput::Down:
            self.climb_down(self.rules, fx);
            break;
        case ClimbInput::JumpOff:
            self.jump_off(self.rules, fx);
            break;
        case ClimbInput::None:
            break;
        }
        if (mode == ClimbMode::Leader && fx.can_scroll()) {
            fx.scroll_advance(fx.height());
            fx.scroll_walk();
        }
    };

    void (*climb)(const PartyLadder&, ClimbMode, ClimbStep, u32, const ClimbEffects&) =
        [](const PartyLadder& self, ClimbMode mode, ClimbStep step, u32 phase, const ClimbEffects& fx) {
            switch (step) {
            case ClimbStep::Grab:
                self.grab(self.rules, fx);
                fx.set_step(ClimbStep::Ladder);
                break;
            case ClimbStep::Mount:
                if (phase <= static_cast<u32>(MountPhase::Lower)) self.mount(self, static_cast<MountPhase>(phase), fx);
                break;
            case ClimbStep::Ladder:
                self.climb_ladder(self, mode, fx);
                break;
            case ClimbStep::Dismount:
                if (phase <= static_cast<u32>(DismountPhase::Exit))
                    self.dismount(self, static_cast<DismountPhase>(phase), fx);
                break;
            }
        };

    [[nodiscard]] bool valid() const noexcept {
        return ascend && descend && follower_action && grab && mount_approach_begin && mount_approach && mount_turn &&
               mount_turn_wait && mount_lower && dismount_begin && dismount_rise && dismount_exit_begin &&
               dismount_exit && climb_up && climb_down && jump_off && mount && dismount && climb_ladder && climb;
    }
};
} // namespace bof3
