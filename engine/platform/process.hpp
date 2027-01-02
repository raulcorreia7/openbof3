#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace platform::os {

[[nodiscard]] core::Str QuoteWindowsArg(core::StrView arg);
[[nodiscard]] core::Str BuildWindowsCommandLine(const std::vector<core::Str>& argv);
[[nodiscard]] core::Expected<int, core::Str> SpawnAndWait(const std::vector<core::Str>& argv);

} // namespace platform::os

namespace platform {

// Client tools run without a shell. A failed build returns the combined compiler diagnostics.
[[nodiscard]] core::Expected<void, core::Str> RunTool(const std::vector<core::Str>& argv);

} // namespace platform
