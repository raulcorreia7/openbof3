#pragma once

#include <bof3/encounter_layout.hpp>

#include <cmath>
#include <cstdint>

namespace bof3 {

// Entry state belongs to the field. Read it again on each tick, since landing,
// script changes and available party members can all change between ticks.
struct PartyGather {
    using Point = EncounterLayout::Point;
    enum class Mode : std::uint8_t { Follow, Ladder, Walk, Drop };
    enum class Action : std::uint8_t { Wait, Leader, Followers, LadderForward, LadderBack, Walk, Skip, Drop, Land };
    struct State {
        Mode mode;
        unsigned slot, count;
        Point leader, origin;
        bool forward, skipped, previous_skipped, previous_ready, leader_ready;
    };
    struct Plan {
        Action action{};
        unsigned next{};
        bool complete{};
    };

    double follow_distance{1};

    [[nodiscard]] Plan advance(State s) const noexcept {
        if (s.count == 0) return {};
        if (s.mode == Mode::Drop) {
            if (s.slot && !s.previous_ready) return {};
            // Solo entries retain the accept lock until the landing script takes over.
            if (s.slot == 1 && s.count == 1) return {Action::Land, s.slot, true};
            if (s.slot >= s.count) return {};
            return {Action::Drop, s.slot + 1, s.count > 1 && s.slot + 1 == s.count};
        }
        if (s.mode == Mode::Follow) {
            if (!s.slot) return {Action::Leader, 1, s.count == 1};
            if (std::abs(s.leader.x - s.origin.x) < follow_distance &&
                std::abs(s.leader.y - s.origin.y) < follow_distance)
                return {};
            // The followers appear together, even when some party slots are skipped.
            const auto next = s.slot + s.count - 1;
            return {Action::Followers, next, next == s.count};
        }
        if (s.slot >= s.count) return {};
        if (s.slot && s.previous_skipped) {
            if (s.slot > 1 && !s.leader_ready) return {};
        } else if (s.slot && !s.skipped && !s.previous_ready)
            return {};
        auto action = Action::Skip;
        if (!s.skipped) {
            action = s.forward ? Action::LadderForward : Action::LadderBack;
            if (s.mode == Mode::Walk) action = Action::Walk;
        }
        return {action, s.slot + 1, s.slot + 1 == s.count};
    }
};

} // namespace bof3
