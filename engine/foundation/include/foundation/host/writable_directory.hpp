#pragma once

#include <foundation/base/scalars.hpp>
#include <foundation/io/vfs.hpp>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace foundation::host {

struct writable_limits {
    scalars::u64 max_file_size = 64 * 1024 * 1024;
};

// A live, writable mount for user data such as saves. Files are stored under their canonical
// names, so "Slot1.SAV" and "slot1.sav" are one file. Names on disk that are not canonical are not
// listed. Symbolic links inside the directory are refused with denied. Unlike other mounts it is
// not a snapshot: a vfs holding it sees each write at once.
class writable_directory final : public io::mount {
    struct state;

public:
    // Creates missing parents. The final root component must be a directory, never a link.
    [[nodiscard]] static std::expected<std::shared_ptr<writable_directory>, io::vfs_error>
    open_root(const std::filesystem::path& root, writable_limits limits = {});

    writable_directory(const writable_directory&) = delete;
    writable_directory& operator=(const writable_directory&) = delete;
    writable_directory(writable_directory&&) = delete;
    writable_directory& operator=(writable_directory&&) = delete;
    ~writable_directory() override;

    [[nodiscard]] std::expected<io::entry_info, io::vfs_error> stat(std::string_view path) const override;
    [[nodiscard]] std::expected<std::unique_ptr<io::byte_source>, io::vfs_error>
    open(std::string_view path) const override;
    [[nodiscard]] std::expected<std::vector<io::dir_entry>, io::vfs_error>
    list(std::string_view directory) const override;

    // Flushes a temporary file before publishing it. Existing regular files remain readable through
    // old handles. A final symlink is discarded without writing through it. POSIX reports unsynced
    // if directory fsync fails after commit. Windows uses a write-through rename when available.
    [[nodiscard]] std::expected<void, io::vfs_error> replace(std::string_view path,
                                                             std::span<const std::byte> bytes) const;
    // unsynced means the file is gone but the directory flush failed; any other error means it stays.
    [[nodiscard]] std::expected<void, io::vfs_error> remove(std::string_view path) const;

private:
    explicit writable_directory(std::unique_ptr<state> root, writable_limits limits) noexcept;
    std::unique_ptr<state> state_;
    writable_limits limits_;
};

} // namespace foundation::host
