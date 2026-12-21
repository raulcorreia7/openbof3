#pragma once

#include <foundation/base/scalars.hpp>

#include <span>
#include <string_view>

namespace content::retail {
struct EmiArchive;
struct EmiEntry;
} // namespace content::retail

namespace bof3::legacy {

using foundation::scalars::byte;
using foundation::scalars::u32;
using foundation::scalars::u8;
using foundation::scalars::usize;

struct FieldPlacement {
    u32 area;
    u8 width, height;
    std::span<const byte> scenes, executable;
};

// The unique canonical entries of an original area archive.
struct FieldArchiveEntries {
    const content::retail::EmiEntry* map = nullptr;
    const content::retail::EmiEntry* cells = nullptr;
    const content::retail::EmiEntry* scenes = nullptr;
    const content::retail::EmiEntry* module = nullptr;
    usize map_index{};
    usize cells_index{};
    usize scenes_index{};
    usize module_index{};
};

// Recognizes the normalized canonical archive path `bin/worldNN/areaNNN.emi` and its area id.
[[nodiscard]] bool canonical_field_area(std::string_view normalized_path, u32& area) noexcept;

// Finds the unique canonical map, cells, scenes and module entries of a canonical area archive.
[[nodiscard]] bool canonical_field_entries(const content::retail::EmiArchive& archive, u32 area,
                                           FieldArchiveEntries& entries) noexcept;

// Validates Studio actor placement edits against the original field module and applies only
// position, facing and scene operands. The original module is left untouched on failure.
[[nodiscard]] bool apply_field_placement(const FieldPlacement& field, std::span<byte> original,
                                         std::span<const byte> candidate) noexcept;

} // namespace bof3::legacy
