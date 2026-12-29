#pragma once

#include <engine/core/fn_view.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <filesystem>
#include <memory>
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
[[nodiscard]] int OpenAtRooted(int dirfd, const char* name, int flags, unsigned int mode = 0);
#endif

enum class RootAccess : core::u8 { Read, Write };

struct EntryStatus {
    core::u64 size = 0;
    bool directory = false;
    bool regular = false;
    bool reparse = false;
};

struct PathParts {
    core::StrView parent;
    core::StrView name;
};

[[nodiscard]] constexpr PathParts Split(core::StrView path) noexcept {
    const auto slash = path.rfind('/');
    if (slash == core::StrView::npos) return {{}, path};
    return {path.substr(0, slash), path.substr(slash + 1)};
}

using entry_visitor = core::FnView<core::Expected<void, io::VfsError>(core::StrView, const EntryStatus&)>;

[[nodiscard]] core::Expected<directory_handle, io::VfsError> OpenRoot(const std::filesystem::path&, RootAccess);

// Relative to a pinned directory. Each component refuses links. An empty path reopens the root.
[[nodiscard]] core::Expected<directory_handle, io::VfsError> OpenDirectory(const directory_handle& root,
                                                                           core::StrView relative, bool create = false);
[[nodiscard]] core::Expected<void, io::VfsError> ForEachEntry(const directory_handle&, const entry_visitor&);
[[nodiscard]] core::Expected<EntryStatus, io::VfsError> StatEntry(const directory_handle&, core::StrView name);
[[nodiscard]] core::Expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenFile(const directory_handle&,
                                                                                     core::StrView name);
[[nodiscard]] core::Expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenRelative(const directory_handle&,
                                                                                         core::StrView path);

[[nodiscard]] core::Str TemporaryName(core::StrView name, core::u64 instance, core::u64 sequence);
[[nodiscard]] core::Expected<void, io::VfsError> ReplaceFileContents(const directory_handle&, core::StrView name,
                                                                     core::StrView temporary, core::ByteSpan bytes);
[[nodiscard]] core::Expected<void, io::VfsError> RemoveEntry(const directory_handle&, core::StrView name);
[[nodiscard]] core::Expected<void, io::VfsError> FlushDirectory(const directory_handle&);

} // namespace platform::backend
