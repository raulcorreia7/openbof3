#pragma once

#include <bof3/systems/battle/encounter_layout.hpp>
#include <bof3/systems/field/party_gather.hpp>
#include <bof3/assets/schema/types.hpp>

#include <vector>

namespace bof3 {

// A scripted formation is authored in battle order. Field actors arrive in
// walking order, which can differ even when the leader stays the same.
struct BattleParty {
    using Point = EncounterLayout::Point;
    struct Member {
        u32 character;
        usize slot;
        Point position;
    };

    f64 spacing{1.0};
    u32 encounter{};
    Point origin{};
    std::vector<Member> members;
    PartyGather gather;

    void begin(u32 id, Point at) {
        encounter = id;
        origin = at;
        members.clear();
    }

    [[nodiscard]] Point Place(u32 character, usize slot, Point offset, u32 direction) {
        const auto delta = EncounterLayout::Rotate(offset, direction, 2);
        const auto position = origin + Point{delta.x * spacing, delta.y * spacing};
        members.push_back({character, slot, position});
        return position;
    }
};

} // namespace bof3
