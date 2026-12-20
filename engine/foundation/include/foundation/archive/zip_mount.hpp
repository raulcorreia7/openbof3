#pragma once

#include <foundation/io/vfs.hpp>

namespace foundation::archive {

// Budgets apply before allocating the directory or opening an entry. Callers
// importing larger packs can set their own policy independently of the format.
struct zip_limits {
    std::size_t max_entries = 65536;
    std::uint64_t max_file_size = 64 * 1024 * 1024;
    std::uint64_t max_total_size = 1024 * 1024 * 1024;
    std::uint64_t max_ratio = 1000;
    std::size_t max_directory_bytes = 64 * 1024 * 1024;
};

// Single-volume ZIP or ZIP64, stored or deflated. Unix symlink entries are
// omitted from the virtual directory. The mount owns its source
// and directory. Parallel opens require a source supporting concurrent read_at.
// Each opened entry owns its decoded bytes, checked against size and CRC.
[[nodiscard]] std::expected<std::shared_ptr<const io::mount>, io::vfs_error>
make_zip_mount(std::shared_ptr<const io::byte_source> source, zip_limits limits = {});

} // namespace foundation::archive
