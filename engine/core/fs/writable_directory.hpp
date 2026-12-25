#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace platform {

struct WritableLimits {
    static constexpr core::u64 kDefaultMaxFileSize = core::u64{64} * core::kBytesPerMiB;

    core::u64 max_file_size = kDefaultMaxFileSize;
};

// A live, writable mount for user data such as saves. Files are stored under their canonical
// names, so "Slot1.SAV" and "slot1.sav" are one file. Names on disk that are not canonical are not
// listed. Symbolic links inside the directory are refused with denied. Unlike other mounts it is
// not a snapshot: a vfs holding it sees each write at once.
class WritableDirectory final : public io::WritableMount {
    struct State;

public:
    // Creates missing parents. The final root component must be a directory, never a link.
    [[nodiscard]] static std::expected<std::shared_ptr<WritableDirectory>, io::VfsError>
    OpenRoot(const std::filesystem::path& root, WritableLimits limits = {});

    WritableDirectory(const WritableDirectory&) = delete;
    WritableDirectory& operator=(const WritableDirectory&) = delete;
    WritableDirectory(WritableDirectory&&) = delete;
    WritableDirectory& operator=(WritableDirectory&&) = delete;
    ~WritableDirectory() override;

    [[nodiscard]] std::expected<io::EntryInfo, io::VfsError> Stat(std::string_view path) const override;
    [[nodiscard]] std::expected<std::unique_ptr<io::ByteSource>, io::VfsError>
    Open(std::string_view path) const override;
    [[nodiscard]] std::expected<std::vector<io::DirEntry>, io::VfsError>
    List(std::string_view directory) const override;

    // Flushes a temporary file before publishing it. Existing regular files remain readable through
    // old handles. A final symlink is discarded without writing through it. POSIX reports unsynced
    // if directory fsync fails after commit. Windows uses a write-through rename when available.
    [[nodiscard]] std::expected<void, io::VfsError> Replace(std::string_view path,
                                                            std::span<const std::byte> bytes) const override;
    // unsynced means the file is gone but the directory flush failed; any other error means it stays.
    [[nodiscard]] std::expected<void, io::VfsError> Remove(std::string_view path) const override;

private:
    explicit WritableDirectory(std::unique_ptr<State> root, WritableLimits limits) noexcept;
    std::unique_ptr<State> m_state;
    WritableLimits m_limits;
};

} // namespace platform
