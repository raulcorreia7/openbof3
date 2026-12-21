#include <content/retail/abilities.hpp>

#include "wire/wire.hpp"

#include <algorithm>
#include <utility>

namespace content::retail {
namespace {

void check_count(std::size_t count) {
    if (count == 0 || count > 256) throw std::runtime_error("invalid ability count for byte indices");
}

} // namespace

AbilityTable parse_abilities(wire::Bytes payload, std::size_t offset, std::size_t count) {
    check_count(count);
    if (offset > payload.size() || count > (payload.size() - offset) / 20)
        throw std::runtime_error("truncated ability table");
    std::vector<Ability> rows(count);
    auto pos = offset;
    for (auto& row : rows) {
        std::ranges::copy(payload.subspan(pos, 12), row.name.begin());
        pos += 12;
        for (auto* field : {&row.flags, &row.type, &row.cost, &row.power, &row.elements, &row.ability_flags})
            *field = std::to_integer<std::uint8_t>(payload[pos++]);
        std::ranges::copy(payload.subspan(pos, 2), row.reserved.begin());
        pos += 2;
    }
    return {std::move(rows), {payload.begin(), payload.begin() + offset}, {payload.begin() + pos, payload.end()}};
}

wire::Buffer encode_abilities(const AbilityTable& table) {
    check_count(table.rows.size());
    auto bytes = table.prefix;
    for (const auto& row : table.rows) {
        wire::append(bytes, row.name);
        for (auto field : {row.flags, row.type, row.cost, row.power, row.elements, row.ability_flags})
            bytes.push_back(std::byte{field});
        wire::append(bytes, row.reserved);
    }
    wire::append(bytes, table.suffix);
    return bytes;
}

} // namespace content::retail
