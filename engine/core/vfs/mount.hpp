#pragma once

#include <engine/core/fn_view.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/entry.hpp>
#include <engine/core/vfs/error.hpp>

#include <memory>
#include <vector>

namespace io {

class ByteSource;

// One read-only provider in the mount table. Paths given to a mount are already canonical
// (normalize_path or normalize_directory output, "" for the root). Errors other than not_found
// stop resolution: they are never treated as an absent file.
class Mount {
public:
    using FileVisitor = core::FnView<core::Expected<void, VfsError>(const ByteSource&)>;

    Mount() = default;
    Mount(const Mount&) = delete;
    Mount& operator=(const Mount&) = delete;
    virtual ~Mount() = default;

    // A file, or a directory that holds at least one file.
    [[nodiscard]] virtual core::Expected<EntryInfo, VfsError> Stat(core::StrView path) const = 0;
    // Files only. The source may borrow from the mount; the mount must outlive it.
    [[nodiscard]] virtual core::Expected<std::unique_ptr<ByteSource>, VfsError> Open(core::StrView path) const = 0;
    // Synchronous access with the same errors as Open. The source expires when the visitor returns.
    [[nodiscard]] virtual core::Expected<void, VfsError> WithFile(core::StrView path, FileVisitor visit) const;
    // Immediate children of a directory, sorted by name.
    [[nodiscard]] virtual core::Expected<std::vector<DirEntry>, VfsError> List(core::StrView directory) const = 0;

    // Canonical paths of all descendant files, sorted by full path.
    [[nodiscard]] core::Expected<std::vector<core::Str>, VfsError> ListFiles(core::StrView directory = {}) const;
};

// Mutable mount supporting atomic replace and delete (e.g. WritableDirectory or in-memory test mounts).
class WritableMount : public Mount {
public:
    [[nodiscard]] virtual core::Expected<void, VfsError> Replace(core::StrView path, core::ByteSpan bytes) const = 0;
    [[nodiscard]] virtual core::Expected<void, VfsError> Remove(core::StrView path) const = 0;
};

struct NamedBytes {
    core::Str path;
    std::vector<core::byte> bytes;
};

// Files held in memory. Fails with invalid_path for a bad name and ambiguous for two names with one
// canonical form, or a name that is both a file and a directory.
[[nodiscard]] core::Expected<std::shared_ptr<const Mount>, VfsError> MakeMemoryMount(std::vector<NamedBytes> files);

struct NamedRange {
    core::Str path;
    core::u64 offset = 0;
    core::u64 size = 0;
};

// Files that are ranges of one borrowed source, such as entries of an archive already in memory.
// The same name rules as make_memory_mount; a range outside the source fails with corrupt.
[[nodiscard]] core::Expected<std::shared_ptr<const Mount>, VfsError> MakeSliceMount(const ByteSource& backing,
                                                                                    std::vector<NamedRange> files);

} // namespace io
