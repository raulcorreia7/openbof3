#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct MapTile {
    std::array<i8, 4> corners;
    u8 code;
    u16 grid;
};

struct MapUv {
    u8 u, v;

    bool operator==(const MapUv&) const = default;
};
struct MapRect {
    u8 u, v, du, dv;

    bool operator==(const MapRect&) const = default;
};

struct MapBank {
    std::vector<MapRect> rectangles;
    std::vector<std::array<MapUv, 4>> quads;

    bool operator==(const MapBank&) const = default;
};

struct MapCommand {
    u16 head;
    u8 opcode;
    std::vector<u32> operands;

    bool operator==(const MapCommand&) const = default;
};

struct MapObject {
    u16 tag;
    std::vector<u32> words;

    bool operator==(const MapObject&) const = default;
};

struct MapCell {
    u8 x, y;
    std::vector<MapCommand> commands;

    bool operator==(const MapCell&) const = default;
};

struct MapLayout {
    u8 width, height;
    std::array<u16, 2> colors;
    u16 scroll_seat;
    std::array<u16, 5> reserved;
    std::vector<MapTile> tiles;
    std::vector<std::byte> code_padding, grid_padding;
    std::vector<u32> descriptors;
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
