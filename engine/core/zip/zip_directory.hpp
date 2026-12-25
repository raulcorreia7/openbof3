#pragma once

#include <engine/core/io/name_table.hpp>
#include <engine/core/io/zip_mount.hpp>
#include <engine/core/scalars.hpp>

namespace io::zip {

struct Entry {
    core::u64 offset{};
    core::u64 compressed_size{};
    core::u64 size{};
    core::u32 crc{};
    bool deflated{};
};

struct Directory {
    io::NameTable names;
    std::vector<Entry> entries;
};

[[nodiscard]] std::expected<Directory, io::VfsError> ReadDirectory(const io::ByteSource& source,
                                                                   const ZipLimits& limits);

} // namespace io::zip
