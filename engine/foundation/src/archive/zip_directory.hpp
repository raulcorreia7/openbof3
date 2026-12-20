#pragma once

#include <foundation/archive/zip_mount.hpp>
#include <foundation/io/name_table.hpp>

namespace foundation::archive::zip {

struct entry {
    std::uint64_t offset{};
    std::uint64_t compressed_size{};
    std::uint64_t size{};
    std::uint32_t crc{};
    bool deflated{};
};

struct directory {
    io::name_table names;
    std::vector<entry> entries;
};

[[nodiscard]] std::expected<directory, io::vfs_error> read_directory(const io::byte_source& source,
                                                                     const zip_limits& limits);

} // namespace foundation::archive::zip
