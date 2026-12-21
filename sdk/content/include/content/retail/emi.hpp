#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

inline constexpr usize emi_header_size = 0x10;
inline constexpr usize emi_toc_entry_size = 0x10;
inline constexpr usize emi_sector_size = 0x800;

struct EmiEntry {
    u64 offset = 0;
    u32 size = 0;
    u32 ram_ptr = 0;
    u32 first_word = 0;
    u16 file_type = 0;
    u16 table_unknown = 0;
    std::vector<std::byte> payload;
    std::vector<std::byte> padding;
};

struct EmiArchive {
    u32 version = 0;
    std::array<std::byte, 8> magic{};
    std::vector<std::byte> header_padding;
    std::vector<EmiEntry> entries;
    std::vector<std::byte> trailing_padding;
};

struct EmiReplacement {
    usize index;
    std::span<const std::byte> payload;
};

struct EmiRelocation {
    usize index;
    u32 ram_ptr;
};

EmiArchive parse_emi(std::span<const std::byte> bytes);
std::vector<std::byte> encode_emi(const EmiArchive& archive);

void replace_emi_payload(EmiArchive& archive, usize index, std::span<const std::byte> payload);
void relocate_emi_entry(EmiArchive& archive, usize index, u32 ram_ptr);

std::vector<std::byte> rebuild_emi(std::span<const std::byte> original, std::span<const EmiReplacement> replacements,
                                   std::span<const EmiRelocation> relocations = {});

} // namespace content::retail
