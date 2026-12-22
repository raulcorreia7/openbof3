#pragma once

#include <bof3/types.hpp>

#include <cstddef>

namespace bof3::item {

// Fixed PSX memory-card SaveData offsets verified against decomp include/menu/save_data.h
// and include/game/character.h (zero pointers inside SaveData or Character).
inline constexpr std::size_t kSaveCharactersOffset = 0x090u;
inline constexpr std::size_t kCharacterStride = 0x0A4u;
inline constexpr std::size_t kCharacterPartyFlagsOffset = 0x007u;
inline constexpr std::size_t kSaveFoundGenesOffset = 0xC70u;

using VitalItemLookup = i32 (*)(u8 item_id);
using FlagTestFn = i32 (*)(const void* bits, i32 bit_index);

// Maps an item icon byte (1..5) to its equipment slot index (0..4), or -1 if non-equippable.
[[nodiscard]] constexpr i32 equip_slot_for_icon(u8 icon) noexcept {
    if (icon >= 1u && icon <= 5u) {
        return static_cast<i32>(icon - 1u);
    }
    return -1;
}

// Evaluates retail equipability rules given the resolved icon and equipability bitmask.
// Icon 1..4 require matching role 0..3; icon 5 (accessory, slot 4) allows roles 4 and 5.
[[nodiscard]] constexpr bool can_equip(i32 bit, i32 role, u8 icon, u8 equipability) noexcept {
    const i32 slot = equip_slot_for_icon(icon);
    if (slot < 0) {
        return false;
    }
    const u32 shift = static_cast<u32>(bit) & 31u;
    if (((static_cast<u32>(equipability) >> shift) & 1u) == 0u) {
        return false;
    }
    const u32 slot_byte = static_cast<u32>(slot) & 0xFFu;
    const u32 role_byte = static_cast<u32>(role) & 0xFFu;
    if (slot_byte < 4u && slot_byte == role_byte) {
        return true;
    }
    if (slot_byte == 4u && (role_byte == 4u || role_byte == 5u)) {
        return true;
    }
    return false;
}

// Forwards the byte at **cursor to lookup and returns its low 8 bits.
[[nodiscard]] inline u8 has_vital_item(u8** cursor, VitalItemLookup lookup) {
    return static_cast<u8>(static_cast<u32>(lookup(**cursor)) & 0xFFu);
}

// Reports bit 0 of Character.party_flags for the character indexed by **cursor.
[[nodiscard]] inline u8 has_party_flag(const u8* save_data, u8 char_index) noexcept {
    const std::size_t offset = kSaveCharactersOffset + (static_cast<std::size_t>(char_index) * kCharacterStride) +
                               kCharacterPartyFlagsOffset;
    return static_cast<u8>(save_data[offset] & 0x01u);
}

// Reports bit bit_index of SaveData.found_genes as the low 8 bits returned by flag_test.
[[nodiscard]] inline u8 is_gene_found(const u8* save_data, u8 bit_index, FlagTestFn flag_test) {
    return static_cast<u8>(static_cast<u32>(flag_test(save_data + kSaveFoundGenesOffset, static_cast<i32>(bit_index))) &
                           0xFFu);
}

} // namespace bof3::item
