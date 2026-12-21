#include <foundation/host/files.hpp>

#include "backend.hpp"

#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <system_error>

using namespace foundation::types;

namespace foundation::host::backend {
namespace {
constexpr int open_flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW;

struct opened_file {
    descriptor fd;
    u64 size;
};

entry_status describe(const struct stat& status) {
    return {status.st_size < 0 ? 0 : static_cast<u64>(status.st_size), S_ISDIR(status.st_mode), S_ISREG(status.st_mode),
            S_ISLNK(status.st_mode)};
}

class file_source final : public io::byte_source {
public:
    explicit file_source(opened_file file) : file_(std::move(file)) {}

    u64 size() const noexcept override { return file_.size; }

    std::expected<usize, io::read_error> read_at(u64 offset, std::span<byte> out) const override {
        if (offset > file_.size) return std::unexpected(io::read_error::out_of_range);
        const auto wanted = static_cast<usize>(std::min<u64>(out.size(), file_.size - offset));
        usize count = 0;
        while (count < wanted) {
            const auto n =
                ::pread(file_.fd.get(), out.data() + count, wanted - count, static_cast<off_t>(offset + count));
            if (n < 0 && errno == EINTR) continue;
            // A file that shrank after it was opened cannot keep the size it promised.
            if (n <= 0) return std::unexpected(io::read_error::source_failed);
            count += static_cast<usize>(n);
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

std::expected<directory_handle, io::vfs_error> open_root(const std::filesystem::path& path, root_access access) {
    int flags = O_RDONLY | O_CLOEXEC | O_DIRECTORY;
    if (access == root_access::write) {
        std::error_code error;
        std::filesystem::create_directories(path, error);
        if (error) return std::unexpected(error_of(error.value()));
        flags |= O_NOFOLLOW;
    }
    directory_handle root(::open(path.c_str(), flags));
    if (root.get() < 0) return std::unexpected(error_of(errno));
    return root;
}

std::expected<directory_handle, io::vfs_error> open_directory(const directory_handle& root, std::string_view relative,
                                                              bool create) {
    descriptor current(::fcntl(root.get(), F_DUPFD_CLOEXEC, 0));
    if (current.get() < 0) return std::unexpected(error_of(errno));
    while (!relative.empty()) {
        const auto slash = relative.find('/');
        const std::string name(relative.substr(0, slash));
        relative.remove_prefix(slash == std::string_view::npos ? relative.size() : slash + 1);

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

std::expected<void, io::vfs_error> for_each_entry(const directory_handle& parent, const entry_visitor& visit) {
    const int directory = parent.get();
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
        if (auto result = visit(name, describe(status)); !result) return result;
    }
}

namespace {
std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> open_at(int directory, std::string_view name) {
    descriptor file(::openat(directory, std::string(name).c_str(), open_flags | O_NONBLOCK));
    if (file.get() < 0) return std::unexpected(error_of(errno));
    struct stat status{};
    if (::fstat(file.get(), &status) != 0) return std::unexpected(error_of(errno));
    if (!S_ISREG(status.st_mode) || status.st_size < 0) return std::unexpected(io::vfs_error::denied);
    return std::make_unique<file_source>(opened_file{std::move(file), static_cast<u64>(status.st_size)});
}
} // namespace

std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> open_file(const directory_handle& parent,
                                                                         std::string_view name) {
    return open_at(parent.get(), name);
}

namespace {
std::expected<descriptor, i32> create_entry(int directory, const std::string& name) {
    descriptor fd(::openat(directory, name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (fd.get() < 0) return std::unexpected(static_cast<i32>(errno));
    return fd;
}

std::expected<void, i32> write_fd(int fd, std::span<const byte> bytes) {
    while (!bytes.empty()) {
        const auto n = ::write(fd, bytes.data(), bytes.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return std::unexpected(static_cast<i32>(errno));
        if (n == 0) return std::unexpected(static_cast<i32>(EIO));
        bytes = bytes.subspan(static_cast<usize>(n));
    }
    return {};
}

std::expected<void, i32> flush_fd(int fd) {
    if (::fsync(fd) != 0) return std::unexpected(static_cast<i32>(errno));
    return {};
}

std::expected<void, i32> close_fd(int fd) {
    if (::close(fd) != 0) return std::unexpected(static_cast<i32>(errno));
    return {};
}

std::expected<void, i32> rename_entry(int directory, std::string_view from, std::string_view to) {
    if (::renameat(directory, std::string(from).c_str(), directory, std::string(to).c_str()) != 0)
        return std::unexpected(static_cast<i32>(errno));
    return {};
}
} // namespace

std::expected<entry_status, io::vfs_error> stat_entry(const directory_handle& parent, std::string_view name) {
    struct stat status{};
    if (::fstatat(parent.get(), std::string(name).c_str(), &status, AT_SYMLINK_NOFOLLOW) != 0)
        return std::unexpected(error_of(errno));
    return describe(status);
}

namespace {
std::expected<void, i32> replace_at(int directory, std::string_view name, std::string_view temporary,
                                    std::span<const byte> bytes) {
    struct cleanup {
        int directory;
        const std::string& name;
        bool active = true;
        ~cleanup() {
            if (active) static_cast<void>(::unlinkat(directory, name.c_str(), 0));
        }
    };
    const std::string temp(temporary);
    auto file = create_entry(directory, temp);
    if (!file) return std::unexpected(file.error());
    cleanup guard{directory, temp};
    if (auto written = write_fd(file->get(), bytes); !written) return std::unexpected(written.error());
    if (auto flushed = flush_fd(file->get()); !flushed) return std::unexpected(flushed.error());
    const int fd = file->release();
    if (auto closed = close_fd(fd); !closed) return std::unexpected(closed.error());
    if (auto renamed = rename_entry(directory, temporary, name); !renamed) return std::unexpected(renamed.error());
    guard.active = false;
    return {};
}

} // namespace

std::expected<void, io::vfs_error> replace_file_contents(const directory_handle& directory, std::string_view name,
                                                         std::string_view temporary, std::span<const byte> bytes) {
    return replace_at(directory.get(), name, temporary, bytes).transform_error(error_of);
}

std::expected<void, io::vfs_error> flush_directory(const directory_handle& directory) {
    return flush_fd(directory.get()).transform_error(error_of);
}

std::expected<void, io::vfs_error> remove_entry(const directory_handle& directory, std::string_view name) {
    if (::unlinkat(directory.get(), std::string(name).c_str(), 0) != 0) return std::unexpected(error_of(errno));
    return {};
}

std::string temporary_name(std::string_view name, types::u64 instance, types::u64 sequence) {
    // The ':' keeps temporary names out of the virtual namespace: normalize_path rejects them.
    return std::string(name) + ":tmp:" + std::to_string(static_cast<types::u64>(::getpid())) + ":" +
           std::to_string(instance) + ":" + std::to_string(sequence);
}

} // namespace foundation::host::backend

namespace foundation::host {
std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> open_file_source(const std::filesystem::path& path) {
    return backend::open_at(AT_FDCWD, path.native());
}

namespace fs = std::filesystem;
namespace {
[[noreturn]] void fail(const fs::path& path, types::i32 error) {
    throw std::system_error(error, std::generic_category(), path.string());
}
} // namespace

void replace_file(const fs::path& path, std::string_view bytes) {
    const fs::path parent = path.parent_path();
    if (!parent.empty()) fs::create_directories(parent);
    const fs::path parent_or_dot = parent.empty() ? fs::path(".") : parent;
    backend::descriptor directory(::open(parent_or_dot.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY));
    if (directory.get() < 0) fail(path, errno);

    const std::string name = path.filename().string();
    const auto instance = static_cast<types::u64>(reinterpret_cast<types::uptr>(&path));
    const auto payload = std::as_bytes(std::span(bytes));
    for (types::u32 attempt = 0; attempt < 64; ++attempt) {
        const auto temporary = backend::temporary_name(name, instance, attempt);
        auto replaced = backend::replace_at(directory.get(), name, temporary, payload);
        if (replaced) {
            if (auto flushed = backend::flush_fd(directory.get()); !flushed) fail(path, flushed.error());
            return;
        }
        if (replaced.error() != EEXIST) fail(path, replaced.error());
    }
    fail(path, EEXIST);
}

} // namespace foundation::host
