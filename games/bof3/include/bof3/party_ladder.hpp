#pragma once

#include <cstdint>

namespace bof3 {

// Area scripts place actors directly into the entry phase on the far side.
// A callback can change the active actor, including its current step.
struct PartyLadder {
    enum class Up : std::uint8_t { Grab, Leave, Enter, Fade, Climb, Rise, ExitBegin, Exit };
    enum class Down : std::uint8_t { Begin, Approach, Turn, Wait, Lower, Leave, Enter, Fade, Descend, Dismount };
    struct Rules {
        int step{16}, span{512}, fade{8};
        unsigned reach{32}, frame_ticks{2}, frames{4};
    } rules;

    struct Effects {
        void (*advance)(), (*select)(unsigned), (*animate)(), (*change_area)();
        int (*shift)(int), (*floor)(), (*target)(), (*grip)(), (*fade)(int);
        void (*place)(int down, int height, unsigned reach), (*grab)(), (*rise_begin)(), (*clear_entry)();
        int (*rise)(), (*exit_begin)(), (*exit)();
        void (*begin)();
        int (*approach)(), (*turn)(), (*wait)(), (*lower)();
        void (*touch)(int floor, unsigned ticks);
        int (*frame_due)();
        unsigned (*pose)();
        void (*delay)(unsigned), (*release)();
    };

    void (*ascend)(Rules, Up, const Effects&) = [](Rules rule, Up step, const Effects& fx) {
        switch (step) {
        case Up::Grab:
            fx.grab();
            fx.advance();
            break;
        case Up::Leave: {
            const int z = fx.shift(rule.step);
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
            const int z = fx.shift(rule.step);
            const int floor = fx.target();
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
        const auto select = [&](Down next) { fx.select(static_cast<unsigned>(next)); };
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
            const int z = fx.shift(-rule.step);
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
            const int z = fx.shift(-rule.step);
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

    [[nodiscard]] bool valid() const noexcept { return ascend && descend; }
};
} // namespace bof3
