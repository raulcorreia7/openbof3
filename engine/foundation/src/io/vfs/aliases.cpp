#include <foundation/io/name_table.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/vfs/alias.hpp>

#include <algorithm>
#include <expected>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace foundation::scalars;

namespace foundation::io {
namespace {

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

// Reject file/directory kind conflicts between alias paths and entries already in provider.
std::expected<void, vfs_error> validate_alias_conflicts(const mount& provider, const std::vector<path_alias>& aliases) {
    std::set<std::string> implied_dirs;
    for (const auto& entry : aliases) {
        const auto info = provider.stat(entry.logical);
        if (info && info->directory) return std::unexpected(vfs_error::ambiguous);
        if (!info && info.error() != vfs_error::not_found) return std::unexpected(info.error());
        for (auto slash = entry.logical.find('/'); slash != std::string::npos;
             slash = entry.logical.find('/', slash + 1)) {
            implied_dirs.emplace(entry.logical.substr(0, slash));
        }
    }
    for (const auto& dir : implied_dirs) {
        const auto info = provider.stat(dir);
        if (info && !info->directory) return std::unexpected(vfs_error::ambiguous);
        if (!info && info.error() != vfs_error::not_found) return std::unexpected(info.error());
    }
    return {};
}

// Resolve each alias to its concrete file target within provider.
std::expected<std::vector<std::string>, vfs_error> resolve_alias_targets(const mount& provider,
                                                                         const name_table& alias_names,
                                                                         const std::vector<path_alias>& aliases) {
    std::vector<std::string> resolved_targets(aliases.size());
    for (usize i = 0; i < aliases.size(); ++i) {
        if (!resolved_targets[i].empty()) continue;
        std::string_view target = aliases[i].canonical;
        std::vector<usize> chain;
        for (;;) {
            const auto info = provider.stat(target);
            if (info) {
                if (info->directory) return std::unexpected(vfs_error::corrupt);
                resolved_targets[i] = std::string(target);
                break;
            }
            if (info.error() != vfs_error::not_found) return std::unexpected(info.error());
            const auto next = alias_names.find(target);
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
    return resolved_targets;
}

} // namespace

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

    const auto validated = validate_alias_conflicts(*provider, aliases);
    if (!validated) return std::unexpected(validated.error());

    auto resolved_targets = resolve_alias_targets(*provider, *alias_names, aliases);
    if (!resolved_targets) return std::unexpected(resolved_targets.error());

    return std::make_shared<const aliased_mount>(std::move(provider), std::move(*alias_names),
                                                 std::move(*resolved_targets));
}

} // namespace foundation::io
