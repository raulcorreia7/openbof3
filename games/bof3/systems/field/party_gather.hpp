#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/encounter_layout.hpp>

#include <cmath>

namespace bof3 {

// The origin and cursor survive a tick. Landing, facing and availability come
// from live actors, sampled again after each script or area change.
struct PartyGather {
    using Point = EncounterLayout::Point;
    enum class Mode : u8 { Follow, Ladder, Walk, Drop };
    enum class Action : u8 { Wait, Leader, Followers, LadderForward, LadderBack, Walk, Skip, Drop, Land };
    struct State {
        u32 count{};
        Point leader{};
        bool forward{}, skipped{}, previous_skipped{}, previous_ready{}, leader_ready{};
    };
    struct Plan {
        Action action{};
        u32 next{};
        bool complete{};
    };

    f64 follow_distance{1};
    bool active{};
    Mode mode{};
    u32 slot{};
    Point origin{};

    void begin(Mode entry, Point at) noexcept {
        active = true;
        mode = entry;
        slot = 0;
        origin = at;
    }

    void Stop() noexcept { active = false; }

    [[nodiscard]] Plan AdvanceDrop(const State& s) const noexcept {
        if (slot && !s.previous_ready) return {};
        // Solo entries retain the accept lock until the landing script takes over.
        if (slot == 1 && s.count == 1) return {Action::Land, slot, true};
        if (slot >= s.count) return {};
        return {Action::Drop, slot + 1, s.count > 1 && slot + 1 == s.count};
    }

    [[nodiscard]] Plan AdvanceFollow(const State& s) const noexcept {
        if (!slot) return {Action::Leader, 1, s.count == 1};
        if (std::abs(s.leader.x - origin.x) < follow_distance && std::abs(s.leader.y - origin.y) < follow_distance)
            return {};
        // The followers appear together, even when some party slots are skipped.
        const auto next = slot + s.count - 1;
        return {Action::Followers, next, next == s.count};
    }

    [[nodiscard]] Plan AdvanceStep(const State& s) const noexcept {
        if (slot >= s.count) return {};
        if (slot && s.previous_skipped) {
            if (slot > 1 && !s.leader_ready) return {};
        } else if (slot && !s.skipped && !s.previous_ready) {
            return {};
        }
        auto action = Action::Skip;
        if (!s.skipped) {
            action = s.forward ? Action::LadderForward : Action::LadderBack;
            if (mode == Mode::Walk) action = Action::Walk;
        }
        return {action, slot + 1, slot + 1 == s.count};
    }

    [[nodiscard]] Plan Advance(const State& s) const noexcept {
        if (!active || s.count == 0) return {};
        if (mode == Mode::Drop) return AdvanceDrop(s);
        if (mode == Mode::Follow) return AdvanceFollow(s);
        return AdvanceStep(s);
    }
};

} // namespace bof3
