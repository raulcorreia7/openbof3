#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u8;
using ::core::usize;
enum class ShopCategory : u8 { Item = 0, Weapon = 1, Armor = 2, Accessory = 3, Vital = 4, Empty = 0xff };

struct ShopSlot {
    ShopCategory category;
    u8 index;
};

inline constexpr usize kShopSlotCount = 11;
inline constexpr usize kShopCategoryCount = 5;
inline constexpr usize kUsaShopCount = 40;

struct ShopDefinition {
    u8 count;
    std::array<ShopSlot, kShopSlotCount> slots;
};

// Category sizes follow ShopCategory order. Offsets are relative to the payload.
struct ShopProfile {
    usize offset;
    usize count;
    std::array<usize, kShopCategoryCount> category_sizes;
};

inline constexpr ShopProfile kUsaShops{0x3528c - 0x800, kUsaShopCount, {92, 83, 68, 52, 16}};

// Row position is the retail shop ID. Only the profile's rows are serialized.
class ShopTable {
public:
    using Rows = std::array<ShopDefinition, kUsaShopCount>;
    explicit ShopTable(const Rows& rows, ShopProfile profile = kUsaShops);
    const ShopProfile& Profile() const& { return m_profile; }
    const Rows& GetRows() const& { return m_rows; }

private:
    Rows m_rows;
    ShopProfile m_profile;
};

// Registry representation retains the surrounding entry for rebuilding.
struct ShopPayload {
    ShopTable table;
    std::vector<std::byte> base;
};

ShopTable ParseShops(std::span<const std::byte> game_payload, ShopProfile profile = kUsaShops);
void EncodeShops(const ShopTable& shops, std::span<std::byte> game_payload);

} // namespace bof3::assets::formats
