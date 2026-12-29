#pragma once

// Retail 6 equipment slots (Weapon, Shield, Helm, Armor, Acc1, Acc2) with CatalogView
// eligibility checks, stat delta previews, and reactive stat aggregation.

#include <bof3/systems/core/catalog_view.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>

namespace bof3::party {

using ::core::i32;
using ::core::Opt;
using ::core::StrID;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kRetailEquipSlotCount = 6u;
inline constexpr u32 kEmptyEquipItemId = 0u;

enum class EquipSlot : u8 {
    Weapon = 0,
    Shield = 1,
    Helm = 2,
    Armor = 3,
    Acc1 = 4,
    Acc2 = 5,
    Count = 6,
};

[[nodiscard]] constexpr StrView EquipSlotName(EquipSlot slot) noexcept {
    switch (slot) {
    case EquipSlot::Weapon:
        return "weapon";
    case EquipSlot::Shield:
        return "shield";
    case EquipSlot::Helm:
        return "helm";
    case EquipSlot::Armor:
        return "armor";
    case EquipSlot::Acc1:
        return "acc1";
    case EquipSlot::Acc2:
        return "acc2";
    case EquipSlot::Count:
        break;
    }
    return "unknown";
}

[[nodiscard]] inline StrID EquipSlotId(EquipSlot slot) {
    return StrID{EquipSlotName(slot)};
}

struct EquipStatBonus {
    i32 power = 0;
    i32 defense = 0;
    i32 agility = 0;
    i32 intelligence = 0;

    [[nodiscard]] constexpr bool operator==(const EquipStatBonus&) const noexcept = default;
};

struct EquipPreview {
    EquipStatBonus delta{};
    bool eligible = false;
    bool slot_matches = false;
};

struct EquipmentLoadout {
    std::array<u32, kRetailEquipSlotCount> slots{};

    [[nodiscard]] constexpr u32 Get(EquipSlot slot) const noexcept {
        const auto idx = static_cast<usize>(slot);
        return idx < kRetailEquipSlotCount ? slots[idx] : kEmptyEquipItemId;
    }

    constexpr void Set(EquipSlot slot, u32 item_id) noexcept {
        const auto idx = static_cast<usize>(slot);
        if (idx < kRetailEquipSlotCount) slots[idx] = item_id;
    }

    [[nodiscard]] constexpr bool operator==(const EquipmentLoadout&) const noexcept = default;
};

// Checks whether an item's slot mask/category fits `slot` and character `class_bit` is eligible.
[[nodiscard]] bool CanEquipItem(const Item& item, EquipSlot slot, u32 character_class_bit) noexcept;

// Previews the 4-stat delta of equipping `item_id` into `slot` on `loadout`.
[[nodiscard]] EquipPreview PreviewEquip(const core::CatalogView& catalog, const EquipmentLoadout& loadout,
                                        EquipSlot slot, u32 item_id, u32 character_class_bit) noexcept;

// Equips `item_id` into `slot` on `loadout`, returning the previously equipped item ID (or 0).
[[nodiscard]] Opt<u32> EquipItem(EquipmentLoadout& loadout, const core::CatalogView& catalog, EquipSlot slot,
                                 u32 item_id, u32 character_class_bit);

// Unequips `slot` on `loadout`, returning the removed item ID (or 0 if already empty).
[[nodiscard]] u32 UnequipItem(EquipmentLoadout& loadout, EquipSlot slot) noexcept;

// Sums PWR/DEF/AGL/INT bonuses across all 6 retail equipment slots from `catalog`.
[[nodiscard]] EquipStatBonus ComputeEquipTotals(const core::CatalogView& catalog,
                                                const EquipmentLoadout& loadout) noexcept;

struct Inventory;

// Counts distinct carried weapon types in `inventory` (used by D'lonzo's 15-weapon prerequisite).
[[nodiscard]] u32 CountDistinctCarriedWeapons(const Inventory& inventory, const GameContent* content) noexcept;

} // namespace bof3::party
