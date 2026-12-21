#include <foundation/host/files.hpp>

#include "posix.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <stdexcept>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>
#include <utility>

namespace foundation::host {
namespace fs = std::filesystem;
namespace {
[[noreturn]] void fail(const fs::path& path) {
    throw std::system_error(errno, std::generic_category(), path.string());
}
} // namespace

std::string read_file(const fs::path& path, std::size_t limit) {
    const posix::descriptor file(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (file.get() < 0) fail(path);
    struct stat status{};
    if (::fstat(file.get(), &status) != 0) fail(path);
    if (!S_ISREG(status.st_mode) || status.st_size < 0 || std::cmp_greater(status.st_size, limit))
        throw std::runtime_error("Expected a bounded regular file");
    std::string bytes(static_cast<std::size_t>(status.st_size), '\0');
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        auto n = ::read(file.get(), bytes.data() + offset, bytes.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) fail(path);
        if (!n) throw std::runtime_error("File truncated during read");
        offset += static_cast<std::size_t>(n);
    }
    return bytes;
}

void replace_file(const fs::path& path, std::string_view bytes) {
    if (!path.parent_path().empty()) fs::create_directories(path.parent_path());
    auto temp = path.string() + ".XXXXXX";
    posix::descriptor file(::mkstemp(temp.data()));
    if (file.get() < 0) fail(path);
    struct Cleanup {
        const std::string& path;
        bool active = true;
        ~Cleanup() {
            if (active) ::unlink(path.c_str());
        }
    } cleanup{temp};
    while (!bytes.empty()) {
        auto n = ::write(file.get(), bytes.data(), bytes.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) fail(path);
        if (!n) throw std::runtime_error("Write made no progress");
        bytes.remove_prefix(static_cast<std::size_t>(n));
    }
    if (::fsync(file.get()) != 0) fail(path);
    const int result = ::close(file.release());
    if (result != 0 || ::rename(temp.c_str(), path.c_str()) != 0) fail(path);
    cleanup.active = false;
}
} // namespace foundation::host
