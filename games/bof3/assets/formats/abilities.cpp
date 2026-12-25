#include <bof3/assets/formats/abilities.hpp>

#include "wire.hpp"

#include <algorithm>
#include <utility>

namespace bof3::assets::formats {
namespace {

constexpr usize kMaxAbilityCount = 256;
constexpr usize kAbilityRowBytes = 20;

void CheckCount(usize count) {
    if (count == 0 || count > kMaxAbilityCount) throw std::runtime_error("invalid ability count for byte indices");
}

} // namespace

AbilityTable ParseAbilities(wire::Bytes payload, usize offset, usize count) {
    CheckCount(count);
    if (offset > payload.size() || count > (payload.size() - offset) / kAbilityRowBytes)
        throw std::runtime_error("truncated ability table");
    std::vector<Ability> rows(count);
    auto pos = offset;
    for (auto& row : rows) {
        std::ranges::copy(payload.subspan(pos, kAbilityNameBytes), row.name.begin());
        pos += kAbilityNameBytes;
        for (auto* field : {&row.flags, &row.type, &row.cost, &row.power, &row.elements, &row.ability_flags})
            *field = std::to_integer<u8>(payload[pos++]);
        std::ranges::copy(payload.subspan(pos, 2), row.reserved.begin());
        pos += 2;
    }
    return {std::move(rows), {payload.begin(), payload.begin() + offset}, {payload.begin() + pos, payload.end()}};
}

wire::Buffer EncodeAbilities(const AbilityTable& table) {
    CheckCount(table.rows.size());
    auto bytes = table.prefix;
    for (const auto& row : table.rows) {
        wire::Append(bytes, row.name);
        for (auto field : {row.flags, row.type, row.cost, row.power, row.elements, row.ability_flags})
            bytes.push_back(std::byte{field});
        wire::Append(bytes, row.reserved);
    }
    wire::Append(bytes, table.suffix);
    return bytes;
}

} // namespace bof3::assets::formats
