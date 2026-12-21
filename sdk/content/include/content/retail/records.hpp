#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

enum class ShopCategory : std::uint8_t { item = 0, weapon = 1, armor = 2, accessory = 3, vital = 4, empty = 0xff };

struct ShopSlot {
    ShopCategory category;
    std::uint8_t index;
};

struct ShopDefinition {
    std::uint8_t count;
    std::array<ShopSlot, 11> slots;
};

// Category sizes follow ShopCategory order. Offsets are relative to the payload.
struct ShopProfile {
    std::size_t offset;
    std::size_t count;
    std::array<std::size_t, 5> category_sizes;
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
