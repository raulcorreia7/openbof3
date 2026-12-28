#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/encounter_layout.hpp>

#include <type_traits>

namespace bof3 {

// Stable identity anchor for one character in a world. The link survives
// formation clears and reseeds; unload removes it. Stable reflection id
// "bof3.battle_character_link".
struct BattleCharacterLink {
    u32 character{};

    bool operator==(const BattleCharacterLink&) const = default;
};

// One appended scripted formation placement. Duplicate characters and slots
// remain distinct entries in append order while their link stays stable.
// Stable reflection id "bof3.battle_member".
struct BattleMember {
    u32 character{};
    u32 slot{};
    u32 order{};
    f64 x{}, y{};

    bool operator==(const BattleMember&) const = default;
};

// Formation owned by one entity in the world. Stable reflection id
// "bof3.battle_formation".
struct BattleFormation {
    u32 encounter{};
    f64 spacing{1.0};
    f64 origin_x{}, origin_y{};

    bool operator==(const BattleFormation&) const = default;
};

static_assert(std::is_trivially_copyable_v<BattleCharacterLink>);
static_assert(std::is_trivially_copyable_v<BattleMember>);
static_assert(std::is_trivially_copyable_v<BattleFormation>);

// Placement and ordering rules shared by the battle roster and standalone fixture.
struct BattleMemberRules {
    using Point = EncounterLayout::Point;

    [[nodiscard]] static constexpr Point Locate(const BattleFormation& formation, Point offset,
                                                u32 direction) noexcept {
        const auto delta = EncounterLayout::Rotate(offset, direction, 2);
        return {formation.origin_x + delta.x * formation.spacing, formation.origin_y + delta.y * formation.spacing};
    }

    [[nodiscard]] static constexpr bool Matches(const BattleMember& member, u32 character) noexcept {
        return member.character == character;
    }

    [[nodiscard]] static constexpr bool Before(const BattleMember& lhs, const BattleMember& rhs) noexcept {
        return lhs.order < rhs.order;
    }

    [[nodiscard]] static constexpr u32 NextOrder(bool found, u32 order) noexcept { return found ? order + 1u : 0u; }
};

// Non-owning per-world bridge, mirroring WalkingParty. Callbacks borrow the
// bound registry only during the call.
struct BattleMembers {
    using Point = EncounterLayout::Point;
    void* world{};
    bool (*begin_fn)(void*, u32 encounter, Point origin, f64 spacing) noexcept {};
    bool (*position_fn)(const void*, Point offset, u32 direction, Point* output) noexcept {};
    bool (*append_fn)(void*, u32 character, u32 slot, Point position) noexcept {};
    bool (*erase_fn)(void*, u32 character) noexcept {};
    bool (*find_fn)(const void*, u32 character, BattleMember* out) noexcept {};
    bool (*formation_fn)(const void*, BattleFormation* out) noexcept {};
    u32 (*count_fn)(const void*) noexcept {};
    void (*clear_fn)(void*) noexcept {};
    void (*reset_fn)(void*) noexcept {};

    [[nodiscard]] bool Valid() const noexcept {
        return world && begin_fn && position_fn && append_fn && erase_fn && find_fn && formation_fn && count_fn &&
               clear_fn && reset_fn;
    }

    bool begin(u32 encounter, Point origin, f64 spacing = 1.0) const noexcept {
        return begin_fn(world, encounter, origin, spacing);
    }

    [[nodiscard]] bool Position(Point offset, u32 direction, Point* output = nullptr) const noexcept {
        return position_fn(world, offset, direction, output);
    }

    bool Append(u32 character, u32 slot, Point position) const noexcept {
        return append_fn(world, character, slot, position);
    }

    bool Place(u32 character, u32 slot, Point offset, u32 direction, Point* output = nullptr) const noexcept {
        Point at{};
        if (!Position(offset, direction, &at)) return false;
        if (!Append(character, slot, at)) return false;
        if (output) *output = at;
        return true;
    }

    // Remove the latest appended placement for character.
    bool erase(u32 character) const noexcept { return erase_fn(world, character); }

    // Report the earliest appended placement for character.
    [[nodiscard]] bool find(u32 character, BattleMember* out) const noexcept { return find_fn(world, character, out); }

    [[nodiscard]] bool Formation(BattleFormation* out) const noexcept { return formation_fn(world, out); }

    [[nodiscard]] u32 Count() const noexcept { return count_fn(world); }

    void clear() const noexcept { clear_fn(world); }

    void Reset() const noexcept { reset_fn(world); }
};

} // namespace bof3
