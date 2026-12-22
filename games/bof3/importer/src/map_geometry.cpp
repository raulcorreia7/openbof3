#include <bof3/content/retail/area.hpp>
#include <bof3/map_geometry.hpp>

#include <stdexcept>
#include <vector>

namespace bof3::importer {

namespace {

constexpr u32 kFenceDescriptorCount = 4u;

// Tile descriptors store the PS1 semi-transparency flag in bit 15 and the ABR blend mode in bits 12..13.
void apply_descriptor_blend(MapQuad& quad, u32 desc) noexcept {
    quad.semi_transparent = ((desc >> 15u) & 1u) != 0u;
    quad.abr = static_cast<u8>((desc >> 12u) & 3u);
}

// SLUS +0xc1ce4 builds fences on the north or west edge, raising both
// endpoints together if the adjacent edge stands higher at either end.
void fence(const bof3::retail::MapLayout& map, const bof3::retail::MapCell& cell, u32 kind, ByteSpan executable,
           std::vector<u32>& descriptors, std::vector<MapQuad>& faces) {
    const u32 part = kind % kFenceDescriptorCount;
    const bool west = (part & 1u) != 0;
    if (cell.x >= map.width || cell.y >= map.height || (west ? cell.x : cell.y) == 0) return;
    const usize index = usize{cell.y} * map.width + cell.x;
    const auto& here = map.tiles[index].corners;
    const auto& other = map.tiles[index - (west ? 1u : map.width)].corners;
    i8 a = here[0];
    i8 b = here[west ? 2 : 1];
    const i8 adjacent = other[west ? 1 : 2];
    if (a < adjacent || b < other[3]) {
        a = adjacent;
        b = other[3];
    }
    const Vec3 left{cell.x, a / 16.0f, cell.y};
    const Vec3 right{cell.x + (west ? 0 : 1), b / 16.0f, cell.y + (west ? 1 : 0)};
    const Vec3 rise{0, 0.5f, 0};
    const usize offset = 0xe98e0u + part * 4u;
    if (offset + 4 > executable.size()) throw std::runtime_error("missing field fence descriptor");
    u32 texture = 0;
    for (u32 i = 0; i < 4; ++i) texture |= std::to_integer<u32>(executable[offset + i]) << (8 * i);
    MapQuad quad{{left + rise, right + rise, left, right}, static_cast<u32>(descriptors.size())};
    apply_descriptor_blend(quad, texture);
    faces.push_back(quad);
    descriptors.push_back(texture);
}

void emit_tile_walls(const bof3::retail::MapLayout& map, u32 x, u32 z, std::vector<MapQuad>& faces) {
    const usize index = usize{z} * map.width + x;
    const auto& tile = map.tiles[index];
    if (tile.grid == 0u) return;
    const auto& top = tile.corners;
    u32 slot = tile.grid;
    // Keep the vertex order used by +0xbdac8 and +0xbd924. The east
    // face starts at the southeast corner and runs toward the north.
    if (z + 1u < map.height) {
        const auto& below = map.tiles[index + map.width].corners;
        if (below[0] < top[2] || below[1] < top[3]) {
            ++slot;
            if (slot < map.descriptors.size() && map.descriptors[slot] != 0u) {
                MapQuad quad{{Vec3{x, top[2] / 16.0f, z + 1u}, Vec3{x + 1u, top[3] / 16.0f, z + 1u},
                              Vec3{x, below[0] / 16.0f, z + 1u}, Vec3{x + 1u, below[1] / 16.0f, z + 1u}},
                             slot};
                apply_descriptor_blend(quad, map.descriptors[slot]);
                faces.push_back(quad);
            }
        }
    }
    if (x + 1u < map.width) {
        const auto& right = map.tiles[index + 1u].corners;
        if (right[0] < top[1] || right[2] < top[3]) {
            ++slot;
            if (slot < map.descriptors.size() && map.descriptors[slot] != 0u) {
                MapQuad quad{{Vec3{x + 1u, top[3] / 16.0f, z + 1u}, Vec3{x + 1u, top[1] / 16.0f, z},
                              Vec3{x + 1u, right[2] / 16.0f, z + 1u}, Vec3{x + 1u, right[0] / 16.0f, z}},
                             slot};
                apply_descriptor_blend(quad, map.descriptors[slot]);
                faces.push_back(quad);
            }
        }
    }
}

void emit_cell_faces(const bof3::retail::MapCell& cell, const bof3::retail::MapCommand& command,
                     std::vector<u32>& descriptors, std::vector<MapQuad>& faces) {
    const auto& words = command.operands;
    for (usize i = 0; i + 4u < words.size(); i += 5u) {
        if (words[i + 4u] == 0u) continue;
        auto& face = faces.emplace_back();
        face.texture = static_cast<u32>(descriptors.size());
        face.gate = command.head;
        apply_descriptor_blend(face, words[i + 4u]);
        descriptors.push_back(words[i + 4u]);
        for (usize j = 0; j < face.vertices.size(); ++j) {
            const u32 word = words[i + j];
            // The cell origin is its center. Planar coordinates use
            // 64 steps per tile, height uses -16 steps per corner unit.
            const f32 x = static_cast<f32>(cell.x) + 0.5f + static_cast<i8>(word >> 24u) / 64.0f;
            const f32 z = static_cast<f32>(cell.y) + 0.5f + static_cast<i8>(word >> 16u) / 64.0f;
            face.vertices[j] = Vec3{x, -static_cast<i16>(word) / 256.0f, z};
        }
    }
}

} // namespace

// SLUS_004.22 +0xbd4b4 selects the two exposed edges of each tile. +0xbe358
// consumes descriptors in floor, south, east order, advancing only for faces
// that exist. Adjacent grid slots can share descriptors, so their spacing
// cannot be used to count walls.
std::vector<MapQuad> decode_map_geometry(const bof3::retail::MapLayout& map, ByteSpan executable,
                                         std::vector<u32>& descriptors) {
    std::vector<MapQuad> faces;
    for (u32 z = 0; z < map.height; ++z) {
        for (u32 x = 0; x < map.width; ++x) emit_tile_walls(map, x, z, faces);
    }
    // SLUS +0xc0000 emits opcode-zero faces guarded by command.head (0x4001 is unconditional)
    // and cell-side fences across handler opcodes 0x3f..0x4c.
    for (const auto& cell : map.cells) {
        for (const auto& command : cell.commands) {
            if (command.opcode >= 0x3fu && command.opcode <= 0x4cu) {
                const u32 kind = (command.opcode - 0x3fu) / 2u;
                const u32 first =
                    kind < kFenceDescriptorCount ? kind : ((kind - kFenceDescriptorCount) * 2u) % kFenceDescriptorCount;
                fence(map, cell, first, executable, descriptors, faces);
                if (kind >= kFenceDescriptorCount) fence(map, cell, first + 1u, executable, descriptors, faces);
            }
            if (command.opcode == 0u) emit_cell_faces(cell, command, descriptors, faces);
        }
    }
    return faces;
}

} // namespace bof3::importer
