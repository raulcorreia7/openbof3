#pragma once

#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace platform::backend {
#if defined(_WIN32)
// Each node pins the directory and its ancestors against rename while a lookup runs.
struct directory_node;
using directory_handle = std::shared_ptr<const directory_node>;
#else
// Destructor defined in posix.cpp so backend.hpp avoids pulling in <unistd.h>.
class Descriptor {
public:
    explicit Descriptor(int fd = -1) noexcept : m_fd(fd) {}
    Descriptor(Descriptor&& other) noexcept : m_fd(std::exchange(other.m_fd, -1)) {}
    Descriptor& operator=(Descriptor&& other) noexcept {
        if (this != &other) std::swap(m_fd, other.m_fd);
        return *this;
    }
    ~Descriptor() noexcept;
    [[nodiscard]] int get() const noexcept { return m_fd; }
    [[nodiscard]] int Release() noexcept { return std::exchange(m_fd, -1); }

private:
    int m_fd;
};

using directory_handle = Descriptor;
#endif

enum class RootAccess : core::u8 { Read, Write };

struct EntryStatus {
    core::u64 size = 0;
    bool directory = false;
    bool regular = false;
    bool reparse = false;
};

struct PathParts {
    std::string_view parent;
    std::string_view name;
};

[[nodiscard]] constexpr PathParts Split(std::string_view path) noexcept {
    const auto slash = path.rfind('/');
    if (slash == std::string_view::npos) return {{}, path};
    return {path.substr(0, slash), path.substr(slash + 1)};
}

using entry_visitor = std::function<std::expected<void, io::VfsError>(std::string_view, const EntryStatus&)>;

[[nodiscard]] std::expected<directory_handle, io::VfsError> OpenRoot(const std::filesystem::path&, RootAccess);

// Relative to a pinned directory. Each component refuses links. An empty path reopens the root.
[[nodiscard]] std::expected<directory_handle, io::VfsError>
OpenDirectory(const directory_handle& root, std::string_view relative, bool create = false);
[[nodiscard]] std::expected<void, io::VfsError> ForEachEntry(const directory_handle&, const entry_visitor&);
[[nodiscard]] std::expected<EntryStatus, io::VfsError> StatEntry(const directory_handle&, std::string_view name);
[[nodiscard]] std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenFile(const directory_handle&,
                                                                                    std::string_view name);
[[nodiscard]] std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenRelative(const directory_handle&,
                                                                                        std::string_view path);

[[nodiscard]] std::string TemporaryName(std::string_view name, core::u64 instance, core::u64 sequence);
[[nodiscard]] std::expected<void, io::VfsError> ReplaceFileContents(const directory_handle&, std::string_view name,
                                                                    std::string_view temporary,
                                                                    std::span<const core::byte> bytes);
[[nodiscard]] std::expected<void, io::VfsError> RemoveEntry(const directory_handle&, std::string_view name);
[[nodiscard]] std::expected<void, io::VfsError> FlushDirectory(const directory_handle&);

} // namespace platform::backend
