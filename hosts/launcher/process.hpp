#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace launcher {

[[nodiscard]] core::Expected<int, core::Str> SpawnAndWait(const std::vector<core::Str>& argv);

} // namespace launcher
