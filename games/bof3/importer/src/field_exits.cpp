#include "field_exits.hpp"

#include <bof3/content/retail/addresses.hpp>
#include <engine/base/bytes.hpp>

#include "field_records.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>

namespace bof3::importer {
namespace {

using core::load_le;
using core::store_le;
using core::u16;
using core::u32;
using Bytes = std::span<const byte>;

constexpr usize kExitRow = 12;
constexpr usize kTablePointer = 0x20;
constexpr usize kTableCount = 0x30;
constexpr u32 kProgram = bof3::retail::usa_addresses.modules[6];
// The load record encodes the last row index in one byte.
constexpr usize kMaxExitRows = std::numeric_limits<u8>::max() + 1u;

struct Destination {
    u16 area;
    u16 x;
    u16 y;
    byte facing;

    bool operator==(const Destination&) const = default;
};

Destination destination(Bytes row) noexcept {
    return {load_le<u16>(row.data() + 2), load_le<u16>(row.data() + 4), load_le<u16>(row.data() + 6), row[10]};
}

void write_destination(std::span<byte> row, Destination target) noexcept {
    store_le<u16>(row.data() + 2, target.area);
    store_le<u16>(row.data() + 4, target.x);
    store_le<u16>(row.data() + 6, target.y);
    row[10] = target.facing;
}

bool direct_exit(Bytes row, u32 area, u8 width, u8 height) noexcept {
    const auto x = std::to_integer<u32>(row[0]);
    const auto y = std::to_integer<u32>(row[1]);
    const auto vertical = std::to_integer<u8>(row[8]);
    const auto length = std::to_integer<u32>(row[9]);
    if (x >= width || y >= height || vertical > 1 || !length) return false;
    if (vertical ? y + length > height : x + length > width) return false;

    const auto to = destination(row);
    if (to.area >= field::area_count || (to.facing & byte{15}) >= byte{8}) return false;
    if ((to.x | to.y) & 127u) return false;
    // Within this area a half-cell coordinate must also fit its upper neighbour.
    return to.area != area || ((to.x + 128u) / 256u < width && (to.y + 128u) / 256u < height);
}

struct ExitTable {
    usize start;
    usize rows;
    u32 area;
};

std::optional<ExitTable> exit_table(Bytes original, Bytes candidate, usize setup, usize load) noexcept {
    if (original.size() - load <= kTableCount) return std::nullopt;
    const auto module = load_le<u32>(original.data());
    if (module < field::first_area_module || module - field::first_area_module >= field::area_count)
        return std::nullopt;

    const auto address = load_le<u32>(original.data() + load + kTablePointer);
    if (address < kProgram) return std::nullopt;
    const auto start = static_cast<usize>(address - kProgram);
    const auto rows = std::to_integer<usize>(original[load + kTableCount]) + 1;
    if (start < sizeof(u32) || start % sizeof(u32) || start > setup || rows > (setup - start) / kExitRow)
        return std::nullopt;

    const auto end = start + rows * kExitRow;
    if (!std::ranges::equal(original.first(start), candidate.first(start)) ||
        !std::ranges::equal(original.subspan(end, setup - end), candidate.subspan(end, setup - end)))
        return std::nullopt;
    return ExitTable{start, rows, module - field::first_area_module};
}

bool same_trigger(Bytes before, Bytes after) noexcept {
    return before[0] == after[0] && before[1] == after[1] && before[8] == after[8] && before[9] == after[9] &&
           before[11] == after[11];
}

usize collect_exit_donors(Bytes exits, u32 area, u8 width, u8 height, std::array<Destination, kMaxExitRows>& targets) {
    usize count = 0;
    for (usize at = 0; at < exits.size(); at += kExitRow) {
        const auto row = exits.subspan(at, kExitRow);
        if (direct_exit(row, area, width, height)) targets[count++] = destination(row);
    }
    return count;
}

bool resolve_exit_sources(Bytes exits, Bytes replacements, const ExitTable& table, u8 width, u8 height,
                          std::span<const Destination> donors, std::array<usize, kMaxExitRows>& sources) noexcept {
    const usize count = donors.size();
    for (usize i = 0; i < table.rows; ++i) {
        const auto before = exits.subspan(i * kExitRow, kExitRow);
        const auto after = replacements.subspan(i * kExitRow, kExitRow);
        sources[i] = count;
        if (std::ranges::equal(before, after)) continue;
        if (!same_trigger(before, after) || !direct_exit(before, table.area, width, height)) return false;
        const auto donor = std::ranges::find(donors, destination(after));
        if (donor == donors.end()) return false;
        sources[i] = static_cast<usize>(donor - donors.begin());
    }
    return true;
}

} // namespace

bool apply_exit_changes(std::span<byte> original, Bytes candidate, usize setup_start, usize area_load, u8 width,
                        u8 height) noexcept {
    if (original.size() != candidate.size() || setup_start < sizeof(u32) || setup_start % sizeof(u32) ||
        setup_start >= area_load || area_load >= original.size())
        return false;
    if (!std::ranges::equal(original.subspan(area_load), candidate.subspan(area_load))) return false;
    if (std::ranges::equal(original.first(setup_start), candidate.first(setup_start))) return true;

    const auto table = exit_table(original, candidate, setup_start, area_load);
    if (!table) return false;
    const auto exits = original.subspan(table->start, table->rows * kExitRow);
    const auto replacements = candidate.subspan(table->start, exits.size());
    std::array<Destination, kMaxExitRows> targets{};
    const usize count = collect_exit_donors(exits, table->area, width, height, targets);
    // Snapshot donor targets before validation so swaps cannot cascade or partially apply.
    const std::span<const Destination> donors{targets.data(), count};
    std::array<usize, kMaxExitRows> sources{};
    if (!resolve_exit_sources(exits, replacements, *table, width, height, donors, sources)) return false;
    for (usize i = 0; i < table->rows; ++i) {
        if (sources[i] != count) write_destination(exits.subspan(i * kExitRow, kExitRow), donors[sources[i]]);
    }
    return true;
}

} // namespace bof3::importer
