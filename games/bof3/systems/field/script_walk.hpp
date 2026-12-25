#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cmath>

namespace bof3 {

// An actor can run a route while following another actor. Only independent
// walkers snap to the grid before interpreting their next record.
struct ScriptWalk {
    enum class Action : u8 { Finish, Message, FaceMessage, FadeOut, FadeIn, Walk, Turn };
    enum class Motion : u8 { Read, Continue, Repeat };

    struct Record {
        bool finished, message, blocked, locked, fade_out, fade_in, moving;
    };

    static constexpr f64 kGridBiasNumerator = 9.0;
    static constexpr f64 kGridBiasDenominator = 16.0;

    // Half-cell grid with a slight forward bias at the rounding boundary.
    f64 (*align)(f64) noexcept = [](f64 position) noexcept {
        return std::floor(position * 2 + kGridBiasNumerator / kGridBiasDenominator) * 0.5;
    };
    Action (*interpret)(Record) noexcept = [](Record next) noexcept {
        if (next.finished) return Action::Finish;
        if (next.message && !next.blocked) return next.locked ? Action::Message : Action::FaceMessage;
        if (next.fade_out) return Action::FadeOut;
        if (next.fade_in) return Action::FadeIn;
        return next.moving ? Action::Walk : Action::Turn;
    };
    Motion (*motion)(u32, u32) noexcept = [](u32 ticks, u32 repeats) noexcept {
        if (ticks) return Motion::Continue;
        return repeats ? Motion::Repeat : Motion::Read;
    };
    [[nodiscard]] bool Valid() const noexcept { return align && interpret && motion; }
};
} // namespace bof3
