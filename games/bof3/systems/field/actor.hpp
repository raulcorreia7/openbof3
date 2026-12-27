#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Position in the party selects the task and live pose. Reassigning that
// position to a different character or role discards edits for the previous occupant.
struct FieldActor {
    u32 character{}, mode{}, step{};
    bool follower{};
    f64 x{}, y{}, height{};
    u32 facing{};

    bool operator==(const FieldActor&) const = default;
};

struct FieldRoutine {
    enum class Entry : u8 { Travel, Hidden, Desert };
    enum Request : u8 { HeavyFloor, MediumFloor, IdleAction, Map, Interact, Switch, Menu, Personal, Look, Scene };
    struct Idle {
        bool script, pending, leaving;
    };
    struct Actions {
        i32 (*try_request)(u32);
        i32 (*held)();
        i32 (*confused)();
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
        constexpr Request kPriority[] = {Map, Interact, Switch, Menu, Personal, Look, Scene};
        for (auto request : kPriority) {
            if (actions.try_request(request)) return false;
        }
        return actions.held() != 0;
    };

    [[nodiscard]] bool Valid() const noexcept { return enter && begin_walk; }
};

} // namespace bof3
