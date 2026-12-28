#include <engine/platform/fs/backend.hpp>

#include <cerrno>
#include <fcntl.h>
#include <string>
#include <sys/syscall.h>
#include <unistd.h>
#if __has_include(<linux/openat2.h>)
  #include <linux/openat2.h>
#endif

namespace platform::backend {

namespace {

constexpr core::usize kInitialFdLinkBytes = 256u;
constexpr int kMaxFdLinkAttempts = 4;

bool ReadFdPath(int fd, std::string& out) {
    const std::string link = "/proc/self/fd/" + std::to_string(fd);
    out.assign(kInitialFdLinkBytes, '\0');
    for (int attempt = 0; attempt < kMaxFdLinkAttempts; ++attempt) {
        const ssize_t n = ::readlink(link.c_str(), out.data(), out.size());
        if (n < 0) return false;
        if (static_cast<core::usize>(n) < out.size()) {
            out.resize(static_cast<core::usize>(n));
            return true;
        }
        out.resize(out.size() * 2u);
    }
    return false;
}

bool IsWithinRootFd(int root_fd, int child_fd) {
    std::string root_path;
    std::string child_path;
    if (!ReadFdPath(root_fd, root_path) || !ReadFdPath(child_fd, child_path)) return true;
    if (root_path == "/") return child_path.starts_with('/');
    return child_path.size() > root_path.size() && child_path.starts_with(root_path) &&
           child_path[root_path.size()] == '/';
}

} // namespace

int OpenAtRooted(int dirfd, const char* name, int flags, unsigned int mode) {
#if defined(SYS_openat2) && defined(RESOLVE_BENEATH)
    open_how how{};
    how.flags = static_cast<decltype(how.flags)>(static_cast<unsigned int>(flags | O_NOFOLLOW));
    how.mode = (flags & O_CREAT) != 0 ? static_cast<decltype(how.mode)>(mode) : 0u;
    how.resolve = static_cast<decltype(how.resolve)>(RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS);
    const long fd = ::syscall(SYS_openat2, dirfd, name, &how, sizeof(how));
    if (fd >= 0 || errno != ENOSYS) return static_cast<int>(fd);
#endif
    const int fallback_fd = (flags & O_CREAT) != 0
                                ? ::openat(dirfd, name, flags | O_NOFOLLOW, static_cast<mode_t>(mode))
                                : ::openat(dirfd, name, flags | O_NOFOLLOW);
    if (fallback_fd >= 0 && !IsWithinRootFd(dirfd, fallback_fd)) {
        ::close(fallback_fd);
        errno = EXDEV;
        return -1;
    }
    return fallback_fd;
}

} // namespace platform::backend
