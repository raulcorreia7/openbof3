#pragma once

#include <bof3/importer/disc_source.hpp>

#include "disc_location.hpp"

namespace bof3::importer::disc {

[[nodiscard]] Expected<std::vector<DiscFileEntry>, Str> image_files(const Image& image);
[[nodiscard]] SectorLayout stream_layout(const io::byte_source& source);

} // namespace bof3::importer::disc
