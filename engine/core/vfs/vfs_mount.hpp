#pragma once

#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/vfs_entry.hpp>
#include <engine/core/vfs/vfs_error.hpp>

#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace io {

// One read-only provider in the mount table. Paths given to a mount are already canonical
// (normalize_path or normalize_directory output, "" for the root). Errors other than not_found
// stop resolution: they are never treated as an absent file.
class Mount {
public:
    Mount() = default;
    Mount(const Mount&) = delete;
    Mount& operator=(const Mount&) = delete;
    virtual ~Mount() = default;

    // A file, or a directory that holds at least one file.
    [[nodiscard]] virtual std::expected<EntryInfo, VfsError> Stat(std::string_view path) const = 0;
    // Files only. The source may borrow from the mount; the mount must outlive it.
    [[nodiscard]] virtual std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view path) const = 0;
    // Immediate children of a directory, sorted by name.
    [[nodiscard]] virtual std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const = 0;

    // Canonical paths of all descendant files, sorted by full path.
    [[nodiscard]] std::expected<std::vector<std::string>, VfsError> ListFiles(std::string_view directory = {}) const;
};

// Mutable mount supporting atomic replace and delete (e.g. WritableDirectory or in-memory test mounts).
class WritableMount : public Mount {
public:
    [[nodiscard]] virtual std::expected<void, VfsError> Replace(std::string_view path,
                                                                std::span<const std::byte> bytes) const = 0;
    [[nodiscard]] virtual std::expected<void, VfsError> Remove(std::string_view path) const = 0;
};

struct NamedBytes {
    std::string path;
    std::vector<std::byte> bytes;
};

// Files held in memory. Fails with invalid_path for a bad name and ambiguous for two names with one
// canonical form, or a name that is both a file and a directory.
[[nodiscard]] std::expected<std::shared_ptr<const Mount>, VfsError> MakeMemoryMount(std::vector<NamedBytes> files);

struct NamedRange {
    std::string path;
    core::u64 offset = 0;
    core::u64 size = 0;
};

// Files that are ranges of one borrowed source, such as entries of an archive already in memory.
// The same name rules as make_memory_mount; a range outside the source fails with corrupt.
[[nodiscard]] std::expected<std::shared_ptr<const Mount>, VfsError> MakeSliceMount(const ByteSource& backing,
                                                                                   std::vector<NamedRange> files);

} // namespace io
