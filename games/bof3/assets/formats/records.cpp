#include <bof3/assets/formats/records.hpp>

#include <stdexcept>
#include <string>

namespace bof3::assets::formats {
namespace {

constexpr usize kShopSize = 23;
constexpr usize kMaxCategoryEntries = 256;

void CheckProfile(const ShopProfile& profile) {
    if (!profile.count || profile.count > ShopTable::Rows{}.size()) throw std::runtime_error("invalid shop table size");
    for (auto size : profile.category_sizes)
        if (size > kMaxCategoryEntries) throw std::runtime_error("item table exceeds byte index range");
}

void CheckExtent(usize size, const ShopProfile& profile) {
    if (profile.offset > size || profile.count > (size - profile.offset) / kShopSize)
        throw std::runtime_error("GAME entry 0 ends before the last shop");
}

bool ValidReference(ShopSlot slot, const ShopProfile& profile) {
    // Category order differs from the physical order of the five item tables.
    const auto& limits = profile.category_sizes;
    auto category = static_cast<u8>(slot.category);
    return category < limits.size() && slot.index < limits[category];
}

} // namespace

ShopTable::ShopTable(const Rows& rows, ShopProfile profile) : m_rows(rows), m_profile(profile) {
    CheckProfile(profile);
    for (usize id = 0; id < profile.count; ++id) {
        const auto& row = rows[id];
        if (row.count > row.slots.size()) throw std::runtime_error("invalid count in shop " + std::to_string(id));
        for (usize i = 0; i < row.count; ++i) {
            if (!ValidReference(row.slots[i], profile))
                throw std::runtime_error("invalid item in shop " + std::to_string(id) + " slot " + std::to_string(i));
        }
    }
}

ShopTable ParseShops(std::span<const std::byte> game_payload, ShopProfile profile) {
    CheckProfile(profile);
    CheckExtent(game_payload.size(), profile);
    ShopTable::Rows rows{};
    usize pos = profile.offset;
    for (auto& row : std::span(rows).first(profile.count)) {
        row.count = std::to_integer<u8>(game_payload[pos++]);
        for (auto& slot : row.slots) {
            slot.category = static_cast<ShopCategory>(game_payload[pos++]);
            slot.index = std::to_integer<u8>(game_payload[pos++]);
        }
    }
    return ShopTable(rows, profile);
}

void EncodeShops(const ShopTable& shops, std::span<std::byte> game_payload) {
    const auto& profile = shops.Profile();
    CheckExtent(game_payload.size(), profile);
    usize pos = profile.offset;
    for (const auto& row : std::span(shops.GetRows()).first(profile.count)) {
        game_payload[pos++] = std::byte{row.count};
        for (auto slot : row.slots) {
            game_payload[pos++] = static_cast<std::byte>(slot.category);
            game_payload[pos++] = std::byte{slot.index};
        }
    }
}

} // namespace bof3::assets::formats
