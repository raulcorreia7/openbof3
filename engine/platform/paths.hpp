#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

namespace platform {

// Returns the OS-conventional user data directory for `app_name`, or empty when unavailable.
[[nodiscard]] core::Str DefaultUserDataDir(core::StrView app_name);
[[nodiscard]] core::Str ResolveDefaultModulePath(core::StrView compiled, core::StrView argv0);
[[nodiscard]] core::u64 QuerySystemRamMb() noexcept;

} // namespace platform
