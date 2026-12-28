#include <engine/core/fs/files.hpp>

#include "backend.hpp"

#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>

#if defined(__linux__)
  #include <sys/syscall.h>
  #if __has_include(<linux/openat2.h>)
    #include <linux/openat2.h>
  #endif
#endif

using namespace core;

namespace platform::backend {
Descriptor::~Descriptor() noexcept {
    if (m_fd >= 0) ::close(m_fd);
}

namespace {
constexpr int kOpenFlags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW;
constexpr mode_t kDirModeOwnerOnly = 0700;
constexpr mode_t kFileModeOwnerOnly = 0600;
constexpr core::u32 kMaxTempFileAttempts = 64u;

struct OpenedFile {
    Descriptor fd;
    u64 size;
};

EntryStatus Describe(const struct stat& status) {
    return {status.st_size < 0 ? 0 : static_cast<u64>(status.st_size), S_ISDIR(status.st_mode), S_ISREG(status.st_mode),
            S_ISLNK(status.st_mode)};
}

class FileSource final : public io::ByteSource {
public:
    explicit FileSource(OpenedFile file) : m_file(std::move(file)) {}

    u64 size() const noexcept override { return m_file.size; }

    std::expected<usize, io::ReadError> ReadAt(u64 offset, std::span<byte> out) const override {
        if (offset > m_file.size) return std::unexpected(io::ReadError::OutOfRange);
        const auto wanted = static_cast<usize>(std::min<u64>(out.size(), m_file.size - offset));
        usize count = 0;
        while (count < wanted) {
            const auto n =
                ::pread(m_file.fd.get(), out.data() + count, wanted - count, static_cast<off_t>(offset + count));
            if (n < 0 && errno == EINTR) continue;
            // A file that shrank after it was opened cannot keep the size it promised.
            if (n <= 0) return std::unexpected(io::ReadError::SourceFailed);
            count += static_cast<usize>(n);
        }
        return count;
    }

private:
    OpenedFile m_file;
};

} // namespace

io::VfsError ErrorOf(int error) {
    switch (error) {
    case ENOENT:
        return io::VfsError::NotFound;
    case EACCES:
    case EPERM:
    case ELOOP:
    case EXDEV:
    case ENOTDIR:
    case EISDIR:
        return io::VfsError::Denied;
    default:
        return io::VfsError::Io;
    }
}

namespace {
constexpr usize kInitialFdLinkBytes = 256u;
constexpr int kMaxFdLinkAttempts = 4;

[[nodiscard]] bool IsSafeComponent(std::string_view name) noexcept {
    return !name.empty() && name != "." && name != ".." && !name.contains('/') && !name.contains('\0');
}

#if defined(__linux__)
bool ReadFdPath(int fd, std::string& out) {
    const std::string link = "/proc/self/fd/" + std::to_string(fd);
    out.assign(kInitialFdLinkBytes, '\0');
    for (int attempt = 0; attempt < kMaxFdLinkAttempts; ++attempt) {
        const ssize_t n = ::readlink(link.c_str(), out.data(), out.size());
        if (n < 0) return false;
        if (static_cast<usize>(n) < out.size()) {
            out.resize(static_cast<usize>(n));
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
#endif

// Opens a single validated component beneath dirfd, confining traversal to dirfd and refusing symlinks.
int OpenAtRooted(int dirfd, const char* name, int flags, mode_t mode = 0) {
#if defined(__linux__) && defined(SYS_openat2) && defined(RESOLVE_BENEATH)
    open_how how{};
    how.flags = static_cast<decltype(how.flags)>(static_cast<unsigned int>(flags | O_NOFOLLOW));
    how.mode = (flags & O_CREAT) != 0 ? static_cast<decltype(how.mode)>(mode) : 0u;
    how.resolve = static_cast<decltype(how.resolve)>(RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS);
    const long fd = ::syscall(SYS_openat2, dirfd, name, &how, sizeof(how));
    if (fd >= 0 || errno != ENOSYS) return static_cast<int>(fd);
#endif
    const int fallback_fd = (flags & O_CREAT) != 0 ? ::openat(dirfd, name, flags | O_NOFOLLOW, mode)
                                                   : ::openat(dirfd, name, flags | O_NOFOLLOW);
#if defined(__linux__)
    if (fallback_fd >= 0 && !IsWithinRootFd(dirfd, fallback_fd)) {
        ::close(fallback_fd);
        errno = EXDEV;
        return -1;
    }
#endif
    return fallback_fd;
}

// Why name in directory could not be opened as a directory. With O_NOFOLLOW both a link and an
// ordinary file give ENOTDIR or ELOOP: a link is refused, while a file just means that nothing
// lies below it, as in every other mount.
io::VfsError NotADirectory(int directory, const char* name, int error) {
    struct stat status{};
    if (::fstatat(directory, name, &status, AT_SYMLINK_NOFOLLOW) != 0) return ErrorOf(errno);
    return S_ISLNK(status.st_mode) ? ErrorOf(error) : io::VfsError::NotFound;
}
} // namespace

std::expected<directory_handle, io::VfsError> OpenRoot(const std::filesystem::path& path, RootAccess access) {
    int flags = O_RDONLY | O_CLOEXEC | O_DIRECTORY;
    if (access == RootAccess::Write) {
        std::error_code error;
        std::filesystem::create_directories(path, error);
        if (error) return std::unexpected(ErrorOf(error.value()));
        flags |= O_NOFOLLOW;
    }
    directory_handle root(::open(path.c_str(), flags));
    if (root.get() < 0) return std::unexpected(ErrorOf(errno));
    return root;
}

std::expected<directory_handle, io::VfsError> OpenDirectory(const directory_handle& root, std::string_view relative,
                                                            bool create) {
    Descriptor current(::fcntl(root.get(), F_DUPFD_CLOEXEC, 0));
    if (current.get() < 0) return std::unexpected(ErrorOf(errno));
    if (relative.empty()) return current;

    usize start = 0;
    for (;;) {
        const auto slash = relative.find('/', start);
        const auto end = slash == std::string_view::npos ? relative.size() : slash;
        const std::string_view component = relative.substr(start, end - start);
        if (!IsSafeComponent(component)) return std::unexpected(io::VfsError::Denied);
        const std::string name(component);

        Descriptor next(OpenAtRooted(current.get(), name.c_str(), kOpenFlags | O_DIRECTORY));
        if (next.get() < 0 && errno == ENOENT && create) {
            if (::mkdirat(current.get(), name.c_str(), kDirModeOwnerOnly) != 0 && errno != EEXIST)
                return std::unexpected(ErrorOf(errno));
            next = Descriptor(OpenAtRooted(current.get(), name.c_str(), kOpenFlags | O_DIRECTORY));
        }
        if (next.get() < 0 && !create && (errno == ENOTDIR || errno == ELOOP))
            return std::unexpected(NotADirectory(current.get(), name.c_str(), errno));
        if (next.get() < 0) return std::unexpected(ErrorOf(errno));
        current = std::move(next);
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return current;
}

std::expected<void, io::VfsError> ForEachEntry(const directory_handle& parent, const entry_visitor& visit) {
    const int directory = parent.get();
    // A dup would share the directory's read position; opening "." gives an independent one.
    const int listing_fd = ::openat(directory, ".", O_RDONLY | O_CLOEXEC | O_DIRECTORY);
    if (listing_fd < 0) return std::unexpected(ErrorOf(errno));
    DIR* listing = ::fdopendir(listing_fd);
    if (!listing) {
        ::close(listing_fd);
        return std::unexpected(ErrorOf(errno));
    }
    const std::unique_ptr<DIR, int (*)(DIR*)> closer(listing, ::closedir);

    for (;;) {
        // readdir reports both the end and an error with nullptr; only errno tells them apart.
        errno = 0;
        const dirent* entry = ::readdir(listing);
        if (!entry && errno != 0) return std::unexpected(ErrorOf(errno));
        if (!entry) return {};
        const std::string_view name = entry->d_name;
        if (name == "." || name == "..") continue;
        struct stat status{};
        if (::fstatat(directory, entry->d_name, &status, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno == ENOENT) continue;
            return std::unexpected(ErrorOf(errno));
        }
        if (auto result = visit(name, Describe(status)); !result) return result;
    }
}

namespace {
std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenRegularFromFd(int raw_fd) {
    Descriptor file(raw_fd);
    if (file.get() < 0) return std::unexpected(ErrorOf(errno));
    struct stat status{};
    if (::fstat(file.get(), &status) != 0) return std::unexpected(ErrorOf(errno));
    if (!S_ISREG(status.st_mode) || status.st_size < 0) return std::unexpected(io::VfsError::Denied);
    return std::make_unique<FileSource>(OpenedFile{std::move(file), static_cast<u64>(status.st_size)});
}

std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenAt(int directory, std::string_view name) {
    return OpenRegularFromFd(::openat(directory, std::string(name).c_str(), kOpenFlags | O_NONBLOCK));
}
} // namespace

std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenFile(const directory_handle& parent,
                                                                      std::string_view name) {
    if (!IsSafeComponent(name)) return std::unexpected(io::VfsError::Denied);
    return OpenRegularFromFd(OpenAtRooted(parent.get(), std::string(name).c_str(), kOpenFlags | O_NONBLOCK));
}

namespace {
std::expected<Descriptor, i32> CreateEntry(int directory, const std::string& name) {
    Descriptor fd(OpenAtRooted(directory, name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW,
                               kFileModeOwnerOnly));
    if (fd.get() < 0) return std::unexpected(static_cast<i32>(errno));
    return fd;
}

std::expected<void, i32> WriteFd(int fd, std::span<const byte> bytes) {
    while (!bytes.empty()) {
        const auto n = ::write(fd, bytes.data(), bytes.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return std::unexpected(static_cast<i32>(errno));
        if (n == 0) return std::unexpected(static_cast<i32>(EIO));
        bytes = bytes.subspan(static_cast<usize>(n));
    }
    return {};
}

std::expected<void, i32> FlushFd(int fd) {
    if (::fsync(fd) != 0) return std::unexpected(static_cast<i32>(errno));
    return {};
}

std::expected<void, i32> CloseFd(int fd) {
    if (::close(fd) != 0) return std::unexpected(static_cast<i32>(errno));
    return {};
}

std::expected<void, i32> RenameEntry(int directory, std::string_view from, std::string_view to) {
    if (::renameat(directory, std::string(from).c_str(), directory, std::string(to).c_str()) != 0)
        return std::unexpected(static_cast<i32>(errno));
    return {};
}
} // namespace

std::expected<EntryStatus, io::VfsError> StatEntry(const directory_handle& parent, std::string_view name) {
    if (!IsSafeComponent(name)) return std::unexpected(io::VfsError::Denied);
    struct stat status{};
    if (::fstatat(parent.get(), std::string(name).c_str(), &status, AT_SYMLINK_NOFOLLOW) != 0)
        return std::unexpected(ErrorOf(errno));
    return Describe(status);
}

namespace {
std::expected<void, i32> ReplaceAt(int directory, std::string_view name, std::string_view temporary,
                                   std::span<const byte> bytes) {
    struct Cleanup {
        int directory;
        const std::string& name;
        bool active = true;
        ~Cleanup() {
            if (active) static_cast<void>(::unlinkat(directory, name.c_str(), 0));
        }
    };
    const std::string temp(temporary);
    auto file = CreateEntry(directory, temp);
    if (!file) return std::unexpected(file.error());
    Cleanup guard{directory, temp};
    if (auto written = WriteFd(file->get(), bytes); !written) return std::unexpected(written.error());
    if (auto flushed = FlushFd(file->get()); !flushed) return std::unexpected(flushed.error());
    const int fd = file->Release();
    if (auto closed = CloseFd(fd); !closed) return std::unexpected(closed.error());
    if (auto renamed = RenameEntry(directory, temporary, name); !renamed) return std::unexpected(renamed.error());
    guard.active = false;
    return {};
}

} // namespace

std::expected<void, io::VfsError> ReplaceFileContents(const directory_handle& directory, std::string_view name,
                                                      std::string_view temporary, std::span<const byte> bytes) {
    if (!IsSafeComponent(name) || !IsSafeComponent(temporary)) return std::unexpected(io::VfsError::Denied);
    return ReplaceAt(directory.get(), name, temporary, bytes).transform_error(ErrorOf);
}

std::expected<void, io::VfsError> FlushDirectory(const directory_handle& directory) {
    return FlushFd(directory.get()).transform_error(ErrorOf);
}

std::expected<void, io::VfsError> RemoveEntry(const directory_handle& directory, std::string_view name) {
    if (!IsSafeComponent(name)) return std::unexpected(io::VfsError::Denied);
    if (::unlinkat(directory.get(), std::string(name).c_str(), 0) != 0) return std::unexpected(ErrorOf(errno));
    return {};
}

std::string TemporaryName(std::string_view name, core::u64 instance, core::u64 sequence) {
    // The ':' keeps temporary names out of the virtual namespace: normalize_path rejects them.
    return std::string(name) + ":tmp:" + std::to_string(static_cast<core::u64>(::getpid())) + ":" +
           std::to_string(instance) + ":" + std::to_string(sequence);
}

} // namespace platform::backend

namespace platform {
std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenFileSource(const std::filesystem::path& path) {
    return backend::OpenAt(AT_FDCWD, path.native());
}

namespace fs = std::filesystem;
namespace {
[[noreturn]] void Fail(const fs::path& path, core::i32 error) {
    throw std::system_error(error, std::generic_category(), path.string());
}
} // namespace

void ReplaceFile(const fs::path& path, std::string_view bytes) {
    const fs::path parent = path.parent_path();
    if (!parent.empty()) fs::create_directories(parent);
    const fs::path parent_or_dot = parent.empty() ? fs::path(".") : parent;
    backend::Descriptor directory(::open(parent_or_dot.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY));
    if (directory.get() < 0) Fail(path, errno);

    const std::string name = path.filename().string();
    const auto instance = static_cast<core::u64>(reinterpret_cast<core::uptr>(&path));
    const auto payload = std::as_bytes(std::span(bytes));
    for (core::u32 attempt = 0; attempt < backend::kMaxTempFileAttempts; ++attempt) {
        const auto temporary = backend::TemporaryName(name, instance, attempt);
        auto replaced = backend::ReplaceAt(directory.get(), name, temporary, payload);
        if (replaced) {
            if (auto flushed = backend::FlushFd(directory.get()); !flushed) Fail(path, flushed.error());
            return;
        }
        if (replaced.error() != EEXIST) Fail(path, replaced.error());
    }
    Fail(path, EEXIST);
}

} // namespace platform
