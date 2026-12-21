#pragma once

#include <foundation/base/types.hpp>
#include <foundation/io/vfs.hpp>

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#if !defined(_WIN32)
  #include <unistd.h>
#endif

namespace foundation::host::backend {
#if defined(_WIN32)
// Each node pins the directory and its ancestors against rename while a lookup runs.
struct directory_node;
using directory_handle = std::shared_ptr<const directory_node>;
#else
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

using directory_handle = descriptor;
#endif

enum class root_access : types::u8 { read, write };

struct entry_status {
    types::u64 size = 0;
    bool directory = false;
    bool regular = false;
    bool reparse = false;
};

struct path_parts {
    std::string_view parent;
    std::string_view name;
};

[[nodiscard]] constexpr path_parts split(std::string_view path) noexcept {
    const auto slash = path.rfind('/');
    if (slash == std::string_view::npos) return {{}, path};
    return {path.substr(0, slash), path.substr(slash + 1)};
}

using entry_visitor = std::function<std::expected<void, io::vfs_error>(std::string_view, const entry_status&)>;

[[nodiscard]] std::expected<directory_handle, io::vfs_error> open_root(const std::filesystem::path&, root_access);

// Relative to a pinned directory. Each component refuses links. An empty path reopens the root.
[[nodiscard]] std::expected<directory_handle, io::vfs_error>
open_directory(const directory_handle& root, std::string_view relative, bool create = false);
[[nodiscard]] std::expected<void, io::vfs_error> for_each_entry(const directory_handle&, const entry_visitor&);
[[nodiscard]] std::expected<entry_status, io::vfs_error> stat_entry(const directory_handle&, std::string_view name);
[[nodiscard]] std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> open_file(const directory_handle&,
                                                                                       std::string_view name);
[[nodiscard]] std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> open_relative(const directory_handle&,
                                                                                           std::string_view path);

[[nodiscard]] std::string temporary_name(std::string_view name, types::u64 instance, types::u64 sequence);
[[nodiscard]] std::expected<void, io::vfs_error> replace_file_contents(const directory_handle&, std::string_view name,
                                                                       std::string_view temporary,
                                                                       std::span<const types::byte> bytes);
[[nodiscard]] std::expected<void, io::vfs_error> remove_entry(const directory_handle&, std::string_view name);
[[nodiscard]] std::expected<void, io::vfs_error> flush_directory(const directory_handle&);

} // namespace foundation::host::backend
