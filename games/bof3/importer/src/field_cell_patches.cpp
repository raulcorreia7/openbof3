#include <bof3/map_geometry.hpp>

#include "field_tile_bake.hpp"

#include <ankerl/unordered_dense.h>
#include <limits>

namespace bof3::importer::field_bake {
namespace {

using namespace bof3::retail;

struct DescriptorInterner {
    const MapLayout& layout;
    std::vector<u32>& descriptors;
    ankerl::unordered_dense::map<u32, u16> slots;

    DescriptorInterner(const MapLayout& map, std::vector<u32>& list) : layout(map), descriptors(list) {
        slots.reserve(descriptors.size());
        for (usize i = 0u; i < descriptors.size() && i <= std::numeric_limits<u16>::max(); ++i) {
            slots.try_emplace(descriptors[i], static_cast<u16>(i));
        }
    }

    Opt<u16> Intern(u32 desc) {
        if (desc == 0u) return u16{0u};
        if (!DescriptorValid(layout, desc)) return std::nullopt;
        if (const auto it = slots.find(desc); it != slots.end()) return it->second;
        if (descriptors.size() >= std::numeric_limits<u16>::max()) return std::nullopt;
        const auto slot = static_cast<u16>(descriptors.size());
        descriptors.push_back(desc);
        slots.emplace(desc, slot);
        return slot;
    }
};

constexpr f32 kCornerHeightScale = 16.0f;
constexpr usize kCornerCount = 4u;
constexpr usize kLastCornerIndex = kCornerCount - 1u;
constexpr u32 kByteMask = 0xffu;
constexpr u32 kSubkindShiftBits = 16u;
constexpr u32 kSubkindMask = 0xfu;
constexpr u32 kByteShift1 = 8u;
constexpr u32 kByteShift2 = 16u;
constexpr u32 kByteShift3 = 24u;
constexpr usize kPatchWordsStride3 = 3u;

bof3::CellPatch& GetOrCreatePatch(const MapLayout& layout, const std::vector<u32>& descriptors, u16 gate, u8 col,
                                  u8 row, ankerl::unordered_dense::map<u16, usize>& cell_to_patch,
                                  bof3::FieldMap& area) {
    const u16 key = static_cast<u16>((u16{row} << 8u) | col);
    if (const auto it = cell_to_patch.find(key); it != cell_to_patch.end()) {
        return area.cell_patches[it->second];
    }
    const usize tile_idx = usize{row} * layout.width + col;
    const auto& base = layout.tiles[tile_idx];
    bof3::CellPatch patch{};
    patch.x = col;
    patch.y = row;
    patch.gate = gate;
    patch.grid = base.grid < descriptors.size() ? base.grid : 0u;
    patch.code = base.code;
    patch.flags = bof3::DecodeCellCodeFlags(base.code);
    patch.corners = {static_cast<f32>(base.corners[0]) / kCornerHeightScale,
                     static_cast<f32>(base.corners[1]) / kCornerHeightScale,
                     static_cast<f32>(base.corners[2]) / kCornerHeightScale,
                     static_cast<f32>(base.corners[kLastCornerIndex]) / kCornerHeightScale};
    cell_to_patch.emplace(key, area.cell_patches.size());
    area.cell_patches.push_back(patch);
    return area.cell_patches.back();
}

usize ApplyCellPatchCommand(const MapLayout& layout, const MapObject& object, usize index, DescriptorInterner& interner,
                            ankerl::unordered_dense::map<u16, usize>& cell_to_patch, bof3::FieldMap& area) {
    const auto& words = object.words;
    const u32 head = words[index];
    const u8 row = static_cast<u8>(head & kByteMask);
    const u8 col = static_cast<u8>((head >> kByteShift1) & kByteMask);
    const u8 kind = static_cast<u8>(head >> kByteShift3);
    const bool in_bounds = col < layout.width && row < layout.height;

    if (kind == 0u) {
        if (index + 2u >= words.size()) return words.size();
        if (in_bounds && ((head >> kSubkindShiftBits) & kSubkindMask) == 0u) {
            if (const auto slot = interner.Intern(words[index + 2u])) {
                GetOrCreatePatch(layout, interner.descriptors, object.tag, col, row, cell_to_patch, area).grid = *slot;
            }
        }
        return index + kPatchWordsStride3;
    }
    if (kind == 1u) {
        return (index + 1u >= words.size()) ? words.size() : (index + 2u);
    }
    if (kind == 2u) {
        if (index + 2u >= words.size()) return words.size();
        if (in_bounds) {
            const u32 packed = words[index + 2u];
            auto& patch = GetOrCreatePatch(layout, interner.descriptors, object.tag, col, row, cell_to_patch, area);
            patch.corners = {
                static_cast<f32>(static_cast<i8>(packed & kByteMask)) / kCornerHeightScale,
                static_cast<f32>(static_cast<i8>((packed >> kByteShift1) & kByteMask)) / kCornerHeightScale,
                static_cast<f32>(static_cast<i8>((packed >> kByteShift2) & kByteMask)) / kCornerHeightScale,
                static_cast<f32>(static_cast<i8>((packed >> kByteShift3) & kByteMask)) / kCornerHeightScale,
            };
            patch.has_corners = true;
        }
        return index + kPatchWordsStride3;
    }
    if (index + 1u >= words.size()) return words.size();
    if (in_bounds) {
        const u8 patched_code = static_cast<u8>((words[index + 1u] >> kByteShift2) & kByteMask);
        auto& patch = GetOrCreatePatch(layout, interner.descriptors, object.tag, col, row, cell_to_patch, area);
        patch.code = patched_code;
        patch.flags = bof3::DecodeCellCodeFlags(patched_code);
    }
    return index + 2u;
}

} // namespace

// Decodes retail Area_ApplyCellPatches object lists into conditional floor, corner, and walkability overrides.
void DecodeCellPatches(const MapLayout& layout, std::vector<u32>& descriptors, bof3::FieldMap& area) {
    if (layout.objects.empty() || layout.tiles.empty()) return;
    DescriptorInterner interner(layout, descriptors);
    for (const auto& object : layout.objects) {
        ankerl::unordered_dense::map<u16, usize> cell_to_patch;
        usize index = 0u;
        while (index < object.words.size()) {
            index = ApplyCellPatchCommand(layout, object, index, interner, cell_to_patch, area);
        }
    }
}

} // namespace bof3::importer::field_bake
