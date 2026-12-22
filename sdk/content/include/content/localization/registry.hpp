#pragma once

#include <content/retail/registry.hpp>

namespace bof3::l10n {

// Includes retail codecs and explicit field encodings, which have no magic.
std::span<const retail::Format> formats();

} // namespace bof3::l10n
