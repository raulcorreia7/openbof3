#include <content/retail/area.hpp>

#include "wire/wire.hpp"

#include <algorithm>

namespace content::retail {
namespace {

using namespace wire;
constexpr unsigned header_size = 48;

void check(bool valid) {
    if (!valid) throw std::runtime_error("invalid area map region length or offset");
}

std::size_t aligned(std::size_t size) {
    return (size + 3) & ~std::size_t{3};
}

std::vector<std::uint32_t> words(Bytes bytes) {
    std::vector<std::uint32_t> result;
    for (std::size_t i = 0; i < bytes.size(); i += 4) result.push_back(u32(bytes, i));
    return result;
}

Bytes terminated(Bytes bytes) {
    check(bytes.size() >= 4 && u32(bytes, bytes.size() - 4) == 0);
    return bytes.first(bytes.size() - 4);
}

std::vector<MapCommand> commands(Bytes bytes) {
    std::vector<MapCommand> result;
    while (!bytes.empty()) {
        check(bytes.size() >= 4);
        auto size = 4u * octet(bytes, 2);
        check(size >= 4 && size <= bytes.size());
        result.push_back({u16(bytes, 0), octet(bytes, 3), words(bytes.subspan(4, size - 4))});
        bytes = bytes.subspan(size);
    }
    return result;
}

void read_bank(MapBank& bank, Bytes rectangles, Bytes quads) {
    check(quads.size() % 8 == 0);
    for (std::size_t i = 0; i < rectangles.size(); i += 4)
        bank.rectangles.push_back(
            {octet(rectangles, i + 3), octet(rectangles, i + 2), octet(rectangles, i + 1), octet(rectangles, i)});
    for (std::size_t i = 0; i < quads.size(); i += 8) {
        auto& quad = bank.quads.emplace_back();
        for (unsigned j = 0; j < 4; ++j) {
            auto pos = i + (j ^ 1) * 2;
            quad[j] = {octet(quads, pos + 1), octet(quads, pos)};
        }
    }
}

void read_tiles(MapLayout& map, Bytes bytes, std::size_t grid, std::size_t end) {
    auto count = std::size_t{map.width} * map.height;
    auto codes = header_size + 4 * count;
    auto descriptors = grid + aligned(2 * count);
    check(count && u16(bytes, 20) * 4u == codes && grid == codes + aligned(count));
    check(descriptors <= end && end <= bytes.size());
    for (std::size_t i = 0; i < count; ++i) {
        auto& tile = map.tiles.emplace_back();
        for (unsigned j = 0; j < 4; ++j) tile.corners[j] = static_cast<std::int8_t>(bytes[header_size + 4 * i + j]);
        tile.code = octet(bytes, codes + i);
        tile.grid = u16(bytes, grid + 2 * i);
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

} // namespace

AreaMap parse_area(wire::Bytes bytes) {
    check(bytes.size() >= header_size);
    AreaMap result;
    auto& map = result.layout_;
    map.width = octet(bytes, 0);
    map.height = octet(bytes, 1);
    map.reserved = {u16(bytes, 22), u16(bytes, 24), u16(bytes, 38), u16(bytes, 44), u16(bytes, 46)};
    map.colors = {u16(bytes, 26), u16(bytes, 28)};
    map.scroll_seat = u16(bytes, 30);

    // The cell and object offsets appear in the reverse of their physical order.
    constexpr unsigned fields[]{4, 6, 8, 10, 12, 14, 16, 18, 32, 34, 40, 36, 42};
    std::array<std::size_t, std::size(fields)> starts;
    std::ranges::transform(fields, starts.begin(), [&](unsigned pos) { return u16(bytes, pos) * 4u; });
    check(std::ranges::is_sorted(starts) && starts.back() <= bytes.size());
    auto part = [&](unsigned i) { return bytes.subspan(starts[i], starts[i + 1] - starts[i]); };
    read_tiles(map, bytes, 4 * u16(bytes, 2), starts.front());
    for (unsigned i = 0; i < 4; ++i) read_bank(map.banks[i], part(i * 2), part(i * 2 + 1));
    map.lists = {commands(terminated(part(8))), commands(terminated(part(9)))};
    auto objects = terminated(part(10));
    while (!objects.empty()) {
        std::size_t size = 4 + 4 * u16(objects, 2);
        check(size <= objects.size() && u32(objects, 0) != 0);
        map.objects.push_back({u16(objects, 0), words(objects.subspan(4, size - 4))});
        objects = objects.subspan(size);
    }
    auto cells = terminated(part(11));
    while (!cells.empty()) {
        std::size_t size = 4 * u16(cells, 2);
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
    std::array<std::uint16_t, 24> header{};
    auto mark = [&](unsigned pos) { header[pos / 2] = (out.size() + header_size) / 4; };
    header[0] = map.width | (map.height << 8);
    header[13] = map.colors[0];
    header[14] = map.colors[1];
    header[15] = map.scroll_seat;
    constexpr unsigned reserved[]{11, 12, 19, 22, 23};
    for (unsigned i = 0; i < map.reserved.size(); ++i) header[reserved[i]] = map.reserved[i];

    for (const auto& tile : map.tiles)
        for (auto h : tile.corners) out.push_back(static_cast<std::byte>(h));
    mark(20);
    for (const auto& tile : map.tiles) out.push_back(std::byte{tile.code});
    append(out, map.code_padding);
    mark(2);
    for (const auto& tile : map.tiles) put16(out, tile.grid);
    append(out, map.grid_padding);
    for (auto word : map.descriptors) put32(out, word);
    for (unsigned i = 0; i < 4; ++i) {
        mark(4 + 4 * i);
        for (auto r : map.banks[i].rectangles)
            out.insert(out.end(), {std::byte{r.dv}, std::byte{r.du}, std::byte{r.v}, std::byte{r.u}});
        mark(6 + 4 * i);
        for (auto quad : map.banks[i].quads)
            for (auto j : {1, 0, 3, 2}) out.insert(out.end(), {std::byte{quad[j].v}, std::byte{quad[j].u}});
    }
    for (unsigned i = 0; i < 2; ++i) {
        mark(32 + 2 * i);
        write_commands(out, map.lists[i]);
        put32(out, 0);
    }
    mark(40);
    for (const auto& object : map.objects) {
        put16(out, object.tag);
        put16(out, object.words.size());
        for (auto word : object.words) put32(out, word);
    }
    put32(out, 0);
    mark(36);
    for (const auto& cell : map.cells) {
        out.insert(out.end(), {std::byte{cell.y}, std::byte{cell.x}});
        std::size_t size = 1;
        for (const auto& command : cell.commands) size += 1 + command.operands.size();
        put16(out, size);
        write_commands(out, cell.commands);
    }
    put32(out, 0);
    mark(42);
    append(out, map.heights);
    Buffer result;
    for (auto word : header) put16(result, word);
    append(result, out);
    return result;
}

} // namespace content::retail
