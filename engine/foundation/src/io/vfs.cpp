#include <foundation/io/name_table.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/vfs.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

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

std::expected<std::string, vfs_error> read_text_file(u64 size, usize max_bytes, auto open) {
    std::string text;
    if (size > max_bytes || size > text.max_size()) return std::unexpected(vfs_error::too_large);
    auto input = open();
    // An optional file may be absent, but it may not disappear mid-load.
    if (!input) return std::unexpected(input.error() == vfs_error::not_found ? vfs_error::io : input.error());
    if ((*input)->size() != size) return std::unexpected(vfs_error::io);
    text.resize(static_cast<usize>(size));
    if (!text.empty() && !read_exact(**input, 0, std::as_writable_bytes(std::span(text))))
        return std::unexpected(vfs_error::io);
    return text;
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

// Mount adapter that exposes validated logical -> canonical aliases while keeping exact paths first.
class aliased_mount final : public mount {
public:
    aliased_mount(std::shared_ptr<const mount> provider, name_table alias_names, std::vector<std::string> targets)
        : provider_(std::move(provider)), alias_names_(std::move(alias_names)), targets_(std::move(targets)) {}

    std::expected<entry_info, vfs_error> stat(std::string_view path) const override {
        const auto exact = provider_->stat(path);
        if (exact || exact.error() != vfs_error::not_found) return exact;
        if (const auto index = alias_names_.find(path)) {
            const auto target = provider_->stat(targets_[*index]);
            if (target && target->directory) return std::unexpected(vfs_error::corrupt);
            return target;
        }
        if (alias_names_.is_directory(path)) return entry_info{0, true};
        return std::unexpected(vfs_error::not_found);
    }

    std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view path) const override {
        auto exact = provider_->open(path);
        if (exact || exact.error() != vfs_error::not_found) return exact;
        if (const auto index = alias_names_.find(path)) return provider_->open(targets_[*index]);
        return std::unexpected(vfs_error::not_found);
    }

    std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view directory) const override {
        const auto base = provider_->list(directory);
        if (!base && base.error() != vfs_error::not_found) return std::unexpected(base.error());
        const auto aliased = alias_names_.list(directory);
        if (!aliased && aliased.error() != vfs_error::not_found) return std::unexpected(aliased.error());
        if (!base && !aliased) return std::unexpected(vfs_error::not_found);

        std::vector<dir_entry> merged;
        if (base) merged.insert(merged.end(), base->begin(), base->end());
        if (aliased) merged.insert(merged.end(), aliased->begin(), aliased->end());
        std::ranges::sort(merged);
        const auto [first, last] = std::ranges::unique(merged);
        merged.erase(first, last);
        const auto same_name = [](const dir_entry& a, const dir_entry& b) { return a.name == b.name; };
        if (std::ranges::adjacent_find(merged, same_name) != merged.end()) return std::unexpected(vfs_error::ambiguous);
        return merged;
    }

private:
    std::shared_ptr<const mount> provider_;
    name_table alias_names_;
    std::vector<std::string> targets_;
};

std::expected<void, vfs_error> collect_files(const mount& provider, std::string_view root, auto add) {
    std::vector<std::string> pending;
    pending.emplace_back(root);
    while (!pending.empty()) {
        auto directory = std::move(pending.back());
        pending.pop_back();
        auto entries = provider.list(directory);
        if (!entries) {
            if (directory != root && entries.error() == vfs_error::not_found) return std::unexpected(vfs_error::io);
            return std::unexpected(entries.error());
        }
        for (auto& entry : *entries) {
            auto path = directory.empty() ? std::move(entry.name) : directory + '/' + entry.name;
            if (entry.directory)
                pending.push_back(std::move(path));
            else
                add(std::move(path));
        }
    }
    return {};
}

// Whether a file at one of path's ancestors hides it within this mount.
std::expected<bool, vfs_error> under_file(const mount& provider, const std::string& path) {
    for (auto slash = path.find('/'); slash != std::string::npos; slash = path.find('/', slash + 1)) {
        const auto info = provider.stat(std::string_view(path).substr(0, slash));
        if (info && !info->directory) return true;
        if (!info && info.error() != vfs_error::not_found) return std::unexpected(info.error());
    }
    return false;
}

} // namespace

std::expected<std::vector<std::string>, vfs_error> mount::list_files(std::string_view directory) const {
    std::vector<std::string> files;
    const auto result = collect_files(*this, directory, [&](std::string path) { files.push_back(std::move(path)); });
    if (!result) return std::unexpected(result.error());
    std::ranges::sort(files);
    return files;
}

std::expected<std::string, vfs_error> read_text(const mount& files, std::string_view path, usize max_bytes) {
    const auto entry = files.stat(path);
    if (!entry) return std::unexpected(entry.error());
    if (entry->directory) return std::unexpected(vfs_error::invalid_path);
    return read_text_file(entry->size, max_bytes, [&] { return files.open(path); });
}

std::expected<std::string, vfs_error> read_text(const vfs& files, std::string_view path, usize max_bytes) {
    const auto selected = files.select_file(path);
    if (!selected) return std::unexpected(selected.error());
    return read_text_file(selected->size(), max_bytes, [&] { return selected->open(); });
}

std::expected<name_table, vfs_error> name_table::build_aliases(std::vector<path_alias>& aliases) {
    std::vector<std::string_view> raw_logicals;
    raw_logicals.reserve(aliases.size());
    for (auto& entry : aliases) {
        auto logical = normalize_path(entry.logical);
        if (!logical) return std::unexpected(vfs_error::invalid_path);
        auto target = normalize_path(entry.canonical);
        if (!target) return std::unexpected(vfs_error::invalid_path);
        entry.logical = std::move(*logical);
        entry.canonical = std::move(*target);
    }
    for (const auto& entry : aliases) raw_logicals.push_back(entry.logical);

    auto alias_names = name_table::build(raw_logicals);
    if (!alias_names) return std::unexpected(alias_names.error());

    // Reject self-loops and multi-hop alias cycles before consulting the backing mount.
    std::vector<u8> visit_state(aliases.size(), 0u);
    std::vector<usize> trail;
    for (usize start = 0; start < aliases.size(); ++start) {
        if (visit_state[start] != 0u) continue;
        trail.clear();
        for (std::optional<usize> cur = start; cur; cur = alias_names->find(aliases[*cur].canonical)) {
            if (visit_state[*cur] == 1u) return std::unexpected(vfs_error::corrupt);
            if (visit_state[*cur] == 2u) break;
            visit_state[*cur] = 1u;
            trail.push_back(*cur);
        }
        for (const usize idx : trail) visit_state[idx] = 2u;
    }

    return alias_names;
}

std::expected<std::shared_ptr<const mount>, vfs_error> make_aliased_mount(std::shared_ptr<const mount> provider,
                                                                          std::vector<path_alias> aliases) {
    if (!provider) return std::unexpected(vfs_error::corrupt);
    if (aliases.empty()) return provider;

    auto alias_names = name_table::build_aliases(aliases);
    if (!alias_names) return std::unexpected(alias_names.error());

    // Reject file/directory kind conflicts between alias paths and entries already in provider.
    std::set<std::string> implied_dirs;
    for (const auto& entry : aliases) {
        const auto info = provider->stat(entry.logical);
        if (info && info->directory) return std::unexpected(vfs_error::ambiguous);
        if (!info && info.error() != vfs_error::not_found) return std::unexpected(info.error());
        for (auto slash = entry.logical.find('/'); slash != std::string::npos;
             slash = entry.logical.find('/', slash + 1)) {
            implied_dirs.emplace(entry.logical.substr(0, slash));
        }
    }
    for (const auto& dir : implied_dirs) {
        const auto info = provider->stat(dir);
        if (info && !info->directory) return std::unexpected(vfs_error::ambiguous);
        if (!info && info.error() != vfs_error::not_found) return std::unexpected(info.error());
    }

    // Resolve each alias to its concrete file target within provider.
    std::vector<std::string> resolved_targets(aliases.size());
    for (usize i = 0; i < aliases.size(); ++i) {
        if (!resolved_targets[i].empty()) continue;
        std::string_view target = aliases[i].canonical;
        std::vector<usize> chain;
        for (;;) {
            const auto info = provider->stat(target);
            if (info) {
                if (info->directory) return std::unexpected(vfs_error::corrupt);
                resolved_targets[i] = std::string(target);
                break;
            }
            if (info.error() != vfs_error::not_found) return std::unexpected(info.error());
            const auto next = alias_names->find(target);
            if (!next) return std::unexpected(vfs_error::corrupt);
            if (!resolved_targets[*next].empty()) {
                resolved_targets[i] = resolved_targets[*next];
                break;
            }
            chain.push_back(*next);
            target = aliases[*next].canonical;
        }
        for (const auto link : chain) resolved_targets[link] = resolved_targets[i];
    }

    return std::make_shared<const aliased_mount>(std::move(provider), std::move(*alias_names),
                                                 std::move(resolved_targets));
}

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

        std::vector<dir_entry> level_entries;
        for (const slot* holder : level.directories) {
            const auto entries = holder->provider->list(*canonical);
            if (!entries && entries.error() == vfs_error::not_found) continue;
            if (!entries) {
                failure = std::unexpected(entries.error());
                return false;
            }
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
        if (std::ranges::adjacent_find(level_entries, same_name) != level_entries.end()) {
            failure = std::unexpected(vfs_error::ambiguous);
            return false;
        }

        for (auto& entry : level_entries) {
            const auto at = std::ranges::lower_bound(merged, entry.name, {}, &dir_entry::name);
            if (at == merged.end() || at->name != entry.name) merged.insert(at, std::move(entry));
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
        auto result = collect_files(*s.provider, "", [&](std::string path) { files.insert(std::move(path)); });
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
