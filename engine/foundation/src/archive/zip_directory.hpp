#pragma once

#include <foundation/archive/zip_mount.hpp>
#include <foundation/base/scalars.hpp>
#include <foundation/io/name_table.hpp>

namespace foundation::archive::zip {

struct entry {
    scalars::u64 offset{};
    scalars::u64 compressed_size{};
    scalars::u64 size{};
    scalars::u32 crc{};
    bool deflated{};
};

struct directory {
    io::name_table names;
    std::vector<entry> entries;
};

[[nodiscard]] std::expected<directory, io::vfs_error> read_directory(const io::byte_source& source,
                                                                     const zip_limits& limits);

} // namespace foundation::archive::zip
