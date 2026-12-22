#pragma once

#include <bof3/domain/party/layout.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/types.hpp>

namespace bof3::domain::party {

inline constexpr u8 kItemCategoryItem = 0u;
inline constexpr u8 kItemNothing = 0u;
inline constexpr u8 kItemFaerieTiara = 87u;
inline constexpr u8 kItemTargetBoth = 0x01u;
inline constexpr u8 kItemTargetSelectable = 0x02u;
inline constexpr u8 kItemUnsellable = 0x08u;
inline constexpr u8 kFaerieTiaraCellCode = 0xAEu;

inline constexpr u8 kItemTestTargetBoth = 1u;
inline constexpr u8 kItemTestSelectable = 2u;
inline constexpr u8 kItemTestSellable = 3u;
inline constexpr u8 kItemTestEquippable = 4u;

inline constexpr u8 kEquipGroupWeapon = 1u;
inline constexpr u8 kEquipGroupArmor = 2u;
inline constexpr u8 kEquipGroupAccessory = 3u;

using GetItemFlagsFn = u32 (*)(u32 category, u32 item_id);
using GetItemEquipFn = u8 (*)(u8 category, u8 item_id);
using CellCodeFn = u8 (*)(i32 x, i32 y);

struct ItemPassOps {
    const void* default_items = nullptr;
    state::TableBaseFn hook_table = nullptr;
    GetItemFlagsFn get_flags = nullptr;
    GetItemEquipFn get_equipability = nullptr;
    CellCodeFn cell_code = nullptr;
};

// Evaluates item filter predicates used by menus and shops.
[[nodiscard]] inline bool item_passes_test(u8 test, u8 character_id, u8 category, u8 item_id, const u8* game,
                                           const ItemPassOps& ops) {
    if (item_id == kItemNothing) {
        return false;
    }
    switch (test) {
    case kItemTestTargetBoth: {
        if (category != kItemCategoryItem) {
            return false;
        }
        const auto* items = static_cast<const u8*>(ops.hook_table("items", ops.default_items));
        if ((items[(static_cast<usize>(item_id) * kItemStride) + kItemFlagsOffset] & kItemTargetBoth) == 0u) {
            return false;
        }
        if (item_id != kItemFaerieTiara) {
            return true;
        }
        return ops.cell_code(state::read_at<i16>(game, kMemberPosXIntOffset),
                             state::read_at<i16>(game, kMemberPosYIntOffset)) == kFaerieTiaraCellCode;
    }
    case kItemTestSelectable:
        return (ops.get_flags(category, item_id) & kItemTargetSelectable) != 0u;
    case kItemTestSellable:
        return (ops.get_flags(category, item_id) & kItemUnsellable) == 0u;
    case kItemTestEquippable:
        return ((static_cast<i32>(ops.get_equipability(category, item_id)) >> character_id) & 1) != 0;
    default:
        return true;
    }
}

// Counts how many equipment slots in equip_group hold item_id for character_index.
[[nodiscard]] inline i32 count_equipped(i32 character_index, i32 equip_group, i32 item_id, const u8* char_slots,
                                        const u8* save_data) noexcept {
    const u8 slot = char_slots[static_cast<u8>(character_index)];
    const u8* record = save_data + kSaveCharactersOffset + (static_cast<usize>(slot) * kCharacterStride);
    const u8 target = static_cast<u8>(item_id);
    i32 count = 0;
    switch (static_cast<u8>(equip_group)) {
    case kEquipGroupWeapon:
        count = (record[kCharWeaponOffset] == target) ? 1 : 0;
        break;
    case kEquipGroupArmor:
        count += (record[kCharShieldOffset] == target) ? 1 : 0;
        count += (record[kCharHelmetOffset] == target) ? 1 : 0;
        count += (record[kCharArmorOffset] == target) ? 1 : 0;
        break;
    case kEquipGroupAccessory:
        count += (record[kCharAccessory0Offset] == target) ? 1 : 0;
        count += (record[kCharAccessory1Offset] == target) ? 1 : 0;
        break;
    default:
        break;
    }
    return count & 0xFF;
}

} // namespace bof3::domain::party
