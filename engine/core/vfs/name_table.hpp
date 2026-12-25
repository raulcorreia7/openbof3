#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace io {

// Canonical names of one mount's files, sorted, with the directories they imply. For mount
// implementations: build() rejects bad names (invalid_path), two names with one canonical key and
// a name that is both a file and a directory (ambiguous).
class NameTable {
public:
    // Normalizes each raw name; position i of the input is index i in find().
    static std::expected<NameTable, VfsError> Build(const std::vector<std::string_view>& raw_names);

    // Normalize alias endpoints and reject duplicate names and cycles before publishing a mount.
    static std::expected<NameTable, VfsError> BuildAliases(std::vector<PathAlias>& aliases);

    [[nodiscard]] std::optional<core::usize> find(std::string_view path) const;
    [[nodiscard]] bool IsDirectory(std::string_view path) const;
    [[nodiscard]] std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const;

private:
    struct Name {
        std::string path;
        core::usize index;
    };

    std::vector<Name> m_files;       // sorted by path
    std::vector<std::string> m_dirs; // sorted, without the root
};

} // namespace io
