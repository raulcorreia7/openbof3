#include <bof3/map_geometry.hpp>
#include <content/retail/area.hpp>

#include <stdexcept>
#include <vector>

namespace bof3::legacy {

namespace {

// SLUS +0xc1ce4 builds fences on the north or west edge, raising both
// endpoints together if the adjacent edge stands higher at either end.
void fence(const content::retail::MapLayout& map, const content::retail::MapCell& cell, u32 kind, ByteSpan executable,
           std::vector<u32>& descriptors, std::vector<MapQuad>& faces) {
    const bool west = (kind & 1u) != 0;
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
    const usize offset = 0xe98e0u + kind * 4u;
    if (offset + 4 > executable.size()) throw std::runtime_error("missing field fence descriptor");
    u32 texture = 0;
    for (u32 i = 0; i < 4; ++i) texture |= std::to_integer<u32>(executable[offset + i]) << (8 * i);
    faces.push_back({{left + rise, right + rise, left, right}, static_cast<u32>(descriptors.size())});
    descriptors.push_back(texture);
}

} // namespace

// SLUS_004.22 +0xbd4b4 selects the two exposed edges of each tile. +0xbe358
// consumes descriptors in floor, south, east order, advancing only for faces
// that exist. Adjacent grid slots can share descriptors, so their spacing
// cannot be used to count walls.
std::vector<MapQuad> decode_map_geometry(const content::retail::MapLayout& map, ByteSpan executable,
                                         std::vector<u32>& descriptors) {
    std::vector<MapQuad> faces;
    for (u32 z = 0; z < map.height; ++z) {
        for (u32 x = 0; x < map.width; ++x) {
            const usize index = z * map.width + x;
            const auto& tile = map.tiles[index];
            if (tile.grid == 0) continue;
            const auto& top = tile.corners;
            u32 slot = tile.grid;
            // Keep the vertex order used by +0xbdac8 and +0xbd924. The east
            // face starts at the southeast corner and runs toward the north.
            if (z + 1 < map.height) {
                const auto& below = map.tiles[index + map.width].corners;
                if (below[0] < top[2] || below[1] < top[3]) {
                    ++slot;
                    if (slot < map.descriptors.size() && map.descriptors[slot] != 0) {
                        faces.push_back({{Vec3{x, top[2] / 16.0f, z + 1}, Vec3{x + 1, top[3] / 16.0f, z + 1},
                                          Vec3{x, below[0] / 16.0f, z + 1}, Vec3{x + 1, below[1] / 16.0f, z + 1}},
                                         slot});
                    }
                }
            }
            if (x + 1 < map.width) {
                const auto& right = map.tiles[index + 1].corners;
                if (right[0] < top[1] || right[2] < top[3]) {
                    ++slot;
                    if (slot < map.descriptors.size() && map.descriptors[slot] != 0) {
                        faces.push_back({{Vec3{x + 1, top[3] / 16.0f, z + 1}, Vec3{x + 1, top[1] / 16.0f, z},
                                          Vec3{x + 1, right[2] / 16.0f, z + 1}, Vec3{x + 1, right[0] / 16.0f, z}},
                                         slot});
                    }
                }
            }
        }
    }
    // SLUS +0xc0000 reads four packed vertices and one descriptor per
    // opcode-zero face. 0x4001 is unconditional. Story-dependent cells
    // stay out of this static mesh until their guards can be evaluated.
    for (const auto& cell : map.cells) {
        for (const auto& command : cell.commands) {
            if (command.opcode >= 0x3f && command.opcode <= 0x4a) {
                const u32 kind = (command.opcode - 0x3fu) / 2;
                const u32 first = kind < 4 ? kind : (kind - 4) * 2;
                fence(map, cell, first, executable, descriptors, faces);
                if (kind >= 4) fence(map, cell, first + 1, executable, descriptors, faces);
            }
            if (command.opcode != 0 || command.head != 0x4001) continue;
            const auto& words = command.operands;
            for (usize i = 0; i + 4 < words.size(); i += 5) {
                if (words[i + 4] == 0) continue;
                auto& face = faces.emplace_back();
                face.texture = static_cast<u32>(descriptors.size());
                descriptors.push_back(words[i + 4]);
                for (usize j = 0; j < face.vertices.size(); ++j) {
                    const u32 word = words[i + j];
                    // The cell origin is its center. Planar coordinates use
                    // 64 steps per tile, height uses -16 steps per corner unit.
                    const f32 x = cell.x + 0.5f + static_cast<i8>(word >> 24u) / 64.0f;
                    const f32 z = cell.y + 0.5f + static_cast<i8>(word >> 16u) / 64.0f;
                    face.vertices[j] = Vec3{x, -static_cast<i16>(word) / 256.0f, z};
                }
            }
        }
    }
    return faces;
}

} // namespace bof3::legacy
