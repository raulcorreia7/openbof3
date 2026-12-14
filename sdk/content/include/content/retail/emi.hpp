#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

inline constexpr std::size_t emi_header_size = 0x10;
inline constexpr std::size_t emi_toc_entry_size = 0x10;
inline constexpr std::size_t emi_sector_size = 0x800;

struct EmiEntry {
    std::uint64_t offset = 0;
    std::uint32_t size = 0;
    std::uint32_t ram_ptr = 0;
    std::uint32_t first_word = 0;
    std::uint16_t file_type = 0;
    std::uint16_t table_unknown = 0;
    std::vector<std::byte> payload;
    std::vector<std::byte> padding;
};

struct EmiArchive {
    std::uint32_t version = 0;
    std::array<std::byte, 8> magic{};
    std::vector<std::byte> header_padding;
    std::vector<EmiEntry> entries;
    std::vector<std::byte> trailing_padding;
};

struct EmiReplacement {
    std::size_t index;
    std::span<const std::byte> payload;
};

struct EmiRelocation {
    std::size_t index;
    std::uint32_t ram_ptr;
};

EmiArchive parse_emi(std::span<const std::byte> bytes);
std::vector<std::byte> encode_emi(const EmiArchive& archive);

void replace_emi_payload(EmiArchive& archive, std::size_t index,
                         std::span<const std::byte> payload);
void relocate_emi_entry(EmiArchive& archive, std::size_t index, std::uint32_t ram_ptr);

std::vector<std::byte> rebuild_emi(std::span<const std::byte> original,
                                   std::span<const EmiReplacement> replacements,
                                   std::span<const EmiRelocation> relocations = {});

} // namespace content::retail
