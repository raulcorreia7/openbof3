#pragma once

#include <content/retail/registry.hpp>

namespace content::localization {

// Includes retail codecs and explicit field encodings, which have no magic.
std::span<const retail::Format> formats();

} // namespace content::localization
