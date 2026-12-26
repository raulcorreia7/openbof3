#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/vfs/name_table.hpp>
#include <engine/core/zip/zip_mount.hpp>

namespace io::zip {

enum class CompressionMethod : core::u16 {
    Stored = 0u,
    Deflate = 8u,
    Zstd = 93u,
};

struct Entry {
    core::u64 offset{};
    core::u64 compressed_size{};
    core::u64 size{};
    core::u32 crc{};
    CompressionMethod method = CompressionMethod::Stored;
};

struct Directory {
    io::NameTable names;
    std::vector<Entry> entries;
};

[[nodiscard]] std::expected<Directory, io::VfsError> ReadDirectory(const io::ByteSource& source,
                                                                   const ZipLimits& limits);

} // namespace io::zip
