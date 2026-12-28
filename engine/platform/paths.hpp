#pragma once

#include <engine/core/strings.hpp>

namespace platform {

// Returns the OS-conventional user data directory for `app_name`, or empty when unavailable.
[[nodiscard]] core::Str DefaultUserDataDir(core::StrView app_name);

} // namespace platform
