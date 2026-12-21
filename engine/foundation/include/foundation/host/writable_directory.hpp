#pragma once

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
    std::uint64_t max_file_size = 64 * 1024 * 1024;
};

// A live, writable mount for user data such as saves. Files are stored under their canonical
// names, so "Slot1.SAV" and "slot1.sav" are one file. Names on disk that are not canonical are not
// listed. Symbolic links inside the directory are refused with denied. Unlike other mounts it is
// not a snapshot: a vfs holding it sees each write at once.
class writable_directory final : public io::mount {
    struct key {
        explicit key() = default;
    };

public:
    // Creates root and its parents if needed. The caller trusts root itself.
    [[nodiscard]] static std::expected<std::shared_ptr<writable_directory>, io::vfs_error>
    open_root(const std::filesystem::path& root, writable_limits limits = {});

    writable_directory(int root, writable_limits limits, key) noexcept;
    ~writable_directory() override;

    [[nodiscard]] std::expected<io::entry_info, io::vfs_error> stat(std::string_view path) const override;
    [[nodiscard]] std::expected<std::unique_ptr<io::byte_source>, io::vfs_error>
    open(std::string_view path) const override;
    [[nodiscard]] std::expected<std::vector<io::dir_entry>, io::vfs_error>
    list(std::string_view directory) const override;

    // Writes a private temporary file beside the target, flushes it, renames it over the target and
    // flushes the directory. Readers see the old file or the new one, never a partial write. Missing
    // parent directories are created. path is any valid path. unsynced means the new file is in
    // place but the directory flush failed; any other error means the old file is unchanged.
    [[nodiscard]] std::expected<void, io::vfs_error> replace(std::string_view path,
                                                             std::span<const std::byte> bytes) const;
    // unsynced means the file is gone but the directory flush failed; any other error means it stays.
    [[nodiscard]] std::expected<void, io::vfs_error> remove(std::string_view path) const;

private:
    int root_;
    writable_limits limits_;
};

} // namespace foundation::host
