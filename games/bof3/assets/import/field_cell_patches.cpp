#include <bof3/assets/schema/map_geometry.hpp>

#include "field_tile_bake.hpp"

#include <ankerl/unordered_dense.h>
#include <limits>

namespace bof3::assets::import::field_bake {
namespace {

using namespace bof3::assets::formats;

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
constexpr u32 kCodeTrueBranchShiftBits = 16u;

std::array<f32, kCornerCount> UnpackCornerHeights(u32 packed) noexcept {
    return {
        static_cast<f32>(static_cast<i8>(packed & kByteMask)) / kCornerHeightScale,
        static_cast<f32>(static_cast<i8>((packed >> kByteShift1) & kByteMask)) / kCornerHeightScale,
        static_cast<f32>(static_cast<i8>((packed >> kByteShift2) & kByteMask)) / kCornerHeightScale,
        static_cast<f32>(static_cast<i8>((packed >> kByteShift3) & kByteMask)) / kCornerHeightScale,
    };
}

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
    patch.false_grid = patch.grid;
    patch.false_code = patch.code;
    patch.false_flags = patch.flags;
    patch.false_corners = patch.corners;
    cell_to_patch.emplace(key, area.cell_patches.size());
    area.cell_patches.push_back(patch);
    return area.cell_patches.back();
}

void ApplyTileGridPatch(const MapLayout& layout, const MapObject& object, u32 head, u32 false_word, u32 true_word,
                        u8 col, u8 row, DescriptorInterner& interner,
                        ankerl::unordered_dense::map<u16, usize>& cell_to_patch, bof3::FieldMap& area) {
    if (((head >> kSubkindShiftBits) & kSubkindMask) != 0u) return;
    const auto true_slot = interner.Intern(true_word);
    const auto false_slot = interner.Intern(false_word);
    if (!true_slot && !false_slot) return;
    auto& patch = GetOrCreatePatch(layout, interner.descriptors, object.tag, col, row, cell_to_patch, area);
    if (true_slot) patch.grid = *true_slot;
    if (false_slot) {
        patch.false_grid = *false_slot;
        patch.has_false_branch = true;
    }
}

void ApplyCornerPatch(const MapLayout& layout, const MapObject& object, u32 false_word, u32 true_word, u8 col, u8 row,
                      const std::vector<u32>& descriptors, ankerl::unordered_dense::map<u16, usize>& cell_to_patch,
                      bof3::FieldMap& area) {
    auto& patch = GetOrCreatePatch(layout, descriptors, object.tag, col, row, cell_to_patch, area);
    patch.corners = UnpackCornerHeights(true_word);
    patch.has_corners = true;
    patch.false_corners = UnpackCornerHeights(false_word);
    patch.false_has_corners = true;
    patch.has_false_branch = true;
}

void ApplyCodePatch(const MapLayout& layout, const MapObject& object, u32 code_word, u8 col, u8 row,
                    const std::vector<u32>& descriptors, ankerl::unordered_dense::map<u16, usize>& cell_to_patch,
                    bof3::FieldMap& area) {
    // Area_ApplyCellPatches writes entry[1].word >> (cond * 16) to g_AreaCellCodes.
    const u8 false_code = static_cast<u8>(code_word & kByteMask);
    const u8 true_code = static_cast<u8>((code_word >> kCodeTrueBranchShiftBits) & kByteMask);
    auto& patch = GetOrCreatePatch(layout, descriptors, object.tag, col, row, cell_to_patch, area);
    patch.code = true_code;
    patch.flags = bof3::DecodeCellCodeFlags(true_code);
    patch.false_code = false_code;
    patch.false_flags = bof3::DecodeCellCodeFlags(false_code);
    patch.has_false_branch = true;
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
        if (in_bounds) {
            ApplyTileGridPatch(layout, object, head, words[index + 1u], words[index + 2u], col, row, interner,
                               cell_to_patch, area);
        }
        return index + kPatchWordsStride3;
    }
    if (kind == 1u) {
        return (index + 1u >= words.size()) ? words.size() : (index + 2u);
    }
    if (kind == 2u) {
        if (index + 2u >= words.size()) return words.size();
        if (in_bounds) {
            ApplyCornerPatch(layout, object, words[index + 1u], words[index + 2u], col, row, interner.descriptors,
                             cell_to_patch, area);
        }
        return index + kPatchWordsStride3;
    }
    if (index + 1u >= words.size()) return words.size();
    if (in_bounds) {
        ApplyCodePatch(layout, object, words[index + 1u], col, row, interner.descriptors, cell_to_patch, area);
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

} // namespace bof3::assets::import::field_bake
