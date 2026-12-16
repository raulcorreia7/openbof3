#pragma once

#include <bof3/field_motion.hpp>

#include <vector>

namespace bof3::transition {

// The standalone provider tests have no game module or EnTT registry.
struct WalkingFixture {
    struct Slot {
        FieldMotion member;
        FieldMotion published;
        FieldActor actor, last_task;
    };
    std::vector<Slot> slots;
    unsigned dispatches{}, projections{};

    Slot& position(unsigned slot) {
        if (slots.size() <= slot) slots.resize(static_cast<std::size_t>(slot) + 1);
        return slots[slot];
    }

    [[nodiscard]] WalkingParty bind() noexcept {
        return {this,
                [](void* owner, unsigned slot) {
                    auto& fixture = *static_cast<WalkingFixture*>(owner);
                    ++fixture.dispatches;
                    auto& data = fixture.position(slot);
                    return FieldWalker{data.member, data.published};
                },
                [](void* owner, unsigned slot) {
                    auto& fixture = *static_cast<WalkingFixture*>(owner);
                    ++fixture.projections;
                    auto& data = fixture.position(slot);
                    return FieldTask{data.actor, data.last_task};
                }};
    }
};

} // namespace bof3::transition
