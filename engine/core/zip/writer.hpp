#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/error.hpp>

#include <vector>

namespace io {

enum class ZipCompression : core::u16 {
    Stored = 0u,
    Deflate = 8u,
    Zstd = 93u,
};

struct ZipWriteEntry {
    core::StrView path;
    core::ByteSpan data;
    ZipCompression compression = ZipCompression::Deflate;
};

// Serializes a deterministic ZIP archive into memory using minizip-ng
// (UTF-8 filenames, fixed 1980-01-01 DOS timestamp, UNIX 0644 permissions).
[[nodiscard]] core::Expected<std::vector<core::byte>, VfsError> WriteZipBytes(core::Span<ZipWriteEntry> entries);

} // namespace io
