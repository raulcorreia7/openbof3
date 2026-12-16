#pragma once

#include <cstdint>

namespace bof3 {

// Position in the party selects the task. Reassigning that position to a
// different character discards edits made for the previous occupant.
struct FieldActor {
    std::uint32_t character{}, mode{}, step{};
    bool follower{};

    bool operator==(const FieldActor&) const = default;
};

struct FieldTask {
    FieldActor& current;
    FieldActor& published;

    // Keep an edit to the current phase only while the scene still agrees
    // with the last exported task. A script or party swap takes priority.
    [[nodiscard]] FieldActor resume(FieldActor input) const noexcept {
        if (input != published || input.character != current.character || input.follower != current.follower)
            current = input;
        published = current;
        return current;
    }
};

struct FieldRoutine {
    enum class Entry { Travel, Hidden, Desert };
    enum Request : unsigned { HeavyFloor, MediumFloor, IdleAction, Map, Interact, Switch, Menu, Personal, Look, Scene };
    struct Idle {
        bool script, pending, leaving;
    };
    struct Actions {
        int (*try_request)(unsigned);
        int (*held)();
        int (*confused)();
        void (*reset)();
    };

    Entry (*enter)(bool hidden, bool desert) noexcept = [](bool hidden, bool desert) noexcept {
        if (hidden) return Entry::Hidden;
        return desert ? Entry::Desert : Entry::Travel;
    };

    // An earlier action can consume the input or change the current actor.
    // Read held buttons again after the last callback.
    bool (*begin_walk)(Idle, Actions) = [](Idle idle, Actions actions) {
        if (idle.script || idle.pending || idle.leaving || actions.try_request(HeavyFloor) ||
            actions.try_request(MediumFloor))
            return false;
        if (actions.try_request(IdleAction)) {
            actions.reset();
            return false;
        }
        if (actions.held() && !actions.confused()) actions.reset();
        constexpr Request priority[] = {Map, Interact, Switch, Menu, Personal, Look, Scene};
        for (auto request : priority) {
            if (actions.try_request(request)) return false;
        }
        return actions.held() != 0;
    };

    [[nodiscard]] bool valid() const noexcept { return enter && begin_walk; }
};

} // namespace bof3
