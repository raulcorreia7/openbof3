#include "process.hpp"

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

core::Expected<int, core::Str> SpawnAndWait(const std::vector<core::Str>& argv) {
    if (argv.empty() || argv.front().empty()) {
        return std::unexpected(core::Str{"launcher: empty client command"});
    }
#if defined(_WIN32)
    core::Str cmdline{};
    for (core::usize i = 0u; i < argv.size(); ++i) {
        if (i > 0u) cmdline.push_back(' ');
        cmdline.push_back('"');
        cmdline.append(argv[i]);
        cmdline.push_back('"');
    }
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, cmdline.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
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
        ::execvp(c_argv[0], c_argv.data());
        ::_exit(127);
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
