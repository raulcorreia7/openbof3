#pragma once

#include <engine/base/scalars.hpp>

#include <span>
#include <string_view>

namespace bof3::retail {
struct EmiArchive;
struct EmiEntry;
} // namespace bof3::retail

namespace bof3::importer {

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
    const bof3::retail::EmiEntry* map = nullptr;
    const bof3::retail::EmiEntry* cells = nullptr;
    const bof3::retail::EmiEntry* scenes = nullptr;
    const bof3::retail::EmiEntry* module = nullptr;
    usize map_index{};
    usize cells_index{};
    usize scenes_index{};
    usize module_index{};
};

// Recognizes the normalized canonical archive path `bin/worldNN/areaNNN.emi` and its area id.
[[nodiscard]] bool canonical_field_area(std::string_view normalized_path, u32& area) noexcept;

// Finds the unique canonical map, cells, scenes and module entries of a canonical area archive.
[[nodiscard]] bool canonical_field_entries(const bof3::retail::EmiArchive& archive, u32 area,
                                           FieldArchiveEntries& entries) noexcept;

// Rebuild only actor operands and direct exit destinations from validated edits.
// A rejected change leaves the original field module untouched.
[[nodiscard]] bool apply_field_placement(const FieldPlacement& field, std::span<byte> original,
                                         std::span<const byte> candidate) noexcept;

} // namespace bof3::importer
