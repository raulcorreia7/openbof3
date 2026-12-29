#pragma once

// Hybrid unbounded inventory combining plain stacks, SlotMap-owned unique items,
// and extensible named gear slots.

#include <bof3/systems/core/types.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace bof3::party {

constexpr i64 kUnboundStackCap = 0;
constexpr i64 kDefaultItemLevel = 1;
constexpr usize kInlineGearSlotCapacity = 8u;
constexpr usize kInlineInventoryCapacity = 16u;
inline constexpr u32 kCategoryConsumable = 0u;
inline constexpr u32 kCategoryWeapon = 1u;
inline constexpr u32 kCategoryArmor = 2u;
inline constexpr u32 kCategoryAccessory = 3u;
inline constexpr u32 kCategoryVital = 4u;
inline constexpr u32 kSkillInkCategory = kCategoryConsumable;
inline constexpr u32 kSkillInkId = 88u;
inline constexpr usize kVitalItemCount = 16u;

// Retail BOF3 Vital Items (VITAL_ITEM_* from game/item.h).
enum class VitalItemId : u8 {
    Nothing = 0u,
    Flier = 1u,
    Wallet = 2u,
    Egg = 3u,
    Passport = 4u,
    GuildLetter = 5u,
    IdCard = 6u,
    GuildBadge = 7u,
    SystemDisk = 8u,
    Memo = 9u,
    SeaCharts = 10u,
    Key = 11u,
    CardKeyA = 12u,
    CardKeyB = 13u,
    OldPassport = 14u,
    FountainPen = 15u,
};

[[nodiscard]] StrView VitalItemName(u32 vital_id) noexcept;
[[nodiscard]] ::core::StrID MakeItemStackId(u32 category, u32 item_id);

struct ItemStack {
    ::core::StrID item_id{};
    i64 quantity = 0;
    i64 max_stack = kUnboundStackCap;
};

struct UniqueItem {
    ::core::StrID prototype_id{};
    Str display_name;
    i64 item_level = kDefaultItemLevel;
};

struct EquippedEntry {
    ::core::StrID slot_id{};
    UniqueItemId item_id = kInvalidUniqueItemId;
};

// Arbitrary named equipment slots (mods may define new slots without any fixed cap).
struct EquippedGear {
    ::core::SmallVector<EquippedEntry, kInlineGearSlotCapacity> slots{};

    [[nodiscard]] UniqueItemId Find(::core::StrID slot_id) const noexcept;
    [[nodiscard]] UniqueItemId find(::core::StrID slot_id) const noexcept { return Find(slot_id); }
};

struct Inventory {
    i64 currency = 0;
    ::core::SmallVector<ItemStack, kInlineInventoryCapacity> stacks{};
    ::core::memory::SlotMap<UniqueItem, UniqueItemTag> unique_items{};
    ::core::SmallVector<UniqueItemId, kInlineInventoryCapacity> carried_unique_items{};
    std::vector<u32> vital_items{};

    [[nodiscard]] UniqueItem* FindUnique(UniqueItemId id) noexcept { return unique_items.Find(id); }
    [[nodiscard]] const UniqueItem* FindUnique(UniqueItemId id) const noexcept { return unique_items.Find(id); }
    [[nodiscard]] bool ContainsUnique(UniqueItemId id) const noexcept { return unique_items.Contains(id); }
};

// Vital item helpers (Flier, Passport, Fountain Pen, etc.).
bool AddVitalItem(Inventory& inventory, u32 vital_id);
bool RemoveVitalItem(Inventory& inventory, u32 vital_id) noexcept;
[[nodiscard]] bool HasVitalItem(const Inventory& inventory, u32 vital_id) noexcept;
[[nodiscard]] inline bool HasVitalItem(const Inventory& inventory, VitalItemId id) noexcept {
    return HasVitalItem(inventory, static_cast<u32>(id));
}

// Adds stackable quantity, returning the actual amount added (unlimited when cap == 0).
i64 AddStack(Inventory& inventory, ::core::StrID item_id, i64 quantity, i64 max_stack = kUnboundStackCap);

// Removes stackable quantity if available, returning true on success.
bool RemoveStack(Inventory& inventory, ::core::StrID item_id, i64 quantity);

// Queries current count of a stackable item ID.
[[nodiscard]] i64 StackCount(const Inventory& inventory, ::core::StrID item_id) noexcept;

// Allocates a unique item in `inventory.unique_items` and appends its handle to carried items.
UniqueItemId CreateUniqueItem(Inventory& inventory, const UniqueItem& spec);

// Equips a carried unique item from `inventory` into `slot_id`, replacing any prior item in that slot.
bool EquipUniqueItem(EquippedGear& gear, StatModifierList& mods, bool& dirty_stats, Inventory& inventory,
                     ::core::StrID slot_id, UniqueItemId item_id);

// Unequips `slot_id`, detaches its stat modifiers, and returns the item handle to `inventory`.
Opt<UniqueItemId> UnequipSlot(EquippedGear& gear, StatModifierList& mods, bool& dirty_stats, Inventory& inventory,
                              ::core::StrID slot_id);

} // namespace bof3::party
