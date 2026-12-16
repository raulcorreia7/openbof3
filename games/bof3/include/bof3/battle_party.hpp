#pragma once

#include <bof3/encounter_layout.hpp>
#include <bof3/party_gather.hpp>

#include <cstddef>
#include <vector>

namespace bof3 {

// A scripted formation is authored in battle order. Field actors arrive in
// walking order, which can differ even when the leader stays the same.
struct BattleParty {
    using Point = EncounterLayout::Point;
    struct Member {
        unsigned character;
        std::size_t slot;
        Point position;
    };

    double spacing{1.0};
    unsigned encounter{};
    Point origin{};
    std::vector<Member> members;
    PartyGather gather;

    void begin(unsigned id, Point at) {
        encounter = id;
        origin = at;
        members.clear();
    }

    [[nodiscard]] Point place(unsigned character, std::size_t slot, Point offset, unsigned direction) {
        const auto delta = EncounterLayout::rotate(offset, direction, 2);
        const auto position = origin + Point{delta.x * spacing, delta.y * spacing};
        members.push_back({character, slot, position});
        return position;
    }
};

} // namespace bof3
