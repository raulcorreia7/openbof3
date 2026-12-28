#include "../process.hpp"

#include <cerrno>
#include <cstring>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace launcher::internal {

core::Expected<int, core::Str> SpawnAndWaitPlatform(const std::vector<core::Str>& argv) {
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
}

} // namespace launcher::internal
