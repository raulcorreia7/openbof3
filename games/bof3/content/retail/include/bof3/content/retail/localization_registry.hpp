#pragma once

#include <bof3/content/retail/registry.hpp>

namespace bof3::retail {

// Includes retail codecs and explicit field encodings, which have no magic.
std::span<const Format> localization_formats();

} // namespace bof3::retail
