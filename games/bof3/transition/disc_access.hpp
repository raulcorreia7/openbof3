#pragma once

#include "console/cdrom/disc.h"

#include <memory>
#include <string_view>

namespace bof3::transition {
[[nodiscard]] std::unique_ptr<psx::IDiscSource> open_disc(std::string_view path, std::string_view boot_exe,
                                                          psx::DiscCatalog catalog);
} // namespace bof3::transition
