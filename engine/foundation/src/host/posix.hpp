#pragma once

#include <foundation/io/vfs.hpp>

#include <cstdint>
#include <expected>
#include <fcntl.h>
#include <functional>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace foundation::host::posix {

inline constexpr int open_flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW;

io::vfs_error error_of(int error);

class descriptor {
public:
    explicit descriptor(int fd = -1) noexcept : fd_(fd) {}
    descriptor(descriptor&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
    descriptor& operator=(descriptor&& other) noexcept {
        std::swap(fd_, other.fd_);
        return *this;
    }
    ~descriptor() {
        if (fd_ >= 0) ::close(fd_);
    }
    [[nodiscard]] int get() const noexcept { return fd_; }
    [[nodiscard]] int release() noexcept { return std::exchange(fd_, -1); }

private:
    int fd_;
};

// Opens directory, a relative '/'-separated path under root, one component at a time with
// O_NOFOLLOW so no link is followed. "" opens root itself. With create, missing directories are
// made with mode 0700. A link on the way is denied; a regular file on the way is not_found when
// reading and denied with create.
std::expected<descriptor, io::vfs_error> open_directory(int root, std::string_view directory, bool create = false);

// Calls visit(name, status) for each entry of directory except "." and "..", with status read
// without following links. The walk uses its own cursor, so walks never disturb each other. An
// entry removed during the walk is skipped; any other error, or an error from visit, stops it.
using entry_visitor =
    std::function<std::expected<void, io::vfs_error>(std::string_view name, const struct stat& status)>;
std::expected<void, io::vfs_error> for_each_entry(int directory, const entry_visitor& visit);

// Opens a regular file read-only without following a link at its name.
struct opened_file {
    descriptor fd;
    std::uint64_t size;
};
std::expected<opened_file, io::vfs_error> open_file(int directory, std::string_view name);

// A source over an open file; a file that shrank after it was opened reports source_failed.
std::unique_ptr<io::byte_source> make_file_source(opened_file file);

} // namespace foundation::host::posix
