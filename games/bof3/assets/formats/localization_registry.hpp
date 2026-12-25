#pragma once

#include <bof3/assets/formats/registry.hpp>

namespace bof3::assets::formats {

// Includes retail codecs and explicit field encodings, which have no magic.
std::span<const Format> LocalizationFormats();

} // namespace bof3::assets::formats
