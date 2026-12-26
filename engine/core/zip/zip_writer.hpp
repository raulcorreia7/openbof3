#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs_error.hpp>

#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace io {

enum class ZipCompression : core::u16 {
    Stored = 0u,
    Deflate = 8u,
    Zstd = 93u,
};

struct ZipWriteEntry {
    std::string_view path;
    core::ByteSpan data;
    ZipCompression compression = ZipCompression::Deflate;
};

// Serializes a deterministic ZIP archive into memory using minizip-ng
// (UTF-8 filenames, fixed 1980-01-01 DOS timestamp, UNIX 0644 permissions).
[[nodiscard]] std::expected<std::vector<std::byte>, VfsError> WriteZipBytes(std::span<const ZipWriteEntry> entries);

} // namespace io
