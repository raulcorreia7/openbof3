#pragma once

#include <foundation/io/source.hpp>
#include <foundation/io/vfs/entry.hpp>
#include <foundation/io/vfs/error.hpp>

#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace foundation::io {

// One read-only provider in the mount table. Paths given to a mount are already canonical
// (normalize_path or normalize_directory output, "" for the root). Errors other than not_found
// stop resolution: they are never treated as an absent file.
class mount {
public:
    mount() = default;
    mount(const mount&) = delete;
    mount& operator=(const mount&) = delete;
    virtual ~mount() = default;

    // A file, or a directory that holds at least one file.
    [[nodiscard]] virtual std::expected<entry_info, vfs_error> stat(std::string_view path) const = 0;
    // Files only. The source may borrow from the mount; the mount must outlive it.
    [[nodiscard]] virtual std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view path) const = 0;
    // Immediate children of a directory, sorted by name.
    [[nodiscard]] virtual std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view directory) const = 0;

    // Canonical paths of all descendant files, sorted by full path.
    [[nodiscard]] std::expected<std::vector<std::string>, vfs_error> list_files(std::string_view directory = {}) const;
};

struct named_bytes {
    std::string path;
    std::vector<std::byte> bytes;
};

// Files held in memory. Fails with invalid_path for a bad name and ambiguous for two names with one
// canonical form, or a name that is both a file and a directory.
[[nodiscard]] std::expected<std::shared_ptr<const mount>, vfs_error> make_memory_mount(std::vector<named_bytes> files);

struct named_range {
    std::string path;
    scalars::u64 offset = 0;
    scalars::u64 size = 0;
};

// Files that are ranges of one borrowed source, such as entries of an archive already in memory.
// The same name rules as make_memory_mount; a range outside the source fails with corrupt.
[[nodiscard]] std::expected<std::shared_ptr<const mount>, vfs_error> make_slice_mount(const byte_source& backing,
                                                                                      std::vector<named_range> files);

} // namespace foundation::io
