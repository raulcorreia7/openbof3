#include "process.hpp"

#include <engine/platform/process.hpp>

namespace launcher {

core::Str QuoteWindowsArg(core::StrView arg) {
    return platform::os::QuoteWindowsArg(arg);
}

core::Str BuildWindowsCommandLine(const std::vector<core::Str>& argv) {
    return platform::os::BuildWindowsCommandLine(argv);
}

core::Expected<int, core::Str> SpawnAndWait(const std::vector<core::Str>& argv) {
    if (argv.empty() || argv.front().empty()) {
        return std::unexpected(core::Str{"launcher: empty client command"});
    }
    return platform::os::SpawnAndWait(argv);
}

} // namespace launcher
