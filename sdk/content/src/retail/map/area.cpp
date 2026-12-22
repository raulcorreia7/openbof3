#include <content/retail/area.hpp>
#include <foundation/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <algorithm>

namespace content::retail {
namespace {

using namespace wire;
constexpr u32 header_size = 48;

void check(bool valid) {
    if (!valid) throw std::runtime_error("invalid area map region length or offset");
}

usize aligned(usize size) {
    return (size + 3) & ~usize{3};
}

std::vector<u32> words(Bytes bytes) {
    std::vector<u32> result;
    for (usize i = 0; i < bytes.size(); i += 4) result.push_back(read32(bytes, i));
    return result;
}

Bytes terminated(Bytes bytes) {
    check(bytes.size() >= 4 && read32(bytes, bytes.size() - 4) == 0);
    return bytes.first(bytes.size() - 4);
}

std::vector<MapCommand> commands(Bytes bytes) {
    std::vector<MapCommand> result;
    while (!bytes.empty()) {
        check(bytes.size() >= 4);
        auto size = 4u * octet(bytes, 2);
        check(size >= 4 && size <= bytes.size());
        result.push_back({read16(bytes, 0), octet(bytes, 3), words(bytes.subspan(4, size - 4))});
        bytes = bytes.subspan(size);
    }
    return result;
}

void read_bank(MapBank& bank, Bytes rectangles, Bytes quads) {
    check(quads.size() % 8 == 0);
    for (usize i = 0; i < rectangles.size(); i += 4)
        bank.rectangles.push_back(
            {octet(rectangles, i + 3), octet(rectangles, i + 2), octet(rectangles, i + 1), octet(rectangles, i)});
    for (usize i = 0; i < quads.size(); i += 8) {
        auto& quad = bank.quads.emplace_back();
        for (u32 j = 0; j < 4; ++j) {
            auto pos = i + (j ^ 1) * 2;
            quad[j] = {octet(quads, pos + 1), octet(quads, pos)};
        }
    }
}

void read_tiles(MapLayout& map, Bytes bytes, usize grid, usize end) {
    auto count = usize{map.width} * map.height;
    auto codes = header_size + 4 * count;
    auto descriptors = grid + aligned(2 * count);
    check(count && read16(bytes, 20) * 4u == codes && grid == codes + aligned(count));
    check(descriptors <= end && end <= bytes.size());
    for (usize i = 0; i < count; ++i) {
        auto& tile = map.tiles.emplace_back();
        for (u32 j = 0; j < 4; ++j) tile.corners[j] = static_cast<i8>(bytes[header_size + 4 * i + j]);
        tile.code = octet(bytes, codes + i);
        tile.grid = read16(bytes, grid + 2 * i);
    }
    map.code_padding.assign(bytes.begin() + codes + count, bytes.begin() + grid);
    map.grid_padding.assign(bytes.begin() + grid + 2 * count, bytes.begin() + descriptors);
    map.descriptors = words(bytes.subspan(descriptors, end - descriptors));
}

void write_commands(Buffer& out, const std::vector<MapCommand>& list) {
    for (const auto& command : list) {
        put16(out, command.head);
        out.push_back(static_cast<std::byte>(1 + command.operands.size()));
        out.push_back(std::byte{command.opcode});
        for (auto word : command.operands) put32(out, word);
    }
}

void mark_offset(std::array<u16, 24>& header, u32 pos, usize size) {
    header[pos / 2] = static_cast<u16>((size + header_size) / 4);
}

void write_tiles(Buffer& out, std::array<u16, 24>& header, const MapLayout& map) {
    for (const auto& tile : map.tiles)
        for (auto h : tile.corners) out.push_back(static_cast<std::byte>(h));
    mark_offset(header, 20, out.size());
    for (const auto& tile : map.tiles) out.push_back(std::byte{tile.code});
    append(out, map.code_padding);
    mark_offset(header, 2, out.size());
    for (const auto& tile : map.tiles) put16(out, tile.grid);
    append(out, map.grid_padding);
    for (auto word : map.descriptors) put32(out, word);
}

void write_banks(Buffer& out, std::array<u16, 24>& header, const MapLayout& map) {
    for (u32 i = 0; i < 4; ++i) {
        mark_offset(header, 4 + 4 * i, out.size());
        for (auto r : map.banks[i].rectangles)
            out.insert(out.end(), {std::byte{r.dv}, std::byte{r.du}, std::byte{r.v}, std::byte{r.u}});
        mark_offset(header, 6 + 4 * i, out.size());
        for (auto quad : map.banks[i].quads)
            for (auto j : {1, 0, 3, 2}) out.insert(out.end(), {std::byte{quad[j].v}, std::byte{quad[j].u}});
    }
}

void write_objects(Buffer& out, const std::vector<MapObject>& objects) {
    for (const auto& object : objects) {
        put16(out, object.tag);
        put16(out, object.words.size());
        for (auto word : object.words) put32(out, word);
    }
    put32(out, 0);
}

void write_cells(Buffer& out, const std::vector<MapCell>& cells) {
    for (const auto& cell : cells) {
        out.insert(out.end(), {std::byte{cell.y}, std::byte{cell.x}});
        usize size = 1;
        for (const auto& command : cell.commands) size += 1 + command.operands.size();
        put16(out, size);
        write_commands(out, cell.commands);
    }
    put32(out, 0);
}

} // namespace

AreaMap parse_area(wire::Bytes bytes) {
    check(bytes.size() >= header_size);
    AreaMap result;
    auto& map = result.layout_;
    map.width = octet(bytes, 0);
    map.height = octet(bytes, 1);
    map.reserved = {read16(bytes, 22), read16(bytes, 24), read16(bytes, 38), read16(bytes, 44), read16(bytes, 46)};
    map.colors = {read16(bytes, 26), read16(bytes, 28)};
    map.scroll_seat = read16(bytes, 30);

    // The cell and object offsets appear in the reverse of their physical order.
    constexpr u32 fields[]{4, 6, 8, 10, 12, 14, 16, 18, 32, 34, 40, 36, 42};
    std::array<usize, std::size(fields)> starts;
    std::ranges::transform(fields, starts.begin(), [&](u32 pos) { return read16(bytes, pos) * 4u; });
    check(std::ranges::is_sorted(starts) && starts.back() <= bytes.size());
    auto part = [&](u32 i) { return bytes.subspan(starts[i], starts[i + 1] - starts[i]); };
    read_tiles(map, bytes, 4 * read16(bytes, 2), starts.front());
    for (u32 i = 0; i < 4; ++i) read_bank(map.banks[i], part(i * 2), part(i * 2 + 1));
    map.lists = {commands(terminated(part(8))), commands(terminated(part(9)))};
    auto objects = terminated(part(10));
    while (!objects.empty()) {
        usize size = 4 + 4 * read16(objects, 2);
        check(size <= objects.size() && read32(objects, 0) != 0);
        map.objects.push_back({read16(objects, 0), words(objects.subspan(4, size - 4))});
        objects = objects.subspan(size);
    }
    auto cells = terminated(part(11));
    while (!cells.empty()) {
        usize size = 4 * read16(cells, 2);
        check(size >= 8 && size <= cells.size());
        map.cells.push_back({octet(cells, 1), octet(cells, 0), commands(cells.subspan(4, size - 4))});
        cells = cells.subspan(size);
    }
    auto tail = bytes.subspan(starts.back());
    check(tail.empty() || tail.size() == map.tiles.size());
    map.heights.assign(tail.begin(), tail.end());
    return result;
}

wire::Buffer encode_area(const AreaMap& area) {
    const auto& map = area.layout();
    Buffer out;
    std::array<u16, 24> header{};
    header[0] = map.width | (map.height << 8);
    header[13] = map.colors[0];
    header[14] = map.colors[1];
    header[15] = map.scroll_seat;
    constexpr u32 reserved[]{11, 12, 19, 22, 23};
    for (u32 i = 0; i < map.reserved.size(); ++i) header[reserved[i]] = map.reserved[i];

    write_tiles(out, header, map);
    write_banks(out, header, map);
    for (u32 i = 0; i < 2; ++i) {
        mark_offset(header, 32 + 2 * i, out.size());
        write_commands(out, map.lists[i]);
        put32(out, 0);
    }
    mark_offset(header, 40, out.size());
    write_objects(out, map.objects);
    mark_offset(header, 36, out.size());
    write_cells(out, map.cells);
    mark_offset(header, 42, out.size());
    append(out, map.heights);
    Buffer result;
    for (auto word : header) put16(result, word);
    append(result, out);
    return result;
}

} // namespace content::retail
