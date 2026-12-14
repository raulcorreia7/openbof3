#pragma once

#include <foundation/io/vfs.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>

namespace foundation::host {

struct zip_limits {
    std::size_t max_entries = 65536;
    std::uint64_t max_file_size = 64 * 1024 * 1024;   // uncompressed, per entry
    std::uint64_t max_total_size = 1024 * 1024 * 1024; // uncompressed, whole archive
    std::uint64_t max_ratio = 1000;                    // uncompressed / compressed, per entry
};

// Read-only mount of a zip (or PK4) archive. The central directory is read and checked once:
// a malformed archive is corrupt, an entry past a limit is too_large, an encrypted entry is denied,
// and names follow the same rules as the other mounts (invalid_path, ambiguous). open() inflates
// the whole entry into memory and verifies its length and CRC, so a damaged entry is corrupt.
[[nodiscard]] std::expected<std::shared_ptr<const io::mount>, io::vfs_error>
make_zip_mount(const std::filesystem::path& archive, zip_limits limits = {});

}
