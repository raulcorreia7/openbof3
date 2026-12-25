#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::i8;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
inline constexpr usize kMapTileCornerCount = 4;
inline constexpr usize kMapQuadCornerCount = 4;
inline constexpr usize kMapReservedWordCount = 5;
inline constexpr usize kMapBankCount = 4;

struct MapTile {
    std::array<i8, kMapTileCornerCount> corners;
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
    std::vector<std::array<MapUv, kMapQuadCornerCount>> quads;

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
    std::array<u16, kMapReservedWordCount> reserved;
    std::vector<MapTile> tiles;
    std::vector<std::byte> code_padding, grid_padding;
    std::vector<u32> descriptors;
    std::array<MapBank, kMapBankCount> banks;
    std::array<std::vector<MapCommand>, 2> lists;
    std::vector<MapObject> objects;
    std::vector<MapCell> cells;
    std::vector<std::byte> heights;
};

class AreaMap {
public:
    const MapLayout& Layout() const& { return m_layout; }

private:
    AreaMap() = default;
    MapLayout m_layout;
    friend AreaMap ParseArea(std::span<const std::byte>);
};

AreaMap ParseArea(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeArea(const AreaMap& area);

} // namespace bof3::assets::formats
