#pragma once

#include <engine/base/archive/zip_mount.hpp>
#include <engine/base/io/name_table.hpp>
#include <engine/base/scalars.hpp>

namespace io::zip {

struct entry {
    core::u64 offset{};
    core::u64 compressed_size{};
    core::u64 size{};
    core::u32 crc{};
    bool deflated{};
};

struct directory {
    io::name_table names;
    std::vector<entry> entries;
};

[[nodiscard]] std::expected<directory, io::vfs_error> read_directory(const io::byte_source& source,
                                                                     const zip_limits& limits);

} // namespace io::zip
