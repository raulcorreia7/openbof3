#pragma once

#include <bof3/types.hpp>

#include <cstddef>
#include <cstring>

namespace bof3::item_catalog {

// Retail item category discriminants (include/game/item.h).
inline constexpr u8 kCategoryItem = 0u;
inline constexpr u8 kCategoryWeapon = 1u;
inline constexpr u8 kCategoryArmor = 2u;
inline constexpr u8 kCategoryAccessory = 3u;
inline constexpr u8 kCategoryVital = 4u;

// Hook ID matching HOOK_CAN_EQUIP in decomp include/hooks/mods.h.
inline constexpr i32 kHookCanEquip = 134;

// Table strides and byte offsets verified against LP64 objdump -dr of native_game objects.
inline constexpr usize kItemStride = 0x12u;
inline constexpr usize kItemFlagsOffset = 0x0Cu;
inline constexpr usize kItemTypeOffset = 0x0Du;
inline constexpr usize kItemDescriptionOffset = 0x0Eu;

inline constexpr usize kWeaponStride = 0x18u;
inline constexpr usize kWeaponEquipabilityOffset = 0x0Cu;
inline constexpr usize kWeaponFlagsOffset = 0x0Du;
inline constexpr usize kWeaponTypeOffset = 0x0Eu;
inline constexpr usize kWeaponPowerOffset = 0x12u;
inline constexpr usize kWeaponDescriptionOffset = 0x14u;

inline constexpr usize kArmorStride = 0x16u;
inline constexpr usize kArmorEquipabilityOffset = 0x0Cu;
inline constexpr usize kArmorFlagsOffset = 0x0Du;
inline constexpr usize kArmorTypeOffset = 0x0Eu;
inline constexpr usize kArmorPowerOffset = 0x10u;
inline constexpr usize kArmorDescriptionOffset = 0x12u;

inline constexpr usize kAccessoryStride = 0x14u;
inline constexpr usize kAccessoryEquipabilityOffset = 0x0Cu;
inline constexpr usize kAccessoryFlagsOffset = 0x0Du;
inline constexpr usize kAccessoryTypeOffset = 0x0Eu;
inline constexpr usize kAccessoryDescriptionOffset = 0x10u;

inline constexpr usize kVitalItemStride = 0x10u;
inline constexpr usize kVitalItemDescriptionOffset = 0x0Cu;

using TableBaseFn = void* (*)(const char* name, const volatile void* default_base);
using EquipHookFn = i64 (*)(i32 id, i64 value, i32 category, i32 item_id);

struct ItemTables {
    const void* items;
    const void* weapons;
    const void* armors;
    const void* accessories;
    const void* vital_items;
};

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    u16 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

[[nodiscard]] inline const u8* resolve_table(TableBaseFn hook_table, const char* name, const void* default_base) {
    return static_cast<const u8*>(hook_table(name, default_base));
}

// Returns the power byte of the weapon or armor row selected by item, or 0 for other categories.
[[nodiscard]] inline u8 get_power(u8 category, u8 item, const ItemTables& tables, TableBaseFn hook_table) {
    const auto index = static_cast<usize>(item);
    switch (category) {
    case kCategoryWeapon:
        return resolve_table(hook_table, "weapons", tables.weapons)[(index * kWeaponStride) + kWeaponPowerOffset];
    case kCategoryArmor:
        return resolve_table(hook_table, "armors", tables.armors)[(index * kArmorStride) + kArmorPowerOffset];
    case kCategoryItem:
    default:
        return 0u;
    }
}

// Returns the equipability mask of a weapon, armor or accessory row passed through HOOK_CAN_EQUIP,
// or 0xFF for non-equipment categories without invoking any hook.
[[nodiscard]] inline u8 get_equipability(u8 category, u8 item, const ItemTables& tables, TableBaseFn hook_table,
                                         EquipHookFn hook_equip) {
    const auto index = static_cast<usize>(item);
    u8 mask = 0xFFu;
    switch (category) {
    case kCategoryWeapon:
        mask =
            resolve_table(hook_table, "weapons", tables.weapons)[(index * kWeaponStride) + kWeaponEquipabilityOffset];
        break;
    case kCategoryArmor:
        mask = resolve_table(hook_table, "armors", tables.armors)[(index * kArmorStride) + kArmorEquipabilityOffset];
        break;
    case kCategoryAccessory:
        mask = resolve_table(hook_table, "accessories",
                             tables.accessories)[(index * kAccessoryStride) + kAccessoryEquipabilityOffset];
        break;
    case kCategoryItem:
    case kCategoryVital:
    default:
        return 0xFFu;
    }
    return static_cast<u8>(
        hook_equip(kHookCanEquip, static_cast<i64>(mask), static_cast<i32>(category), static_cast<i32>(item)));
}

// Returns the u16 description message id (zero-extended to i32) for the selected category and row.
[[nodiscard]] inline i32 get_description(i32 category, i32 item_id, const ItemTables& tables, TableBaseFn hook_table) {
    const u8 cat = static_cast<u8>(static_cast<u32>(category) & 0xFFu);
    const auto index = static_cast<usize>(static_cast<u32>(item_id) & 0xFFu);
    switch (cat) {
    case kCategoryWeapon:
        return static_cast<i32>(read_u16(resolve_table(hook_table, "weapons", tables.weapons) +
                                         (index * kWeaponStride) + kWeaponDescriptionOffset));
    case kCategoryArmor:
        return static_cast<i32>(read_u16(resolve_table(hook_table, "armors", tables.armors) + (index * kArmorStride) +
                                         kArmorDescriptionOffset));
    case kCategoryAccessory:
        return static_cast<i32>(read_u16(resolve_table(hook_table, "accessories", tables.accessories) +
                                         (index * kAccessoryStride) + kAccessoryDescriptionOffset));
    case kCategoryVital:
        return static_cast<i32>(read_u16(resolve_table(hook_table, "vital_items", tables.vital_items) +
                                         (index * kVitalItemStride) + kVitalItemDescriptionOffset));
    case kCategoryItem:
    default:
        return static_cast<i32>(read_u16(resolve_table(hook_table, "items", tables.items) + (index * kItemStride) +
                                         kItemDescriptionOffset));
    }
}

// Returns the flags byte (zero-extended to u32) for the selected category and row; vital items return 0.
[[nodiscard]] inline u32 get_flags(u32 category, u32 item, const ItemTables& tables, TableBaseFn hook_table) {
    const u8 cat = static_cast<u8>(category & 0xFFu);
    const auto index = static_cast<usize>(item & 0xFFu);
    switch (cat) {
    case kCategoryWeapon:
        return resolve_table(hook_table, "weapons", tables.weapons)[(index * kWeaponStride) + kWeaponFlagsOffset];
    case kCategoryArmor:
        return resolve_table(hook_table, "armors", tables.armors)[(index * kArmorStride) + kArmorFlagsOffset];
    case kCategoryAccessory:
        return resolve_table(hook_table, "accessories",
                             tables.accessories)[(index * kAccessoryStride) + kAccessoryFlagsOffset];
    case kCategoryVital:
        return 0u;
    case kCategoryItem:
    default:
        return resolve_table(hook_table, "items", tables.items)[(index * kItemStride) + kItemFlagsOffset];
    }
}

// Returns the low nibble of the row's type byte as its icon index (unknown categories fall through to items).
[[nodiscard]] inline i32 get_icon(i32 category, i32 item_id, const ItemTables& tables, TableBaseFn hook_table) {
    const u8 cat = static_cast<u8>(static_cast<u32>(category) & 0xFFu);
    const auto index = static_cast<usize>(static_cast<u32>(item_id) & 0xFFu);
    u8 type = 0u;
    switch (cat) {
    case kCategoryWeapon:
        type = resolve_table(hook_table, "weapons", tables.weapons)[(index * kWeaponStride) + kWeaponTypeOffset];
        break;
    case kCategoryArmor:
        type = resolve_table(hook_table, "armors", tables.armors)[(index * kArmorStride) + kArmorTypeOffset];
        break;
    case kCategoryAccessory:
        type = resolve_table(hook_table, "accessories",
                             tables.accessories)[(index * kAccessoryStride) + kAccessoryTypeOffset];
        break;
    case kCategoryItem:
    default:
        type = resolve_table(hook_table, "items", tables.items)[(index * kItemStride) + kItemTypeOffset];
        break;
    }
    return static_cast<i32>(type & 0x0Fu);
}

} // namespace bof3::item_catalog
