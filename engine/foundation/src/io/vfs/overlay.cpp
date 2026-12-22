#include <foundation/io/path.hpp>
#include <foundation/io/vfs/overlay.hpp>

#include "walk.hpp"

#include <algorithm>
#include <expected>
#include <limits>
#include <memory>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace foundation::scalars;

namespace foundation::io {

// What one priority level says about a path.
struct vfs::claim {
    enum class kind : u8 { none, file, directory, hidden, ambiguous };
    kind what = kind::none;
    resolution found{};
    std::vector<const slot*> directories; // the level's mounts that hold the path as a directory
};

namespace {

// Whether a file at one of path's ancestors hides it within this mount.
std::expected<bool, vfs_error> under_file(const mount& provider, const std::string& path) {
    for (auto slash = path.find('/'); slash != std::string::npos; slash = path.find('/', slash + 1)) {
        const auto info = provider.stat(std::string_view(path).substr(0, slash));
        if (info && !info->directory) return true;
        if (!info && info.error() != vfs_error::not_found) return std::unexpected(info.error());
    }
    return false;
}

// Keeps the mount alive while a source it handed out is still open.
class leased_source final : public byte_source {
public:
    leased_source(std::shared_ptr<const mount> owner, std::unique_ptr<byte_source> source)
        : owner_(std::move(owner)), source_(std::move(source)) {}

    u64 size() const noexcept override { return source_->size(); }
    std::expected<usize, read_error> read_at(u64 offset, std::span<std::byte> out) const override {
        return source_->read_at(offset, out);
    }

private:
    std::shared_ptr<const mount> owner_; // declared first so it is destroyed after the source
    std::unique_ptr<byte_source> source_;
};

template <class Slot>
std::expected<void, vfs_error> merge_level_entries(const std::vector<const Slot*>& directories,
                                                   const std::string& canonical, std::vector<dir_entry>& merged) {
    std::vector<dir_entry> level_entries;
    for (const Slot* holder : directories) {
        const auto entries = holder->provider->list(canonical);
        if (!entries && entries.error() == vfs_error::not_found) continue;
        if (!entries) return std::unexpected(entries.error());
        level_entries.insert(level_entries.end(), entries->begin(), entries->end());
    }
    // Names a higher level already decided are hidden here, conflicts included.
    std::erase_if(level_entries, [&](const dir_entry& entry) {
        return std::ranges::binary_search(merged, entry.name, {}, &dir_entry::name);
    });
    std::ranges::sort(level_entries);
    const auto [first, last] = std::ranges::unique(level_entries);
    level_entries.erase(first, last);
    const auto same_name = [](const dir_entry& a, const dir_entry& b) { return a.name == b.name; };
    if (std::ranges::adjacent_find(level_entries, same_name) != level_entries.end())
        return std::unexpected(vfs_error::ambiguous);

    for (auto& entry : level_entries) {
        const auto at = std::ranges::lower_bound(merged, entry.name, {}, &dir_entry::name);
        if (at == merged.end() || at->name != entry.name) merged.insert(at, std::move(entry));
    }
    return {};
}

} // namespace

vfs::mount_id vfs::insert(std::shared_ptr<const mount> provider, i64 priority) {
    const auto id = next_id_++;
    const auto position = std::ranges::find_if(slots_, [&](const slot& s) { return s.priority < priority; });
    slots_.insert(position, slot{id, priority, std::move(provider)});
    return id;
}

vfs::mount_id vfs::add(std::shared_ptr<const mount> provider, i32 priority) {
    return insert(std::move(provider), priority);
}

vfs::mount_id vfs::add(std::shared_ptr<const mount> provider) {
    if (slots_.empty()) return insert(std::move(provider), 0);
    const auto top = slots_.front().priority;
    if (top == std::numeric_limits<i64>::max())
        throw std::overflow_error("no priority level is left above the top mount");
    return insert(std::move(provider), top + 1);
}

bool vfs::remove(mount_id id) {
    return std::erase_if(slots_, [id](const slot& s) { return s.id == id; }) != 0;
}

// Calls visit(claim) for each priority level, highest first, until visit returns false.
template <class Visit>
std::expected<void, vfs_error> vfs::for_each_level(const std::string& path, Visit&& visit) const {
    for (auto level = slots_.begin(); level != slots_.end();) {
        const auto level_end =
            std::ranges::find_if(level, slots_.end(), [&](const slot& s) { return s.priority != level->priority; });
        claim result;
        for (auto it = level; it != level_end; ++it) {
            auto what = claim::kind::directory; // every mount holds the root
            entry_info info{0, true};
            if (!path.empty()) {
                const auto stat = it->provider->stat(path);
                if (stat) {
                    info = *stat;
                    what = stat->directory ? claim::kind::directory : claim::kind::file;
                } else if (stat.error() != vfs_error::not_found) {
                    return std::unexpected(stat.error());
                } else {
                    const auto hidden = under_file(*it->provider, path);
                    if (!hidden) return std::unexpected(hidden.error());
                    if (!*hidden) continue;
                    what = claim::kind::hidden;
                }
            }

            if (what == claim::kind::directory) result.directories.push_back(&*it);
            if (result.what == claim::kind::none) {
                result.what = what;
                result.found = resolution{it->id, info};
            } else if (result.what != what || what == claim::kind::file) {
                result.what = claim::kind::ambiguous;
            }
        }
        if (result.what != claim::kind::none && !visit(result)) return {};
        level = level_end;
    }
    return {};
}

std::expected<vfs::resolution, vfs_error> vfs::resolve(std::string_view path) const {
    const auto canonical = normalize_path(path);
    if (!canonical) return std::unexpected(vfs_error::invalid_path);

    return resolve_canonical(*canonical);
}

std::expected<vfs::resolution, vfs_error> vfs::resolve_canonical(const std::string& path) const {
    std::expected<resolution, vfs_error> decided = std::unexpected(vfs_error::not_found);
    const auto walked = for_each_level(path, [&](const claim& level) {
        if (level.what == claim::kind::ambiguous) decided = std::unexpected(vfs_error::ambiguous);
        if (level.what == claim::kind::file || level.what == claim::kind::directory) decided = level.found;
        return false; // the first level with a claim decides; hidden stays not_found
    });
    if (!walked) return std::unexpected(walked.error());
    return decided;
}

std::expected<entry_info, vfs_error> vfs::stat(std::string_view path) const {
    return resolve(path).transform([](const resolution& found) { return found.info; });
}

std::expected<vfs::file_ref, vfs_error> vfs::select_file(std::string_view path) const {
    auto canonical = normalize_path(path);
    if (!canonical) return std::unexpected(vfs_error::invalid_path);
    const auto found = resolve_canonical(*canonical);
    if (!found) return std::unexpected(found.error());
    if (found->info.directory) return std::unexpected(vfs_error::not_found);
    const auto winner = std::ranges::find(slots_, found->mount, &slot::id);
    return file_ref{winner->provider, std::move(*canonical), found->info.size};
}

std::expected<std::unique_ptr<byte_source>, vfs_error> vfs::file_ref::open() const {
    auto source = owner_->open(path_);
    if (!source) return std::unexpected(source.error());
    if ((*source)->size() != size_) return std::unexpected(vfs_error::io);
    return std::make_unique<leased_source>(owner_, std::move(*source));
}

std::expected<std::unique_ptr<byte_source>, vfs_error> vfs::open(std::string_view path) const {
    const auto file = select_file(path);
    if (!file) return std::unexpected(file.error());
    return file->open();
}

std::expected<usize, vfs_error> vfs::read_range(std::string_view path, u64 offset, std::span<std::byte> out) const {
    const auto source = open(path);
    if (!source) return std::unexpected(source.error());
    return (*source)->read_at(offset, out).transform_error([](read_error error) {
        return error == read_error::out_of_range ? vfs_error::out_of_range : vfs_error::io;
    });
}

std::expected<std::vector<dir_entry>, vfs_error> vfs::list(std::string_view directory) const {
    const auto canonical = normalize_directory(directory);
    if (!canonical) return std::unexpected(vfs_error::invalid_path);

    std::vector<dir_entry> merged; // sorted by name; higher levels first decided each name
    std::expected<void, vfs_error> failure;
    bool decided = canonical->empty();
    const auto walked = for_each_level(*canonical, [&](const claim& level) {
        if (level.what != claim::kind::directory) {
            // Above the deciding level this is the answer; below it a file or conflict hides the rest.
            if (!decided)
                failure =
                    std::unexpected(level.what == claim::kind::ambiguous ? vfs_error::ambiguous : vfs_error::not_found);
            return false;
        }
        decided = true;
        const auto merged_level = merge_level_entries(level.directories, *canonical, merged);
        if (!merged_level) {
            failure = std::unexpected(merged_level.error());
            return false;
        }
        return true;
    });
    if (!walked) return std::unexpected(walked.error());
    if (!failure) return std::unexpected(failure.error());
    if (!decided) return std::unexpected(vfs_error::not_found);
    return merged;
}

std::expected<std::vector<vfs::overlap>, vfs_error> vfs::overlaps() const {
    std::set<std::string> files;
    for (const auto& s : slots_) {
        auto result = detail::collect_files(*s.provider, "", [&](std::string path) { files.insert(std::move(path)); });
        if (!result) return std::unexpected(result.error());
    }

    std::vector<overlap> report;
    for (const auto& path : files) {
        overlap entry{path, {}, std::unexpected(vfs_error::not_found)};
        for (const auto& s : slots_) {
            const auto info = s.provider->stat(path);
            if (info && !info->directory) entry.holders.push_back(s.id);
            if (!info && info.error() != vfs_error::not_found) return std::unexpected(info.error());
        }
        const auto resolved = resolve(path);
        if (resolved)
            entry.winner = resolved->mount;
        else if (resolved.error() == vfs_error::ambiguous || resolved.error() == vfs_error::not_found)
            entry.winner = std::unexpected(resolved.error());
        else
            return std::unexpected(resolved.error());
        if (!entry.holders.empty() && (entry.holders.size() > 1 || entry.winner != entry.holders.front()))
            report.push_back(std::move(entry));
    }
    return report;
}

} // namespace foundation::io
