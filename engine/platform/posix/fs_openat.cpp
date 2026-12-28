#include <engine/platform/fs/backend.hpp>

#include <fcntl.h>

namespace platform::backend {

int OpenAtRooted(int dirfd, const char* name, int flags, unsigned int mode) {
    return (flags & O_CREAT) != 0 ? ::openat(dirfd, name, flags | O_NOFOLLOW, static_cast<mode_t>(mode))
                                  : ::openat(dirfd, name, flags | O_NOFOLLOW);
}

} // namespace platform::backend
