#include <foundation/host/writable_directory.hpp>
#include <foundation/io/path.hpp>

#include "posix.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <string>
#include <sys/stat.h>

namespace foundation::host {
namespace {
using io::vfs_error;
using posix::descriptor;
using posix::error_of;

struct split_path {
    std::string_view parent;
    std::string_view name;
};

split_path split(std::string_view canonical) {
    const auto slash = canonical.rfind('/');
    if (slash == std::string_view::npos) return {"", canonical};
    return {canonical.substr(0, slash), canonical.substr(slash + 1)};
}

// The ':' keeps temporary names out of the virtual namespace: normalize_path rejects them.
std::string temporary_name(std::string_view name) {
    static std::atomic<std::uint64_t> counter{0};
    return std::string(name) + ":tmp:" + std::to_string(::getpid()) + ":" + std::to_string(counter++);
}

std::expected<void, vfs_error> write_all(int fd, std::span<const std::byte> bytes) {
    while (!bytes.empty()) {
        const auto n = ::write(fd, bytes.data(), bytes.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return std::unexpected(n < 0 ? error_of(errno) : vfs_error::io);
        bytes = bytes.subspan(static_cast<std::size_t>(n));
    }
    return {};
}

} // namespace

std::expected<std::shared_ptr<writable_directory>, vfs_error>
writable_directory::open_root(const std::filesystem::path& root, writable_limits limits) {
    std::error_code error;
    std::filesystem::create_directories(root, error);
    if (error) return std::unexpected(error_of(error.value()));
    const int fd = ::open(root.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY);
    if (fd < 0) return std::unexpected(error_of(errno));
    return std::make_shared<writable_directory>(fd, limits, key{});
}

writable_directory::writable_directory(int root, writable_limits limits, key) noexcept : root_(root), limits_(limits) {}

writable_directory::~writable_directory() {
    ::close(root_);
}

std::expected<io::entry_info, vfs_error> writable_directory::stat(std::string_view path) const {
    const auto [parent_path, name] = split(path);
    const auto parent = posix::open_directory(root_, parent_path);
    if (!parent) return std::unexpected(parent.error());
    struct stat status{};
    if (::fstatat(parent->get(), std::string(name).c_str(), &status, AT_SYMLINK_NOFOLLOW) != 0)
        return std::unexpected(error_of(errno));
    if (S_ISDIR(status.st_mode)) return io::entry_info{0, true};
    if (S_ISREG(status.st_mode)) return io::entry_info{static_cast<std::uint64_t>(status.st_size), false};
    return std::unexpected(vfs_error::denied);
}

std::expected<std::unique_ptr<io::byte_source>, vfs_error> writable_directory::open(std::string_view path) const {
    const auto [parent_path, name] = split(path);
    const auto parent = posix::open_directory(root_, parent_path);
    if (!parent) return std::unexpected(parent.error());
    auto file = posix::open_file(parent->get(), name);
    if (!file) return std::unexpected(file.error());
    if (file->size > limits_.max_file_size) return std::unexpected(vfs_error::too_large);
    return posix::make_file_source(std::move(*file));
}

std::expected<std::vector<io::dir_entry>, vfs_error> writable_directory::list(std::string_view directory) const {
    auto opened = posix::open_directory(root_, directory);
    if (!opened) return std::unexpected(opened.error());
    std::vector<io::dir_entry> entries;
    const auto walked = posix::for_each_entry(opened->get(), [&](std::string_view name, const struct stat& status) {
        const bool kept = io::normalize_path(name) == name && (S_ISREG(status.st_mode) || S_ISDIR(status.st_mode));
        if (kept) entries.push_back({std::string(name), S_ISDIR(status.st_mode)});
        return std::expected<void, vfs_error>{};
    });
    if (!walked) return std::unexpected(walked.error());
    std::ranges::sort(entries);
    return entries;
}

std::expected<void, vfs_error> writable_directory::replace(std::string_view path,
                                                           std::span<const std::byte> bytes) const {
    const auto canonical = io::normalize_path(path);
    if (!canonical) return std::unexpected(vfs_error::invalid_path);
    if (bytes.size() > limits_.max_file_size) return std::unexpected(vfs_error::too_large);
    const auto [parent_path, name] = split(*canonical);
    const auto parent = posix::open_directory(root_, parent_path, true);
    if (!parent) return std::unexpected(parent.error());

    const auto temporary = temporary_name(name);
    descriptor file(
        ::openat(parent->get(), temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (file.get() < 0) return std::unexpected(error_of(errno));
    auto result = write_all(file.get(), bytes);
    if (result && ::fsync(file.get()) != 0) result = std::unexpected(error_of(errno));
    if (::close(file.release()) != 0 && result) result = std::unexpected(error_of(errno));
    if (result && ::renameat(parent->get(), temporary.c_str(), parent->get(), std::string(name).c_str()) != 0)
        result = std::unexpected(error_of(errno));
    if (!result) {
        ::unlinkat(parent->get(), temporary.c_str(), 0);
        return result;
    }
    if (::fsync(parent->get()) != 0) return std::unexpected(vfs_error::unsynced);
    return {};
}

std::expected<void, vfs_error> writable_directory::remove(std::string_view path) const {
    const auto canonical = io::normalize_path(path);
    if (!canonical) return std::unexpected(vfs_error::invalid_path);
    const auto [parent_path, name] = split(*canonical);
    const auto parent = posix::open_directory(root_, parent_path);
    if (!parent) return std::unexpected(parent.error());
    if (::unlinkat(parent->get(), std::string(name).c_str(), 0) != 0) return std::unexpected(error_of(errno));
    if (::fsync(parent->get()) != 0) return std::unexpected(vfs_error::unsynced);
    return {};
}

} // namespace foundation::host
