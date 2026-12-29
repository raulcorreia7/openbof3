#pragma once

#include <bof3/systems/field/camp_menu.hpp>

namespace bof3::menu::internal {

inline constexpr u32 kCategoryConsumable = 0u;

enum class ConsumableKind : u8 {
    HpHeal = 0,
    ApRestore = 1,
    Antidote = 2,
    Revive = 3,
    Elixir = 4,
};

[[nodiscard]] inline u32 MemberCharBit(const party::PartyRoster& roster, CharacterId member) noexcept {
    constexpr u32 kMaxCharBitShift = 32u;
    if (const auto* ch = roster.Find(member); ch != nullptr && ch->identity.character_id < kMaxCharBitShift) {
        return 1u << ch->identity.character_id;
    }
    return 0u;
}

[[nodiscard]] ConsumableKind ClassifyConsumable(const Item* item) noexcept;
bool ApplyConsumableToMember(party::Character& ch, const Item* item, Str& out_status);

} // namespace bof3::menu::internal
