#pragma once

#include <bof3/field_controls.hpp>

#include <cstdint>

namespace bof3 {

// One entity per walking position. The actor occupying that position can change.
struct FieldMotion {
    double x{}, y{}, height{};
    double dx{}, dy{}, rise{};
    std::uint32_t character{}, facing{}, remaining{};
    bool active{};

    bool operator==(const FieldMotion&) const = default;

    // The route provider has already consumed the first tick. Finishing a
    // segment takes a separate dispatch after the last displacement.
    [[nodiscard]] FieldControls::Stride advance(const FieldControls& rules, bool first, bool running) noexcept {
        const auto step = rules.stride(first ? 1u : remaining, running);
        if (!first) remaining = step.remaining;
        active = !step.end;
        if (active) {
            x += dx;
            y += dy;
            height += rise;
        }
        return {remaining, step.end, step.animate};
    }
};

// The last value sent to other systems lets scripts take over a route without
// overwriting changes made directly to the component between dispatches.
struct FieldWalker {
    FieldMotion& member;
    FieldMotion& published;
};

struct WalkingParty {
    void* world{};
    FieldWalker (*acquire)(void*, unsigned slot){};
    FieldTask (*task)(void*, unsigned slot){};

    [[nodiscard]] bool valid() const noexcept { return world && acquire && task; }
    [[nodiscard]] FieldWalker operator()(unsigned slot) const { return acquire(world, slot); }
};

} // namespace bof3
