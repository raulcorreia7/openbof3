#pragma once

#include <engine/core/scalars.hpp>

#include <span>
#include <string_view>

namespace bof3::assets::formats {
struct EmiArchive;
struct EmiEntry;
} // namespace bof3::assets::formats

namespace bof3::assets::import {

using core::byte;
using core::u32;
using core::u8;
using core::usize;

struct FieldPlacement {
    u32 area;
    u8 width, height;
    std::span<const byte> scenes, executable;
};

// The unique canonical entries of an original area archive.
struct FieldArchiveEntries {
    const bof3::assets::formats::EmiEntry* map = nullptr;
    const bof3::assets::formats::EmiEntry* cells = nullptr;
    const bof3::assets::formats::EmiEntry* scenes = nullptr;
    const bof3::assets::formats::EmiEntry* module = nullptr;
    usize map_index{};
    usize cells_index{};
    usize scenes_index{};
    usize module_index{};
};

// Recognizes the normalized canonical archive path `bin/worldNN/areaNNN.emi` and its area id.
[[nodiscard]] bool CanonicalFieldArea(std::string_view normalized_path, u32& area) noexcept;

// Finds the unique canonical map, cells, scenes and module entries of a canonical area archive.
[[nodiscard]] bool CanonicalFieldEntries(const bof3::assets::formats::EmiArchive& archive, u32 area,
                                         FieldArchiveEntries& entries) noexcept;

// Rebuild only actor operands and direct exit destinations from validated edits.
// A rejected change leaves the original field module untouched.
[[nodiscard]] bool ApplyFieldPlacement(const FieldPlacement& field, std::span<byte> original,
                                       std::span<const byte> candidate) noexcept;

} // namespace bof3::assets::import
