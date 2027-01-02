#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::usize;
inline constexpr usize kEmiHeaderSize = 0x10;
inline constexpr usize kEmiTocEntrySize = 0x10;
inline constexpr usize kEmiSectorSize = 0x800;
inline constexpr usize kEmiMagicSize = 8;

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
    std::array<std::byte, kEmiMagicSize> magic{};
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

EmiArchive ParseEmiToc(std::span<const std::byte> header_sector, u64 file_size);
[[nodiscard]] std::optional<std::span<const std::byte>> SliceEmiEntry(std::span<const std::byte> archive, u32 ram_ptr,
                                                                      u16 file_type = 0u);
// Payloads borrow the parsed archive until its entries are replaced or destroyed.
[[nodiscard]] std::span<const std::byte> FindEntry(const EmiArchive& archive, u32 address, u16 type = 0) noexcept;
[[nodiscard]] std::span<const std::byte> Entry(const EmiArchive& archive, u32 address, u16 type = 0);
EmiArchive ParseEmi(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeEmi(const EmiArchive& archive);

void ReplaceEmiPayload(EmiArchive& archive, usize index, std::span<const std::byte> payload);
void RelocateEmiEntry(EmiArchive& archive, usize index, u32 ram_ptr);

std::vector<std::byte> RebuildEmi(std::span<const std::byte> original, std::span<const EmiReplacement> replacements,
                                  std::span<const EmiRelocation> relocations = {});

} // namespace bof3::assets::formats
