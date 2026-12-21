#include "posix.hpp"

#include <foundation/host/files.hpp>

#include "backend.hpp"

#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace foundation::host::posix {
namespace {

class file_source final : public io::byte_source {
public:
    explicit file_source(opened_file file) : file_(std::move(file)) {}

    std::uint64_t size() const noexcept override { return file_.size; }

    std::expected<std::size_t, io::read_error> read_at(std::uint64_t offset, std::span<std::byte> out) const override {
        if (offset > file_.size) return std::unexpected(io::read_error::out_of_range);
        const auto wanted = static_cast<std::size_t>(std::min<std::uint64_t>(out.size(), file_.size - offset));
        std::size_t count = 0;
        while (count < wanted) {
            const auto n =
                ::pread(file_.fd.get(), out.data() + count, wanted - count, static_cast<off_t>(offset + count));
            if (n < 0 && errno == EINTR) continue;
            // A file that shrank after it was opened cannot keep the size it promised.
            if (n <= 0) return std::unexpected(io::read_error::source_failed);
            count += static_cast<std::size_t>(n);
        }
        return count;
    }

private:
    opened_file file_;
};

} // namespace

io::vfs_error error_of(int error) {
    switch (error) {
    case ENOENT:
        return io::vfs_error::not_found;
    case EACCES:
    case EPERM:
    case ELOOP:
    case ENOTDIR:
    case EISDIR:
        return io::vfs_error::denied;
    default:
        return io::vfs_error::io;
    }
}

namespace {
// Why name in directory could not be opened as a directory. With O_NOFOLLOW both a link and an
// ordinary file give ENOTDIR or ELOOP: a link is refused, while a file just means that nothing
// lies below it, as in every other mount.
io::vfs_error not_a_directory(int directory, const char* name, int error) {
    struct stat status{};
    if (::fstatat(directory, name, &status, AT_SYMLINK_NOFOLLOW) != 0) return error_of(errno);
    return S_ISLNK(status.st_mode) ? error_of(error) : io::vfs_error::not_found;
}
} // namespace

std::expected<descriptor, io::vfs_error> open_directory(int root, std::string_view directory, bool create) {
    descriptor current(::dup(root));
    if (current.get() < 0) return std::unexpected(error_of(errno));
    while (!directory.empty()) {
        const auto slash = directory.find('/');
        const std::string name(directory.substr(0, slash));
        directory.remove_prefix(slash == std::string_view::npos ? directory.size() : slash + 1);

        descriptor next(::openat(current.get(), name.c_str(), open_flags | O_DIRECTORY));
        if (next.get() < 0 && errno == ENOENT && create) {
            if (::mkdirat(current.get(), name.c_str(), 0700) != 0 && errno != EEXIST)
                return std::unexpected(error_of(errno));
            next = descriptor(::openat(current.get(), name.c_str(), open_flags | O_DIRECTORY));
        }
        if (next.get() < 0 && !create && (errno == ENOTDIR || errno == ELOOP))
            return std::unexpected(not_a_directory(current.get(), name.c_str(), errno));
        if (next.get() < 0) return std::unexpected(error_of(errno));
        current = std::move(next);
    }
    return current;
}

std::expected<void, io::vfs_error> for_each_entry(int directory, const entry_visitor& visit) {
    // A dup would share the directory's read position; opening "." gives an independent one.
    const int listing_fd = ::openat(directory, ".", O_RDONLY | O_CLOEXEC | O_DIRECTORY);
    if (listing_fd < 0) return std::unexpected(error_of(errno));
    DIR* listing = ::fdopendir(listing_fd);
    if (!listing) {
        ::close(listing_fd);
        return std::unexpected(error_of(errno));
    }
    const std::unique_ptr<DIR, int (*)(DIR*)> closer(listing, ::closedir);

    for (;;) {
        // readdir reports both the end and an error with nullptr; only errno tells them apart.
        errno = 0;
        const dirent* entry = ::readdir(listing);
        if (!entry && errno != 0) return std::unexpected(error_of(errno));
        if (!entry) return {};
        const std::string_view name = entry->d_name;
        if (name == "." || name == "..") continue;
        struct stat status{};
        if (::fstatat(directory, entry->d_name, &status, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno == ENOENT) continue;
            return std::unexpected(error_of(errno));
        }
        if (auto result = visit(name, status); !result) return result;
    }
}

std::expected<opened_file, io::vfs_error> open_file(int directory, std::string_view name) {
    descriptor file(::openat(directory, std::string(name).c_str(), open_flags | O_NONBLOCK));
    if (file.get() < 0) return std::unexpected(error_of(errno));
    struct stat status{};
    if (::fstat(file.get(), &status) != 0) return std::unexpected(error_of(errno));
    if (!S_ISREG(status.st_mode) || status.st_size < 0) return std::unexpected(io::vfs_error::denied);
    return opened_file{std::move(file), static_cast<std::uint64_t>(status.st_size)};
}

std::unique_ptr<io::byte_source> make_file_source(opened_file file) {
    return std::make_unique<file_source>(std::move(file));
}

} // namespace foundation::host::posix

namespace foundation::host::backend {
namespace {
using io::vfs_error;

std::expected<void, vfs_error> scan_into(int directory, const std::string& prefix, std::size_t depth,
                                         const directory_limits& limits, std::vector<std::string>& files) {
    if (depth > limits.max_depth) return std::unexpected(vfs_error::too_large);
    return posix::for_each_entry(
        directory, [&](std::string_view name, const struct stat& status) -> std::expected<void, vfs_error> {
            if (S_ISREG(status.st_mode)) {
                if (files.size() == limits.max_files) return std::unexpected(vfs_error::too_large);
                files.push_back(prefix + std::string(name));
            } else if (S_ISDIR(status.st_mode)) {
                const posix::descriptor child(
                    ::openat(directory, std::string(name).c_str(), posix::open_flags | O_DIRECTORY));
                if (child.get() < 0) return std::unexpected(posix::error_of(errno));
                return scan_into(child.get(), prefix + std::string(name) + '/', depth + 1, limits, files);
            }
            return {};
        });
}
} // namespace

class root {
public:
    explicit root(posix::descriptor fd) : fd(std::move(fd)) {}
    posix::descriptor fd;
};

void root_deleter::operator()(root* opened) const noexcept {
    delete opened;
}

std::expected<root_ptr, vfs_error> open_root(const std::filesystem::path& path) {
    posix::descriptor fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY));
    if (fd.get() < 0) return std::unexpected(posix::error_of(errno));
    return root_ptr(new root(std::move(fd)));
}

std::expected<std::vector<std::string>, vfs_error> scan(const root& opened, const directory_limits& limits) {
    std::vector<std::string> files;
    if (auto walked = scan_into(opened.fd.get(), "", 0, limits, files); !walked) return std::unexpected(walked.error());
    return files;
}

// Walks the on-disk spelling one component at a time so no link in the path is followed.
std::expected<std::unique_ptr<io::byte_source>, vfs_error> open_file(const root& opened, std::string_view spelling) {
    const auto slash = spelling.rfind('/');
    const auto parent =
        posix::open_directory(opened.fd.get(), slash == std::string_view::npos ? "" : spelling.substr(0, slash));
    if (!parent) return std::unexpected(parent.error());
    auto file =
        posix::open_file(parent->get(), slash == std::string_view::npos ? spelling : spelling.substr(slash + 1));
    if (!file) return std::unexpected(file.error());
    return posix::make_file_source(std::move(*file));
}

} // namespace foundation::host::backend

namespace foundation::host {

std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> open_file_source(const std::filesystem::path& path) {
    auto file = posix::open_file(AT_FDCWD, path.native());
    if (!file) return std::unexpected(file.error());
    return posix::make_file_source(std::move(*file));
}

} // namespace foundation::host
