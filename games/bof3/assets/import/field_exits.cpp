#include "field_exits.hpp"

#include <bof3/assets/formats/addresses.hpp>
#include <engine/core/bytes.hpp>

#include "field_records.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>

namespace bof3::assets::import {
namespace {

using core::LoadLe;
using core::StoreLe;
using core::u16;
using core::u32;
using Bytes = std::span<const byte>;

constexpr usize kExitRow = 12;
constexpr usize kTablePointer = 0x20;
constexpr usize kTableCount = 0x30;
constexpr usize kDestAreaOffset = 2;
constexpr usize kDestXOffset = 4;
constexpr usize kDestYOffset = 6;
constexpr usize kExitAxisOffset = 8;
constexpr usize kExitLengthOffset = 9;
constexpr usize kDestFacingOffset = 10;
constexpr usize kExitReservedOffset = 11;
constexpr byte kFacingMask{15};
constexpr byte kMaxFacings{8};
constexpr u32 kHalfCellAlignMask = 127u;
constexpr u32 kHalfCellUnits = 128u;
constexpr u32 kCellUnits = 256u;
constexpr u32 kProgram = bof3::assets::formats::kUsaAddresses.modules[6];
// The load record encodes the last row index in one byte.
constexpr usize kMaxExitRows = std::numeric_limits<u8>::max() + 1u;

struct Destination {
    u16 area;
    u16 x;
    u16 y;
    byte facing;

    bool operator==(const Destination&) const = default;
};

Destination ReadDestination(Bytes row) noexcept {
    return {LoadLe<u16>(row.data() + kDestAreaOffset), LoadLe<u16>(row.data() + kDestXOffset),
            LoadLe<u16>(row.data() + kDestYOffset), row[kDestFacingOffset]};
}

void WriteDestination(std::span<byte> row, Destination target) noexcept {
    StoreLe<u16>(row.data() + kDestAreaOffset, target.area);
    StoreLe<u16>(row.data() + kDestXOffset, target.x);
    StoreLe<u16>(row.data() + kDestYOffset, target.y);
    row[kDestFacingOffset] = target.facing;
}

bool DirectExit(Bytes row, u32 area, u8 width, u8 height) noexcept {
    const auto x = std::to_integer<u32>(row[0]);
    const auto y = std::to_integer<u32>(row[1]);
    const auto vertical = std::to_integer<u8>(row[kExitAxisOffset]);
    const auto length = std::to_integer<u32>(row[kExitLengthOffset]);
    if (x >= width || y >= height || vertical > 1 || !length) return false;
    if (vertical ? y + length > height : x + length > width) return false;

    const auto to = ReadDestination(row);
    if (to.area >= field::kAreaCount || (to.facing & kFacingMask) >= kMaxFacings) return false;
    if ((to.x | to.y) & kHalfCellAlignMask) return false;
    // Within this area a half-cell coordinate must also fit its upper neighbour.
    return to.area != area ||
           ((to.x + kHalfCellUnits) / kCellUnits < width && (to.y + kHalfCellUnits) / kCellUnits < height);
}

struct ExitTable {
    usize start;
    usize rows;
    u32 area;
};

std::optional<ExitTable> FindExitTable(Bytes original, Bytes candidate, usize setup, usize load) noexcept {
    if (original.size() - load <= kTableCount) return std::nullopt;
    const auto module = LoadLe<u32>(original.data());
    if (module < field::kFirstAreaModule || module - field::kFirstAreaModule >= field::kAreaCount) return std::nullopt;

    const auto address = LoadLe<u32>(original.data() + load + kTablePointer);
    if (address < kProgram) return std::nullopt;
    const auto start = static_cast<usize>(address - kProgram);
    const auto rows = std::to_integer<usize>(original[load + kTableCount]) + 1;
    if (start < sizeof(u32) || start % sizeof(u32) || start > setup || rows > (setup - start) / kExitRow)
        return std::nullopt;

    const auto end = start + rows * kExitRow;
    if (!std::ranges::equal(original.first(start), candidate.first(start)) ||
        !std::ranges::equal(original.subspan(end, setup - end), candidate.subspan(end, setup - end)))
        return std::nullopt;
    return ExitTable{start, rows, module - field::kFirstAreaModule};
}

bool SameTrigger(Bytes before, Bytes after) noexcept {
    return before[0] == after[0] && before[1] == after[1] && before[kExitAxisOffset] == after[kExitAxisOffset] &&
           before[kExitLengthOffset] == after[kExitLengthOffset] &&
           before[kExitReservedOffset] == after[kExitReservedOffset];
}

usize CollectExitDonors(Bytes exits, u32 area, u8 width, u8 height, std::array<Destination, kMaxExitRows>& targets) {
    usize count = 0;
    for (usize at = 0; at < exits.size(); at += kExitRow) {
        const auto row = exits.subspan(at, kExitRow);
        if (DirectExit(row, area, width, height)) targets[count++] = ReadDestination(row);
    }
    return count;
}

bool ResolveExitSources(Bytes exits, Bytes replacements, const ExitTable& table, u8 width, u8 height,
                        std::span<const Destination> donors, std::array<usize, kMaxExitRows>& sources) noexcept {
    const usize count = donors.size();
    for (usize i = 0; i < table.rows; ++i) {
        const auto before = exits.subspan(i * kExitRow, kExitRow);
        const auto after = replacements.subspan(i * kExitRow, kExitRow);
        sources[i] = count;
        if (std::ranges::equal(before, after)) continue;
        if (!SameTrigger(before, after) || !DirectExit(before, table.area, width, height)) return false;
        const auto donor = std::ranges::find(donors, ReadDestination(after));
        if (donor == donors.end()) return false;
        sources[i] = static_cast<usize>(donor - donors.begin());
    }
    return true;
}

} // namespace

bool ApplyExitChanges(std::span<byte> original, Bytes candidate, usize setup_start, usize area_load, u8 width,
                      u8 height) noexcept {
    if (original.size() != candidate.size() || setup_start < sizeof(u32) || setup_start % sizeof(u32) ||
        setup_start >= area_load || area_load >= original.size())
        return false;
    if (!std::ranges::equal(original.subspan(area_load), candidate.subspan(area_load))) return false;
    if (std::ranges::equal(original.first(setup_start), candidate.first(setup_start))) return true;

    const auto table = FindExitTable(original, candidate, setup_start, area_load);
    if (!table) return false;
    const auto exits = original.subspan(table->start, table->rows * kExitRow);
    const auto replacements = candidate.subspan(table->start, exits.size());
    std::array<Destination, kMaxExitRows> targets{};
    const usize count = CollectExitDonors(exits, table->area, width, height, targets);
    // Snapshot donor targets before validation so swaps cannot cascade or partially apply.
    const std::span<const Destination> donors{targets.data(), count};
    std::array<usize, kMaxExitRows> sources{};
    if (!ResolveExitSources(exits, replacements, *table, width, height, donors, sources)) return false;
    for (usize i = 0; i < table->rows; ++i) {
        if (sources[i] != count) WriteDestination(exits.subspan(i * kExitRow, kExitRow), donors[sources[i]]);
    }
    return true;
}

} // namespace bof3::assets::import
