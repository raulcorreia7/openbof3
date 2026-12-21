#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

enum class ShopCategory : u8 { item = 0, weapon = 1, armor = 2, accessory = 3, vital = 4, empty = 0xff };

struct ShopSlot {
    ShopCategory category;
    u8 index;
};

struct ShopDefinition {
    u8 count;
    std::array<ShopSlot, 11> slots;
};

// Category sizes follow ShopCategory order. Offsets are relative to the payload.
struct ShopProfile {
    usize offset;
    usize count;
    std::array<usize, 5> category_sizes;
};

inline constexpr ShopProfile usa_shops{0x3528c - 0x800, 40, {92, 83, 68, 52, 16}};

// Row position is the retail shop ID. Only the profile's rows are serialized.
class ShopTable {
public:
    using Rows = std::array<ShopDefinition, 40>;
    explicit ShopTable(const Rows& rows, ShopProfile profile = usa_shops);
    const ShopProfile& profile() const& { return profile_; }
    const Rows& rows() const& { return rows_; }

private:
    Rows rows_;
    ShopProfile profile_;
};

// Registry representation retains the surrounding entry for rebuilding.
struct ShopPayload {
    ShopTable table;
    std::vector<std::byte> base;
};

ShopTable parse_shops(std::span<const std::byte> game_payload, ShopProfile profile = usa_shops);
void encode_shops(const ShopTable& shops, std::span<std::byte> game_payload);

} // namespace content::retail
