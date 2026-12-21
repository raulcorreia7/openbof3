#pragma once

#include <bof3/field_motion.hpp>
#include <bof3/types.hpp>

#include <deque>

namespace bof3::transition {

// The standalone provider tests have no game module or EnTT registry.
struct WalkingFixture {
    struct Slot {
        FieldMotion member;
        FieldMotion published;
        FieldActor actor, last_task;
    };
    // A script may acquire a new slot while a previous FieldWalker is live.
    std::deque<Slot> slots;
    bof3::u32 dispatches{}, projections{};

    Slot& position(bof3::u32 slot) {
        if (slots.size() <= slot) slots.resize(static_cast<bof3::usize>(slot) + 1);
        return slots[slot];
    }

    [[nodiscard]] WalkingParty bind() noexcept {
        return {this, [](void* owner, bof3::u32 slot, bool moving) {
                    auto& fixture = *static_cast<WalkingFixture*>(owner);
                    if (moving)
                        ++fixture.dispatches;
                    else
                        ++fixture.projections;
                    auto& data = fixture.position(slot);
                    return FieldWalker{data.actor, data.last_task, data.member, data.published};
                }};
    }
};

} // namespace bof3::transition
