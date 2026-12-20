#pragma once

#include <bof3/field_controls.hpp>

#include <cstdint>
#include <functional>

namespace bof3 {

// Position and facing belong to FieldActor even when no route is active.
struct FieldMotion {
    double dx{}, dy{}, rise{};
    std::uint32_t remaining{};
    bool active{};

    bool operator==(const FieldMotion&) const = default;

    // The route provider has already consumed the first tick. Finishing a
    // segment takes a separate dispatch after the last displacement.
    [[nodiscard]] FieldControls::Stride advance(FieldActor& actor, const FieldControls& rules, bool first,
                                                bool running) noexcept {
        const auto step = rules.stride(first ? 1u : remaining, running);
        if (!first) remaining = step.remaining;
        active = !step.end;
        if (active) {
            actor.x += dx;
            actor.y += dy;
            actor.height += rise;
        }
        return {remaining, step.end, step.animate};
    }
};

// Both handlers borrow the same components. The last exported values distinguish
// native script changes from world edits, including wider-than-native values.
struct FieldWalker {
    FieldActor& current;
    FieldActor& published;
    FieldMotion& route;
    FieldMotion& last_route;

    [[nodiscard]] FieldActor resume(const FieldActor& input) const noexcept {
        const bool changed_owner = input.character != current.character || input.follower != current.follower;
        if (changed_owner || input != published) {
            // A walk assigns its timer step *after* the first displacement.
            // That step transition alone must not end the newly created route.
            auto previous = published;
            previous.step = input.step;
            if (changed_owner || input != previous) route = {};
            current = input;
        }
        published = current;
        return current;
    }
};

struct WalkingParty {
    void* world{};
    FieldWalker (*acquire)(void*, unsigned slot, bool moving){};

    [[nodiscard]] bool valid() const noexcept { return world && acquire; }
    [[nodiscard]] FieldWalker motion(unsigned slot) const { return std::invoke(acquire, world, slot, true); }
    [[nodiscard]] FieldWalker task(unsigned slot) const { return std::invoke(acquire, world, slot, false); }
};

} // namespace bof3
