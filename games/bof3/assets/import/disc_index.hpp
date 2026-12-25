#pragma once

#include <bof3/assets/import/disc_source.hpp>

#include "disc_location.hpp"

namespace bof3::assets::import::disc {

[[nodiscard]] Expected<std::vector<DiscFileEntry>, Str> ImageFiles(const Image& image);
[[nodiscard]] SectorLayout StreamLayout(const io::ByteSource& source);

} // namespace bof3::assets::import::disc
