#pragma once

// Bridge between fixed 128 KiB / 15-slot PS1 memory card images (.mcr/.mcd/.srm)
// and the uncapped, versioned io::SaveArchive container (schema = 1).

#include <bof3/assets/formats/memcard.hpp>
#include <engine/core/save/save_archive.hpp>

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bof3::assets::formats {

inline constexpr u32 kMemCardClassicSectionSchema = 1U;
inline constexpr std::string_view kMemCardClassicSectionNamespace = "ps1.memcard.slot";

// Validates a 128 KiB PS1 card image and imports all single/multi-block saves into a SaveArchive.
// Each imported slot carries a SectionKind::ClassicImport section recording its original slot metadata.
[[nodiscard]] std::expected<io::SaveArchive, std::string>
ImportMemcardToArchive(std::span<const std::byte> card, std::string_view profile_id = "memcard");

// Formats a blank 128 KiB PS1 card image and writes every slot from archive.
// Fails explicitly if any slot exceeds 122880 bytes or total required blocks exceed 15.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string> ExportArchiveToMemcard(const io::SaveArchive& archive);

} // namespace bof3::assets::formats
