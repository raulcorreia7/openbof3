#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/battle_members.hpp>
#include <bof3/systems/field/party_gather.hpp>

#include <vector>

namespace bof3::transition {

// Standalone provider fixture with no EntityStore registry. It follows BattleMembers
// allocation and ordering rules so boot and compatibility tests match the ECS store.
struct BattleMembersFixture {
    using Point = EncounterLayout::Point;

    BattleFormation formation{};
    std::vector<BattleMember> members;
    PartyGather gather{};
    bool formed{};

    [[nodiscard]] bool Position(Point offset, u32 direction, Point* output) const noexcept {
        if (!formed) return false;
        const auto at = BattleMemberRules::Locate(formation, offset, direction);
        if (output) *output = at;
        return true;
    }

    [[nodiscard]] bool Append(u32 character, u32 slot, Point position) noexcept {
        if (!formed) return false;
        bool found = false;
        u32 order = 0;
        for (const auto& member : members) {
            if (found && member.order <= order) continue;
            order = member.order;
            found = true;
        }
        members.push_back(
            BattleMember{character, slot, BattleMemberRules::NextOrder(found, order), position.x, position.y});
        return true;
    }

    [[nodiscard]] bool erase(u32 character) noexcept {
        usize chosen = members.size();
        for (usize i = 0; i < members.size(); ++i) {
            const auto& member = members[i];
            if (!BattleMemberRules::Matches(member, character)) continue;
            if (chosen == members.size() || BattleMemberRules::Before(members[chosen], member)) chosen = i;
        }
        if (chosen == members.size()) return false;
        members.erase(members.begin() + static_cast<isize>(chosen));
        return true;
    }

    [[nodiscard]] bool find(u32 character, BattleMember* output) const noexcept {
        if (!output) return false;
        const BattleMember* chosen = nullptr;
        for (const auto& member : members) {
            if (!BattleMemberRules::Matches(member, character)) continue;
            if (!chosen || BattleMemberRules::Before(member, *chosen)) chosen = &member;
        }
        if (!chosen) return false;
        *output = *chosen;
        return true;
    }

    [[nodiscard]] u32 Count() const noexcept { return static_cast<u32>(members.size()); }

    void clear() noexcept {
        members.clear();
        formation = {};
        formed = false;
    }

    void Reset() noexcept { clear(); }

    [[nodiscard]] BattleMembers Bind() noexcept {
        return {
            this,
            [](void* owner, u32 encounter, Point origin, f64 spacing) noexcept {
                auto& self = *static_cast<BattleMembersFixture*>(owner);
                self.members.clear();
                self.formation = BattleFormation{encounter, spacing, origin.x, origin.y};
                self.formed = true;
                return true;
            },
            [](const void* owner, Point offset, u32 direction, Point* output) noexcept {
                return static_cast<const BattleMembersFixture*>(owner)->Position(offset, direction, output);
            },
            [](void* owner, u32 character, u32 slot, Point position) noexcept {
                return static_cast<BattleMembersFixture*>(owner)->Append(character, slot, position);
            },
            [](void* owner, u32 character) noexcept {
                return static_cast<BattleMembersFixture*>(owner)->erase(character);
            },
            [](const void* owner, u32 character, BattleMember* output) noexcept {
                return static_cast<const BattleMembersFixture*>(owner)->find(character, output);
            },
            [](const void* owner, BattleFormation* output) noexcept {
                const auto& self = *static_cast<const BattleMembersFixture*>(owner);
                if (!output || !self.formed) return false;
                *output = self.formation;
                return true;
            },
            [](const void* owner) noexcept { return static_cast<const BattleMembersFixture*>(owner)->Count(); },
            [](void* owner) noexcept { static_cast<BattleMembersFixture*>(owner)->clear(); },
            [](void* owner) noexcept { static_cast<BattleMembersFixture*>(owner)->Reset(); },
        };
    }
};

} // namespace bof3::transition
