#include "process.hpp"

#include <string>
#include <vector>

#if defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
#else
  #include <cerrno>
  #include <cstring>
  #include <sys/wait.h>
  #include <unistd.h>
#endif

namespace launcher {

#if defined(_WIN32)
namespace {

[[nodiscard]] core::Expected<std::wstring, core::Str> Utf8ToWide(core::StrView utf8) {
    if (utf8.empty()) return std::wstring{};
    const int needed =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return std::unexpected(core::Str{"launcher: invalid UTF-8 in client command line"});
    }
    std::wstring out(static_cast<core::usize>(needed), L'\0');
    const int written = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()),
                                            out.data(), needed);
    if (written <= 0) {
        return std::unexpected(core::Str{"launcher: failed to encode UTF-16 client command line"});
    }
    return out;
}

} // namespace
#endif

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
#if defined(_WIN32)
    auto wcmdline = Utf8ToWide(BuildWindowsCommandLine(argv));
    if (!wcmdline) return std::unexpected(std::move(wcmdline.error()));
    wcmdline->push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, wcmdline->data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        return std::unexpected(core::Str{"launcher: failed to launch client executable"});
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return static_cast<int>(code);
#else
    std::vector<char*> c_argv{};
    c_argv.reserve(argv.size() + 1u);
    for (const auto& s : argv) {
        c_argv.push_back(const_cast<char*>(s.c_str()));
    }
    c_argv.push_back(nullptr);
    const pid_t pid = ::fork();
    if (pid < 0) {
        return std::unexpected(core::Str{"launcher: fork failed: "} + std::strerror(errno));
    }
    if (pid == 0) {
        constexpr int kExitExecFailed = 127;
        ::execvp(c_argv[0], c_argv.data());
        ::_exit(kExitExecFailed);
    }
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return std::unexpected(core::Str{"launcher: waitpid failed: "} + std::strerror(errno));
        }
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return 1;
#endif
}

} // namespace launcher
