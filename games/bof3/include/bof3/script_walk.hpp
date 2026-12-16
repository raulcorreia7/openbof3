#pragma once

#include <cmath>

namespace bof3 {

// An actor can run a route while following another actor. Only independent
// walkers snap to the grid before interpreting their next record.
struct ScriptWalk {
    enum class Action : unsigned char { Finish, Message, FaceMessage, FadeOut, FadeIn, Walk, Turn };
    enum class Motion : unsigned char { Read, Continue, Repeat };

    struct Record {
        bool finished, message, blocked, locked, fade_out, fade_in, moving;
    };

    // Half-cell grid with a slight forward bias at the rounding boundary.
    double (*align)(double) noexcept = [](double position) noexcept {
        return std::floor(position * 2 + 9.0 / 16) * 0.5;
    };
    Action (*interpret)(Record) noexcept = [](Record next) noexcept {
        if (next.finished) return Action::Finish;
        if (next.message && !next.blocked) return next.locked ? Action::Message : Action::FaceMessage;
        if (next.fade_out) return Action::FadeOut;
        if (next.fade_in) return Action::FadeIn;
        return next.moving ? Action::Walk : Action::Turn;
    };
    Motion (*motion)(unsigned, unsigned) noexcept = [](unsigned ticks, unsigned repeats) noexcept {
        if (ticks) return Motion::Continue;
        return repeats ? Motion::Repeat : Motion::Read;
    };
    [[nodiscard]] bool valid() const noexcept { return align && interpret && motion; }
};
} // namespace bof3
