#pragma once

#include <bof3/encounter_layout.hpp>

#include <cmath>
#include <cstdint>

namespace bof3 {

// The origin and cursor survive a tick. Landing, facing and availability come
// from live actors, sampled again after each script or area change.
struct PartyGather {
    using Point = EncounterLayout::Point;
    enum class Mode : std::uint8_t { Follow, Ladder, Walk, Drop };
    enum class Action : std::uint8_t { Wait, Leader, Followers, LadderForward, LadderBack, Walk, Skip, Drop, Land };
    struct State {
        unsigned count;
        Point leader;
        bool forward, skipped, previous_skipped, previous_ready, leader_ready;
    };
    struct Plan {
        Action action{};
        unsigned next{};
        bool complete{};
    };

    double follow_distance{1};
    bool active{};
    Mode mode{};
    unsigned slot{};
    Point origin{};

    void begin(Mode entry, Point at) noexcept {
        active = true;
        mode = entry;
        slot = 0;
        origin = at;
    }

    void stop() noexcept { active = false; }

    [[nodiscard]] Plan advance(const State& s) const noexcept {
        if (!active || s.count == 0) return {};
        if (mode == Mode::Drop) {
            if (slot && !s.previous_ready) return {};
            // Solo entries retain the accept lock until the landing script takes over.
            if (slot == 1 && s.count == 1) return {Action::Land, slot, true};
            if (slot >= s.count) return {};
            return {Action::Drop, slot + 1, s.count > 1 && slot + 1 == s.count};
        }
        if (mode == Mode::Follow) {
            if (!slot) return {Action::Leader, 1, s.count == 1};
            if (std::abs(s.leader.x - origin.x) < follow_distance && std::abs(s.leader.y - origin.y) < follow_distance)
                return {};
            // The followers appear together, even when some party slots are skipped.
            const auto next = slot + s.count - 1;
            return {Action::Followers, next, next == s.count};
        }
        if (slot >= s.count) return {};
        if (slot && s.previous_skipped) {
            if (slot > 1 && !s.leader_ready) return {};
        } else if (slot && !s.skipped && !s.previous_ready)
            return {};
        auto action = Action::Skip;
        if (!s.skipped) {
            action = s.forward ? Action::LadderForward : Action::LadderBack;
            if (mode == Mode::Walk) action = Action::Walk;
        }
        return {action, slot + 1, slot + 1 == s.count};
    }
};

} // namespace bof3
