#pragma once

#include <bof3/field_motion.hpp>

#include <vector>

namespace bof3::transition {

// The standalone provider tests have no game module or EnTT registry.
struct WalkingFixture {
    struct Slot {
        FieldMotion member;
        FieldMotion published;
    };
    std::vector<Slot> slots;
    unsigned dispatches{};

    [[nodiscard]] WalkingParty bind() noexcept {
        return {this, [](void* owner, unsigned slot) {
                    auto& fixture = *static_cast<WalkingFixture*>(owner);
                    if (fixture.slots.size() <= slot) fixture.slots.resize(static_cast<std::size_t>(slot) + 1);
                    ++fixture.dispatches;
                    auto& data = fixture.slots[slot];
                    return FieldWalker{data.member, data.published};
                }};
    }
};

} // namespace bof3::transition
