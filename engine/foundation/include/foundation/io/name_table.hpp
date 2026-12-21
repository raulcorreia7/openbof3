#pragma once

#include <foundation/base/scalars.hpp>
#include <foundation/io/vfs.hpp>

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace foundation::io {

// Canonical names of one mount's files, sorted, with the directories they imply. For mount
// implementations: build() rejects bad names (invalid_path), two names with one canonical key and
// a name that is both a file and a directory (ambiguous).
class name_table {
public:
    // Normalizes each raw name; position i of the input is index i in find().
    static std::expected<name_table, vfs_error> build(const std::vector<std::string_view>& raw_names);

    // Normalize alias endpoints and reject duplicate names and cycles before publishing a mount.
    static std::expected<name_table, vfs_error> build_aliases(std::vector<path_alias>& aliases);

    [[nodiscard]] std::optional<scalars::usize> find(std::string_view path) const;
    [[nodiscard]] bool is_directory(std::string_view path) const;
    [[nodiscard]] std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view directory) const;

private:
    struct name {
        std::string path;
        scalars::usize index;
    };

    std::vector<name> files_;       // sorted by path
    std::vector<std::string> dirs_; // sorted, without the root
};

} // namespace foundation::io
