#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/vfs/alias.hpp>
#include <engine/core/vfs/entry.hpp>
#include <engine/core/vfs/error.hpp>

#include <vector>

namespace io {

// Canonical names of one mount's files, sorted, with the directories they imply. For mount
// implementations: build() rejects bad names (invalid_path), two names with one canonical key and
// a name that is both a file and a directory (ambiguous).
class NameTable {
public:
    // Normalizes each raw name; position i of the input is index i in find().
    static core::Expected<NameTable, VfsError> Build(const std::vector<core::StrView>& raw_names);

    // Normalize alias endpoints and reject duplicate names and cycles before publishing a mount.
    static core::Expected<NameTable, VfsError> BuildAliases(std::vector<PathAlias>& aliases);

    [[nodiscard]] core::Opt<core::usize> find(core::StrView path) const;
    [[nodiscard]] bool IsDirectory(core::StrView path) const;
    [[nodiscard]] core::Expected<std::vector<DirEntry>, VfsError> List(core::StrView directory) const;

private:
    struct Name {
        core::Str path;
        core::usize index;
    };

    std::vector<Name> m_files;     // sorted by path
    std::vector<core::Str> m_dirs; // sorted, without the root
};

} // namespace io
