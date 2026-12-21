#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct MapTile {
    std::array<std::int8_t, 4> corners;
    std::uint8_t code;
    std::uint16_t grid;
};

struct MapUv {
    std::uint8_t u, v;
};
struct MapRect {
    std::uint8_t u, v, du, dv;
};

struct MapBank {
    std::vector<MapRect> rectangles;
    std::vector<std::array<MapUv, 4>> quads;
};

struct MapCommand {
    std::uint16_t head;
    std::uint8_t opcode;
    std::vector<std::uint32_t> operands;
};

struct MapObject {
    std::uint16_t tag;
    std::vector<std::uint32_t> words;
};

struct MapCell {
    std::uint8_t x, y;
    std::vector<MapCommand> commands;
};

struct MapLayout {
    std::uint8_t width, height;
    std::array<std::uint16_t, 2> colors;
    std::uint16_t scroll_seat;
    std::array<std::uint16_t, 5> reserved;
    std::vector<MapTile> tiles;
    std::vector<std::byte> code_padding, grid_padding;
    std::vector<std::uint32_t> descriptors;
    std::array<MapBank, 4> banks;
    std::array<std::vector<MapCommand>, 2> lists;
    std::vector<MapObject> objects;
    std::vector<MapCell> cells;
    std::vector<std::byte> heights;
};

class AreaMap {
public:
    const MapLayout& layout() const& { return layout_; }

private:
    AreaMap() = default;
    MapLayout layout_;
    friend AreaMap parse_area(std::span<const std::byte>);
};

AreaMap parse_area(std::span<const std::byte> bytes);
std::vector<std::byte> encode_area(const AreaMap& area);

} // namespace content::retail
