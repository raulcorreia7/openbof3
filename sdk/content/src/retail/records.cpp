#include <content/retail/records.hpp>

#include <stdexcept>
#include <string>

namespace content::retail {
namespace {

constexpr std::size_t shop_size = 23;

void check_profile(const ShopProfile& profile) {
    if (!profile.count || profile.count > ShopTable::Rows{}.size()) throw std::runtime_error("invalid shop table size");
    for (auto size : profile.category_sizes)
        if (size > 256) throw std::runtime_error("item table exceeds byte index range");
}

void check_extent(std::size_t size, const ShopProfile& profile) {
    if (profile.offset > size || profile.count > (size - profile.offset) / shop_size)
        throw std::runtime_error("GAME entry 0 ends before the last shop");
}

bool valid_reference(ShopSlot slot, const ShopProfile& profile) {
    // Category order differs from the physical order of the five item tables.
    const auto& limits = profile.category_sizes;
    auto category = static_cast<std::uint8_t>(slot.category);
    return category < limits.size() && slot.index < limits[category];
}

} // namespace

ShopTable::ShopTable(const Rows& rows, ShopProfile profile) : rows_(rows), profile_(profile) {
    check_profile(profile);
    for (std::size_t id = 0; id < profile.count; ++id) {
        const auto& row = rows[id];
        if (row.count > row.slots.size()) throw std::runtime_error("invalid count in shop " + std::to_string(id));
        for (std::size_t i = 0; i < row.count; ++i) {
            if (!valid_reference(row.slots[i], profile))
                throw std::runtime_error("invalid item in shop " + std::to_string(id) + " slot " + std::to_string(i));
        }
    }
}

ShopTable parse_shops(std::span<const std::byte> game_payload, ShopProfile profile) {
    check_profile(profile);
    check_extent(game_payload.size(), profile);
    ShopTable::Rows rows{};
    std::size_t pos = profile.offset;
    for (auto& row : std::span(rows).first(profile.count)) {
        row.count = std::to_integer<std::uint8_t>(game_payload[pos++]);
        for (auto& slot : row.slots) {
            slot.category = static_cast<ShopCategory>(game_payload[pos++]);
            slot.index = std::to_integer<std::uint8_t>(game_payload[pos++]);
        }
    }
    return ShopTable(rows, profile);
}

void encode_shops(const ShopTable& shops, std::span<std::byte> game_payload) {
    const auto& profile = shops.profile();
    check_extent(game_payload.size(), profile);
    std::size_t pos = profile.offset;
    for (const auto& row : std::span(shops.rows()).first(profile.count)) {
        game_payload[pos++] = std::byte{row.count};
        for (auto slot : row.slots) {
            game_payload[pos++] = static_cast<std::byte>(slot.category);
            game_payload[pos++] = std::byte{slot.index};
        }
    }
}

} // namespace content::retail
