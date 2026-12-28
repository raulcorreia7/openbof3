#include <engine/core/vfs/name_table.hpp>
#include <engine/core/vfs/path.hpp>

#include <algorithm>
#include <functional>
#include <set>

using namespace core;

namespace io {

core::Expected<NameTable, VfsError> NameTable::Build(const std::vector<core::StrView>& raw_names) {
    NameTable table;
    table.m_files.reserve(raw_names.size());
    std::set<core::Str, std::less<>> seen_dirs;
    for (usize i = 0; i < raw_names.size(); ++i) {
        auto path = NormalizePath(raw_names[i]);
        if (!path) return std::unexpected(VfsError::InvalidPath);
        const core::StrView sv(*path);
        for (auto slash = sv.find('/'); slash != core::StrView::npos; slash = sv.find('/', slash + 1)) {
            const core::StrView dir = sv.substr(0, slash);
            if (!seen_dirs.contains(dir)) {
                seen_dirs.emplace(dir);
            }
        }
        table.m_files.push_back({std::move(*path), i});
    }

    std::ranges::sort(table.m_files, {}, &Name::path);
    table.m_dirs.assign(seen_dirs.begin(), seen_dirs.end());

    const auto same_path = [](const Name& a, const Name& b) { return a.path == b.path; };
    if (std::ranges::adjacent_find(table.m_files, same_path) != table.m_files.end())
        return std::unexpected(VfsError::Ambiguous);
    for (const auto& file : table.m_files)
        if (std::ranges::binary_search(table.m_dirs, file.path)) return std::unexpected(VfsError::Ambiguous);
    return table;
}

core::Opt<usize> NameTable::find(core::StrView path) const {
    const auto it = std::ranges::lower_bound(m_files, path, {}, &Name::path);
    if (it == m_files.end() || it->path != path) return std::nullopt;
    return it->index;
}

bool NameTable::IsDirectory(core::StrView path) const {
    return std::ranges::binary_search(m_dirs, path);
}

core::Expected<std::vector<DirEntry>, VfsError> NameTable::List(core::StrView directory) const {
    if (!directory.empty() && !std::ranges::binary_search(m_dirs, directory))
        return std::unexpected(VfsError::NotFound);

    const core::Str prefix = directory.empty() ? core::Str() : core::Str(directory) + '/';
    constexpr char kAfterSlash = static_cast<char>('/' + 1);
    core::Str skip_key;
    std::vector<DirEntry> entries;

    auto collect = [&](const auto& items, auto proj, bool is_dir) {
        auto it = prefix.empty() ? items.begin() : std::ranges::lower_bound(items, prefix, {}, proj);
        while (it != items.end()) {
            const core::StrView full = proj(*it);
            if (!full.starts_with(prefix)) break;
            const core::StrView rest = full.substr(prefix.size());
            const auto slash = rest.find('/');
            if (slash == core::StrView::npos) {
                entries.push_back({core::Str(rest), is_dir});
                ++it;
                continue;
            }
            skip_key.assign(full.substr(0u, prefix.size() + slash + 1u));
            skip_key.back() = kAfterSlash;
            it = std::ranges::lower_bound(it, items.end(), skip_key, {}, proj);
        }
    };

    collect(m_files, [](const Name& n) noexcept -> core::StrView { return n.path; }, false);
    collect(m_dirs, [](const core::Str& d) noexcept -> core::StrView { return d; }, true);
    std::ranges::sort(entries);
    return entries;
}

} // namespace io
