#include <foundation/io/name_table.hpp>
#include <foundation/io/path.hpp>

#include <algorithm>
#include <functional>
#include <set>

using namespace foundation::scalars;

namespace foundation::io {

std::expected<name_table, vfs_error> name_table::build(const std::vector<std::string_view>& raw_names) {
    name_table table;
    table.files_.reserve(raw_names.size());
    std::set<std::string, std::less<>> seen_dirs;
    for (usize i = 0; i < raw_names.size(); ++i) {
        auto path = normalize_path(raw_names[i]);
        if (!path) return std::unexpected(vfs_error::invalid_path);
        const std::string_view sv(*path);
        for (auto slash = sv.find('/'); slash != std::string_view::npos; slash = sv.find('/', slash + 1)) {
            const std::string_view dir = sv.substr(0, slash);
            if (!seen_dirs.contains(dir)) {
                seen_dirs.emplace(dir);
            }
        }
        table.files_.push_back({std::move(*path), i});
    }

    std::ranges::sort(table.files_, {}, &name::path);
    table.dirs_.assign(seen_dirs.begin(), seen_dirs.end());

    const auto same_path = [](const name& a, const name& b) { return a.path == b.path; };
    if (std::ranges::adjacent_find(table.files_, same_path) != table.files_.end())
        return std::unexpected(vfs_error::ambiguous);
    for (const auto& file : table.files_)
        if (std::ranges::binary_search(table.dirs_, file.path)) return std::unexpected(vfs_error::ambiguous);
    return table;
}

std::optional<usize> name_table::find(std::string_view path) const {
    const auto it = std::ranges::lower_bound(files_, path, {}, &name::path);
    if (it == files_.end() || it->path != path) return std::nullopt;
    return it->index;
}

bool name_table::is_directory(std::string_view path) const {
    return std::ranges::binary_search(dirs_, path);
}

std::expected<std::vector<dir_entry>, vfs_error> name_table::list(std::string_view directory) const {
    if (!directory.empty() && !std::ranges::binary_search(dirs_, directory))
        return std::unexpected(vfs_error::not_found);

    const std::string prefix = directory.empty() ? std::string() : std::string(directory) + '/';
    const auto child = [&](std::string_view path) -> std::optional<std::string_view> {
        if (!path.starts_with(prefix)) return std::nullopt;
        path.remove_prefix(prefix.size());
        return path.find('/') == std::string_view::npos ? std::optional(path) : std::nullopt;
    };

    std::vector<dir_entry> entries;
    for (const auto& file : files_)
        if (const auto leaf = child(file.path)) entries.push_back({std::string(*leaf), false});
    for (const auto& dir : dirs_)
        if (const auto leaf = child(dir)) entries.push_back({std::string(*leaf), true});
    std::ranges::sort(entries);
    return entries;
}

} // namespace foundation::io
