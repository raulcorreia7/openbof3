#pragma once

// Bridge between fixed 128 KiB / 15-slot PS1 memory card images (.mcr/.mcd/.srm)
// and the uncapped, versioned foundation::io::SaveArchive container (schema = 1).

#include <content/retail/memcard.hpp>
#include <foundation/io/save_archive.hpp>

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace content::retail {

inline constexpr u32 kMemCardLegacySectionSchema = 1U;
inline constexpr std::string_view kMemCardLegacySectionNamespace = "ps1.memcard.slot";

// Validates a 128 KiB PS1 card image and imports all single/multi-block saves into a SaveArchive.
// Each imported slot carries a SectionKind::LegacyImport section recording its original slot metadata.
[[nodiscard]] std::expected<foundation::io::SaveArchive, std::string>
import_memcard_to_archive(std::span<const std::byte> card, std::string_view profile_id = "memcard");

// Formats a blank 128 KiB PS1 card image and writes every slot from archive.
// Fails explicitly if any slot exceeds 122880 bytes or total required blocks exceed 15.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
export_archive_to_memcard(const foundation::io::SaveArchive& archive);

} // namespace content::retail
