#include <bof3/assets/formats/area.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <algorithm>

namespace bof3::assets::formats {
namespace {

using namespace wire;
constexpr u32 kHeaderSize = 48;
constexpr usize kHeaderWords = kHeaderSize / 2;
constexpr usize kWordBytes = 4;
constexpr usize kWordAlignMask = kWordBytes - 1;
constexpr usize kCmdOpcodeOffset = 3;
constexpr usize kRectBytes = 4;
constexpr usize kQuadBytes = 8;
constexpr usize kMinCellBytes = 8;
constexpr u32 kTileGridField = 2;
constexpr u32 kTileCodesField = 20;
constexpr u32 kBankRectFieldBase = 4;
constexpr u32 kBankQuadFieldBase = 6;
constexpr u32 kBankFieldStride = 4;
constexpr u32 kColors0Field = 26;
constexpr u32 kColors1Field = 28;
constexpr u32 kScrollSeatField = 30;
constexpr usize kColors0Word = kColors0Field / 2;
constexpr usize kColors1Word = kColors1Field / 2;
constexpr usize kScrollSeatWord = kScrollSeatField / 2;
constexpr u32 kListFieldBase = 32;
constexpr u32 kCellsField = 36;
constexpr u32 kObjectsField = 40;
constexpr u32 kHeightsField = 42;
constexpr usize kList0Part = 8;
constexpr usize kList1Part = 9;
constexpr usize kObjectsPart = 10;
constexpr usize kCellsPart = 11;
constexpr std::array<u32, kMapQuadCornerCount> kQuadWriteOrder{1, 0, 3, 2};
constexpr std::array<u32, kMapReservedWordCount> kReservedOffsets{22, 24, 38, 44, 46};
constexpr std::array<u32, kMapReservedWordCount> kReservedWords{11, 12, 19, 22, 23};

void Check(bool valid) {
    if (!valid) throw std::runtime_error("invalid area map region length or offset");
}

usize Aligned(usize size) {
    return (size + kWordAlignMask) & ~kWordAlignMask;
}

std::vector<u32> Words(Bytes bytes) {
    std::vector<u32> result;
    for (usize i = 0; i < bytes.size(); i += kWordBytes) result.push_back(Read32(bytes, i));
    return result;
}

Bytes Terminated(Bytes bytes) {
    Check(bytes.size() >= kWordBytes && Read32(bytes, bytes.size() - kWordBytes) == 0);
    return bytes.first(bytes.size() - kWordBytes);
}

std::vector<MapCommand> Commands(Bytes bytes) {
    std::vector<MapCommand> result;
    while (!bytes.empty()) {
        Check(bytes.size() >= kWordBytes);
        auto size = static_cast<u32>(kWordBytes) * Octet(bytes, 2);
        Check(size >= kWordBytes && size <= bytes.size());
        result.push_back(
            {Read16(bytes, 0), Octet(bytes, kCmdOpcodeOffset), Words(bytes.subspan(kWordBytes, size - kWordBytes))});
        bytes = bytes.subspan(size);
    }
    return result;
}

void ReadBank(MapBank& bank, Bytes rectangles, Bytes quads) {
    Check(quads.size() % kQuadBytes == 0);
    for (usize i = 0; i < rectangles.size(); i += kRectBytes)
        bank.rectangles.push_back({Octet(rectangles, i + kCmdOpcodeOffset), Octet(rectangles, i + 2),
                                   Octet(rectangles, i + 1), Octet(rectangles, i)});
    for (usize i = 0; i < quads.size(); i += kQuadBytes) {
        auto& quad = bank.quads.emplace_back();
        for (u32 j = 0; j < kMapQuadCornerCount; ++j) {
            auto pos = i + (j ^ 1) * 2;
            quad[j] = {Octet(quads, pos + 1), Octet(quads, pos)};
        }
    }
}

void ReadTiles(MapLayout& map, Bytes bytes, usize grid, usize end) {
    auto count = usize{map.width} * map.height;
    auto codes = kHeaderSize + kMapTileCornerCount * count;
    auto descriptors = grid + Aligned(2 * count);
    Check(count && Read16(bytes, kTileCodesField) * kWordBytes == codes && grid == codes + Aligned(count));
    Check(descriptors <= end && end <= bytes.size());
    for (usize i = 0; i < count; ++i) {
        auto& tile = map.tiles.emplace_back();
        for (u32 j = 0; j < kMapTileCornerCount; ++j)
            tile.corners[j] = static_cast<i8>(bytes[kHeaderSize + kMapTileCornerCount * i + j]);
        tile.code = Octet(bytes, codes + i);
        tile.grid = Read16(bytes, grid + 2 * i);
    }
    map.code_padding.assign(bytes.begin() + codes + count, bytes.begin() + grid);
    map.grid_padding.assign(bytes.begin() + grid + 2 * count, bytes.begin() + descriptors);
    map.descriptors = Words(bytes.subspan(descriptors, end - descriptors));
}

void WriteCommands(Buffer& out, const std::vector<MapCommand>& list) {
    for (const auto& command : list) {
        Put16(out, command.head);
        out.push_back(static_cast<std::byte>(1 + command.operands.size()));
        out.push_back(std::byte{command.opcode});
        for (auto word : command.operands) Put32(out, word);
    }
}

void MarkOffset(std::array<u16, kHeaderWords>& header, u32 pos, usize size) {
    header[pos / 2] = static_cast<u16>((size + kHeaderSize) / kWordBytes);
}

void WriteTiles(Buffer& out, std::array<u16, kHeaderWords>& header, const MapLayout& map) {
    for (const auto& tile : map.tiles)
        for (auto h : tile.corners) out.push_back(static_cast<std::byte>(h));
    MarkOffset(header, kTileCodesField, out.size());
    for (const auto& tile : map.tiles) out.push_back(std::byte{tile.code});
    Append(out, map.code_padding);
    MarkOffset(header, kTileGridField, out.size());
    for (const auto& tile : map.tiles) Put16(out, tile.grid);
    Append(out, map.grid_padding);
    for (auto word : map.descriptors) Put32(out, word);
}

void WriteBanks(Buffer& out, std::array<u16, kHeaderWords>& header, const MapLayout& map) {
    for (u32 i = 0; i < kMapBankCount; ++i) {
        MarkOffset(header, kBankRectFieldBase + kBankFieldStride * i, out.size());
        for (auto r : map.banks[i].rectangles)
            out.insert(out.end(), {std::byte{r.dv}, std::byte{r.du}, std::byte{r.v}, std::byte{r.u}});
        MarkOffset(header, kBankQuadFieldBase + kBankFieldStride * i, out.size());
        for (auto quad : map.banks[i].quads)
            for (auto j : kQuadWriteOrder) out.insert(out.end(), {std::byte{quad[j].v}, std::byte{quad[j].u}});
    }
}

void WriteObjects(Buffer& out, const std::vector<MapObject>& objects) {
    for (const auto& object : objects) {
        Put16(out, object.tag);
        Put16(out, object.words.size());
        for (auto word : object.words) Put32(out, word);
    }
    Put32(out, 0);
}

void WriteCells(Buffer& out, const std::vector<MapCell>& cells) {
    for (const auto& cell : cells) {
        out.insert(out.end(), {std::byte{cell.y}, std::byte{cell.x}});
        usize size = 1;
        for (const auto& command : cell.commands) size += 1 + command.operands.size();
        Put16(out, size);
        WriteCommands(out, cell.commands);
    }
    Put32(out, 0);
}

} // namespace

AreaMap ParseArea(wire::Bytes bytes) {
    Check(bytes.size() >= kHeaderSize);
    AreaMap result;
    auto& map = result.m_layout;
    map.width = Octet(bytes, 0);
    map.height = Octet(bytes, 1);
    for (usize i = 0; i < kMapReservedWordCount; ++i) map.reserved[i] = Read16(bytes, kReservedOffsets[i]);
    map.colors = {Read16(bytes, kColors0Field), Read16(bytes, kColors1Field)};
    map.scroll_seat = Read16(bytes, kScrollSeatField);

    // The cell and object offsets appear in the reverse of their physical order.
    constexpr u32 kFields[]{4, 6, 8, 10, 12, 14, 16, 18, 32, 34, 40, 36, 42};
    std::array<usize, std::size(kFields)> starts;
    std::ranges::transform(kFields, starts.begin(), [&](u32 pos) { return Read16(bytes, pos) * kWordBytes; });
    Check(std::ranges::is_sorted(starts) && starts.back() <= bytes.size());
    auto part = [&](usize i) { return bytes.subspan(starts[i], starts[i + 1] - starts[i]); };
    ReadTiles(map, bytes, kWordBytes * Read16(bytes, kTileGridField), starts.front());
    for (u32 i = 0; i < kMapBankCount; ++i) ReadBank(map.banks[i], part(i * 2), part(i * 2 + 1));
    map.lists = {Commands(Terminated(part(kList0Part))), Commands(Terminated(part(kList1Part)))};
    auto objects = Terminated(part(kObjectsPart));
    while (!objects.empty()) {
        usize size = kWordBytes + kWordBytes * Read16(objects, 2);
        Check(size <= objects.size() && Read32(objects, 0) != 0);
        map.objects.push_back({Read16(objects, 0), Words(objects.subspan(kWordBytes, size - kWordBytes))});
        objects = objects.subspan(size);
    }
    auto cells = Terminated(part(kCellsPart));
    while (!cells.empty()) {
        usize size = kWordBytes * Read16(cells, 2);
        Check(size >= kMinCellBytes && size <= cells.size());
        map.cells.push_back({Octet(cells, 1), Octet(cells, 0), Commands(cells.subspan(kWordBytes, size - kWordBytes))});
        cells = cells.subspan(size);
    }
    auto tail = bytes.subspan(starts.back());
    Check(tail.empty() || tail.size() == map.tiles.size());
    map.heights.assign(tail.begin(), tail.end());
    return result;
}

wire::Buffer EncodeArea(const AreaMap& area) {
    const auto& map = area.Layout();
    Buffer out;
    std::array<u16, kHeaderWords> header{};
    header[0] = map.width | (map.height << wire::kBitsPerByte);
    header[kColors0Word] = map.colors[0];
    header[kColors1Word] = map.colors[1];
    header[kScrollSeatWord] = map.scroll_seat;
    for (u32 i = 0; i < map.reserved.size(); ++i) header[kReservedWords[i]] = map.reserved[i];

    WriteTiles(out, header, map);
    WriteBanks(out, header, map);
    for (u32 i = 0; i < map.lists.size(); ++i) {
        MarkOffset(header, kListFieldBase + 2 * i, out.size());
        WriteCommands(out, map.lists[i]);
        Put32(out, 0);
    }
    MarkOffset(header, kObjectsField, out.size());
    WriteObjects(out, map.objects);
    MarkOffset(header, kCellsField, out.size());
    WriteCells(out, map.cells);
    MarkOffset(header, kHeightsField, out.size());
    Append(out, map.heights);
    Buffer result;
    for (auto word : header) Put16(result, word);
    Append(result, out);
    return result;
}

} // namespace bof3::assets::formats
