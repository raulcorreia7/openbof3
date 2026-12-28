#include "process.hpp"

#include <vector>

namespace launcher {

namespace internal {
[[nodiscard]] core::Expected<int, core::Str> SpawnAndWaitPlatform(const std::vector<core::Str>& argv);
} // namespace internal

core::Str QuoteWindowsArg(core::StrView arg) {
    const bool needs_quotes = arg.empty() || arg.find_first_of(" \t\n\v\"") != core::StrView::npos;
    if (!needs_quotes) return core::Str{arg};

    core::Str out{};
    out.reserve(arg.size() + 2u);
    out.push_back('"');
    core::usize backslashes = 0u;
    for (const char ch : arg) {
        if (ch == '\\') {
            ++backslashes;
            continue;
        }
        if (ch == '"') {
            out.append(backslashes * 2u + 1u, '\\');
            out.push_back('"');
        } else {
            if (backslashes > 0u) out.append(backslashes, '\\');
            out.push_back(ch);
        }
        backslashes = 0u;
    }
    if (backslashes > 0u) out.append(backslashes * 2u, '\\');
    out.push_back('"');
    return out;
}

core::Str BuildWindowsCommandLine(const std::vector<core::Str>& argv) {
    core::Str cmdline{};
    for (core::usize i = 0u; i < argv.size(); ++i) {
        if (i > 0u) cmdline.push_back(' ');
        cmdline.append(QuoteWindowsArg(argv[i]));
    }
    return cmdline;
}

core::Expected<int, core::Str> SpawnAndWait(const std::vector<core::Str>& argv) {
    if (argv.empty() || argv.front().empty()) {
        return std::unexpected(core::Str{"launcher: empty client command"});
    }
    return internal::SpawnAndWaitPlatform(argv);
}

} // namespace launcher
