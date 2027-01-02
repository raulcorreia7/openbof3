#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/schema/map_geometry.hpp>

#include <stdexcept>
#include <vector>

namespace bof3::assets::import {

namespace {

constexpr u32 kFenceDescriptorCount = 4u;
constexpr u32 kSemiBitShift = 15u;
constexpr u32 kAbrBitShift = 12u;
constexpr u32 kAbrMask = 3u;
constexpr usize kCornerBackRight = 3u;
constexpr f32 kCornerHeightScale = 16.0f;
constexpr usize kFenceDescTableOffset = 0xe98e0u;
constexpr usize kWordBytes = 4u;
constexpr u32 kByteBits = 8u;
constexpr usize kFaceWordStride = 5u;
constexpr usize kFaceDescOffset = 4u;
constexpr f32 kFacePlanarScale = 64.0f;
constexpr f32 kFaceHeightScale = 256.0f;
constexpr u32 kFaceXShift = 24u;
constexpr u32 kFaceZShift = 16u;
constexpr u32 kFenceOpcodeMin = 0x3fu;
constexpr u32 kFenceOpcodeMax = 0x4cu;

// Tile descriptors store the PS1 semi-transparency flag in bit 15 and the ABR blend mode in bits 12..13.
void ApplyDescriptorBlend(MapQuad& quad, u32 desc) noexcept {
    quad.semi_transparent = ((desc >> kSemiBitShift) & 1u) != 0u;
    quad.abr = static_cast<u8>((desc >> kAbrBitShift) & kAbrMask);
}

// SLUS +0xc1ce4 builds fences on the north or west edge, raising both
// endpoints together if the adjacent edge stands higher at either end.
void Fence(const bof3::assets::formats::MapLayout& map, const bof3::assets::formats::MapCell& cell, u32 kind,
           ByteSpan executable, std::vector<u32>& descriptors, std::vector<MapQuad>& faces) {
    const u32 part = kind % kFenceDescriptorCount;
    const bool west = (part & 1u) != 0;
    if (cell.x >= map.width || cell.y >= map.height || (west ? cell.x : cell.y) == 0) return;
    const usize index = usize{cell.y} * map.width + cell.x;
    const auto& here = map.tiles[index].corners;
    const auto& other = map.tiles[index - (west ? 1u : map.width)].corners;
    i8 a = here[0];
    i8 b = here[west ? 2 : 1];
    const i8 adjacent = other[west ? 1 : 2];
    if (a < adjacent || b < other[kCornerBackRight]) {
        a = adjacent;
        b = other[kCornerBackRight];
    }
    const Vec3 left{cell.x, a / kCornerHeightScale, cell.y};
    const Vec3 right{cell.x + (west ? 0 : 1), b / kCornerHeightScale, cell.y + (west ? 1 : 0)};
    const Vec3 rise{0, 0.5f, 0};
    const usize offset = kFenceDescTableOffset + part * kWordBytes;
    if (offset + kWordBytes > executable.size()) throw std::runtime_error("missing field fence descriptor");
    u32 texture = 0;
    for (u32 i = 0; i < kWordBytes; ++i) texture |= std::to_integer<u32>(executable[offset + i]) << (kByteBits * i);
    MapQuad quad{{left + rise, right + rise, left, right}, static_cast<u32>(descriptors.size())};
    ApplyDescriptorBlend(quad, texture);
    faces.push_back(quad);
    descriptors.push_back(texture);
}

void EmitTileWalls(const bof3::assets::formats::MapLayout& map, u32 x, u32 z, std::vector<MapQuad>& faces) {
    const usize index = usize{z} * map.width + x;
    const auto& tile = map.tiles[index];
    if (tile.grid == 0u) return;
    const auto& top = tile.corners;
    u32 slot = tile.grid;
    // Keep the vertex order used by +0xbdac8 and +0xbd924. The east
    // face starts at the southeast corner and runs toward the north.
    if (z + 1u < map.height) {
        const auto& below = map.tiles[index + map.width].corners;
        if (below[0] < top[2] || below[1] < top[kCornerBackRight]) {
            ++slot;
            if (slot < map.descriptors.size() && map.descriptors[slot] != 0u) {
                MapQuad quad{{Vec3{x, top[2] / kCornerHeightScale, z + 1u},
                              Vec3{x + 1u, top[kCornerBackRight] / kCornerHeightScale, z + 1u},
                              Vec3{x, below[0] / kCornerHeightScale, z + 1u},
                              Vec3{x + 1u, below[1] / kCornerHeightScale, z + 1u}},
                             slot};
                ApplyDescriptorBlend(quad, map.descriptors[slot]);
                faces.push_back(quad);
            }
        }
    }
    if (x + 1u < map.width) {
        const auto& right = map.tiles[index + 1u].corners;
        if (right[0] < top[1] || right[2] < top[kCornerBackRight]) {
            ++slot;
            if (slot < map.descriptors.size() && map.descriptors[slot] != 0u) {
                MapQuad quad{{Vec3{x + 1u, top[kCornerBackRight] / kCornerHeightScale, z + 1u},
                              Vec3{x + 1u, top[1] / kCornerHeightScale, z},
                              Vec3{x + 1u, right[2] / kCornerHeightScale, z + 1u},
                              Vec3{x + 1u, right[0] / kCornerHeightScale, z}},
                             slot};
                ApplyDescriptorBlend(quad, map.descriptors[slot]);
                faces.push_back(quad);
            }
        }
    }
}

void EmitCellFaces(const bof3::assets::formats::MapCell& cell, const bof3::assets::formats::MapCommand& command,
                   std::vector<u32>& descriptors, std::vector<MapQuad>& faces) {
    const auto& words = command.operands;
    for (usize i = 0; i + kFaceDescOffset < words.size(); i += kFaceWordStride) {
        if (words[i + kFaceDescOffset] == 0u) continue;
        auto& face = faces.emplace_back();
        face.texture = static_cast<u32>(descriptors.size());
        face.gate = command.head;
        ApplyDescriptorBlend(face, words[i + kFaceDescOffset]);
        descriptors.push_back(words[i + kFaceDescOffset]);
        for (usize j = 0; j < face.vertices.size(); ++j) {
            const u32 word = words[i + j];
            // The cell origin is its center. Planar coordinates use
            // 64 steps per tile, height uses -16 steps per corner unit.
            const f32 x = static_cast<f32>(cell.x) + 0.5f + static_cast<i8>(word >> kFaceXShift) / kFacePlanarScale;
            const f32 z = static_cast<f32>(cell.y) + 0.5f + static_cast<i8>(word >> kFaceZShift) / kFacePlanarScale;
            face.vertices[j] = Vec3{x, -static_cast<i16>(word) / kFaceHeightScale, z};
        }
    }
}

} // namespace

// SLUS_004.22 +0xbd4b4 selects the two exposed edges of each tile. +0xbe358
// consumes descriptors in floor, south, east order, advancing only for faces
// that exist. Adjacent grid slots can share descriptors, so their spacing
// cannot be used to count walls.
std::vector<MapQuad> DecodeMapGeometry(const bof3::assets::formats::MapLayout& map, ByteSpan executable,
                                       std::vector<u32>& descriptors) {
    std::vector<MapQuad> faces;
    for (u32 z = 0; z < map.height; ++z) {
        for (u32 x = 0; x < map.width; ++x) EmitTileWalls(map, x, z, faces);
    }
    // SLUS +0xc0000 emits opcode-zero faces guarded by command.head (0x4001 is unconditional)
    // and cell-side fences across handler opcodes 0x3f..0x4c.
    for (const auto& cell : map.cells) {
        for (const auto& command : cell.commands) {
            // Archive-only callers lack the executable descriptor table used exclusively by fences.
            if (!executable.empty() && command.opcode >= kFenceOpcodeMin && command.opcode <= kFenceOpcodeMax) {
                const u32 kind = (command.opcode - kFenceOpcodeMin) / 2u;
                const u32 first =
                    kind < kFenceDescriptorCount ? kind : ((kind - kFenceDescriptorCount) * 2u) % kFenceDescriptorCount;
                Fence(map, cell, first, executable, descriptors, faces);
                if (kind >= kFenceDescriptorCount) Fence(map, cell, first + 1u, executable, descriptors, faces);
            }
            if (command.opcode == 0u) EmitCellFaces(cell, command, descriptors, faces);
        }
    }
    return faces;
}

} // namespace bof3::assets::import
