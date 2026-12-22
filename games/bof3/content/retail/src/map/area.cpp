#include <bof3/content/retail/area.hpp>
#include <engine/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <algorithm>

namespace bof3::retail {
namespace {

using namespace wire;
constexpr u32 kHeaderSize = 48;

void Check(bool valid) {
    if (!valid) throw std::runtime_error("invalid area map region length or offset");
}

usize Aligned(usize size) {
    return (size + 3) & ~usize{3};
}

std::vector<u32> Words(Bytes bytes) {
    std::vector<u32> result;
    for (usize i = 0; i < bytes.size(); i += 4) result.push_back(Read32(bytes, i));
    return result;
}

Bytes Terminated(Bytes bytes) {
    Check(bytes.size() >= 4 && Read32(bytes, bytes.size() - 4) == 0);
    return bytes.first(bytes.size() - 4);
}

std::vector<MapCommand> Commands(Bytes bytes) {
    std::vector<MapCommand> result;
    while (!bytes.empty()) {
        Check(bytes.size() >= 4);
        auto size = 4u * Octet(bytes, 2);
        Check(size >= 4 && size <= bytes.size());
        result.push_back({Read16(bytes, 0), Octet(bytes, 3), Words(bytes.subspan(4, size - 4))});
        bytes = bytes.subspan(size);
    }
    return result;
}

void ReadBank(MapBank& bank, Bytes rectangles, Bytes quads) {
    Check(quads.size() % 8 == 0);
    for (usize i = 0; i < rectangles.size(); i += 4)
        bank.rectangles.push_back(
            {Octet(rectangles, i + 3), Octet(rectangles, i + 2), Octet(rectangles, i + 1), Octet(rectangles, i)});
    for (usize i = 0; i < quads.size(); i += 8) {
        auto& quad = bank.quads.emplace_back();
        for (u32 j = 0; j < 4; ++j) {
            auto pos = i + (j ^ 1) * 2;
            quad[j] = {Octet(quads, pos + 1), Octet(quads, pos)};
        }
    }
}

void ReadTiles(MapLayout& map, Bytes bytes, usize grid, usize end) {
    auto count = usize{map.width} * map.height;
    auto codes = kHeaderSize + 4 * count;
    auto descriptors = grid + Aligned(2 * count);
    Check(count && Read16(bytes, 20) * 4u == codes && grid == codes + Aligned(count));
    Check(descriptors <= end && end <= bytes.size());
    for (usize i = 0; i < count; ++i) {
        auto& tile = map.tiles.emplace_back();
        for (u32 j = 0; j < 4; ++j) tile.corners[j] = static_cast<i8>(bytes[kHeaderSize + 4 * i + j]);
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

void MarkOffset(std::array<u16, 24>& header, u32 pos, usize size) {
    header[pos / 2] = static_cast<u16>((size + kHeaderSize) / 4);
}

void WriteTiles(Buffer& out, std::array<u16, 24>& header, const MapLayout& map) {
    for (const auto& tile : map.tiles)
        for (auto h : tile.corners) out.push_back(static_cast<std::byte>(h));
    MarkOffset(header, 20, out.size());
    for (const auto& tile : map.tiles) out.push_back(std::byte{tile.code});
    Append(out, map.code_padding);
    MarkOffset(header, 2, out.size());
    for (const auto& tile : map.tiles) Put16(out, tile.grid);
    Append(out, map.grid_padding);
    for (auto word : map.descriptors) Put32(out, word);
}

void WriteBanks(Buffer& out, std::array<u16, 24>& header, const MapLayout& map) {
    for (u32 i = 0; i < 4; ++i) {
        MarkOffset(header, 4 + 4 * i, out.size());
        for (auto r : map.banks[i].rectangles)
            out.insert(out.end(), {std::byte{r.dv}, std::byte{r.du}, std::byte{r.v}, std::byte{r.u}});
        MarkOffset(header, 6 + 4 * i, out.size());
        for (auto quad : map.banks[i].quads)
            for (auto j : {1, 0, 3, 2}) out.insert(out.end(), {std::byte{quad[j].v}, std::byte{quad[j].u}});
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
    map.reserved = {Read16(bytes, 22), Read16(bytes, 24), Read16(bytes, 38), Read16(bytes, 44), Read16(bytes, 46)};
    map.colors = {Read16(bytes, 26), Read16(bytes, 28)};
    map.scroll_seat = Read16(bytes, 30);

    // The cell and object offsets appear in the reverse of their physical order.
    constexpr u32 kFields[]{4, 6, 8, 10, 12, 14, 16, 18, 32, 34, 40, 36, 42};
    std::array<usize, std::size(kFields)> starts;
    std::ranges::transform(kFields, starts.begin(), [&](u32 pos) { return Read16(bytes, pos) * 4u; });
    Check(std::ranges::is_sorted(starts) && starts.back() <= bytes.size());
    auto part = [&](u32 i) { return bytes.subspan(starts[i], starts[i + 1] - starts[i]); };
    ReadTiles(map, bytes, 4 * Read16(bytes, 2), starts.front());
    for (u32 i = 0; i < 4; ++i) ReadBank(map.banks[i], part(i * 2), part(i * 2 + 1));
    map.lists = {Commands(Terminated(part(8))), Commands(Terminated(part(9)))};
    auto objects = Terminated(part(10));
    while (!objects.empty()) {
        usize size = 4 + 4 * Read16(objects, 2);
        Check(size <= objects.size() && Read32(objects, 0) != 0);
        map.objects.push_back({Read16(objects, 0), Words(objects.subspan(4, size - 4))});
        objects = objects.subspan(size);
    }
    auto cells = Terminated(part(11));
    while (!cells.empty()) {
        usize size = 4 * Read16(cells, 2);
        Check(size >= 8 && size <= cells.size());
        map.cells.push_back({Octet(cells, 1), Octet(cells, 0), Commands(cells.subspan(4, size - 4))});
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
    std::array<u16, 24> header{};
    header[0] = map.width | (map.height << 8);
    header[13] = map.colors[0];
    header[14] = map.colors[1];
    header[15] = map.scroll_seat;
    constexpr u32 kReserved[]{11, 12, 19, 22, 23};
    for (u32 i = 0; i < map.reserved.size(); ++i) header[kReserved[i]] = map.reserved[i];

    WriteTiles(out, header, map);
    WriteBanks(out, header, map);
    for (u32 i = 0; i < 2; ++i) {
        MarkOffset(header, 32 + 2 * i, out.size());
        WriteCommands(out, map.lists[i]);
        Put32(out, 0);
    }
    MarkOffset(header, 40, out.size());
    WriteObjects(out, map.objects);
    MarkOffset(header, 36, out.size());
    WriteCells(out, map.cells);
    MarkOffset(header, 42, out.size());
    Append(out, map.heights);
    Buffer result;
    for (auto word : header) Put16(result, word);
    Append(result, out);
    return result;
}

} // namespace bof3::retail
