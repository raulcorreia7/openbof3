#include <engine/core/vfs/alias.hpp>
#include <engine/core/vfs/name_table.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/source.hpp>

#include <algorithm>
#include <expected>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace core;

namespace io {
namespace {

// Mount adapter that exposes validated logical -> canonical aliases while keeping exact paths first.
class AliasedMount final : public Mount {
public:
    AliasedMount(std::shared_ptr<const Mount> provider, NameTable alias_names, std::vector<core::Str> targets)
        : m_provider(std::move(provider)), m_alias_names(std::move(alias_names)), m_targets(std::move(targets)) {}

    core::Expected<EntryInfo, VfsError> Stat(core::StrView path) const override {
        const auto exact = m_provider->Stat(path);
        if (exact || exact.error() != VfsError::NotFound) return exact;
        if (const auto index = m_alias_names.find(path)) {
            const auto target = m_provider->Stat(m_targets[*index]);
            if (target && target->directory) return std::unexpected(VfsError::Corrupt);
            return target;
        }
        if (m_alias_names.IsDirectory(path)) return EntryInfo{0, true};
        return std::unexpected(VfsError::NotFound);
    }

    core::Expected<std::unique_ptr<ByteSource>, VfsError> Open(core::StrView path) const override {
        auto exact = m_provider->Open(path);
        if (exact || exact.error() != VfsError::NotFound) return exact;
        if (const auto index = m_alias_names.find(path)) return m_provider->Open(m_targets[*index]);
        return std::unexpected(VfsError::NotFound);
    }

    core::Expected<std::vector<DirEntry>, VfsError> List(core::StrView directory) const override {
        const auto base = m_provider->List(directory);
        if (!base && base.error() != VfsError::NotFound) return std::unexpected(base.error());
        const auto aliased = m_alias_names.List(directory);
        if (!aliased && aliased.error() != VfsError::NotFound) return std::unexpected(aliased.error());
        if (!base && !aliased) return std::unexpected(VfsError::NotFound);

        std::vector<DirEntry> merged;
        if (base) merged.insert(merged.end(), base->begin(), base->end());
        if (aliased) merged.insert(merged.end(), aliased->begin(), aliased->end());
        std::ranges::sort(merged);
        const auto [first, last] = std::ranges::unique(merged);
        merged.erase(first, last);
        const auto same_name = [](const DirEntry& a, const DirEntry& b) { return a.name == b.name; };
        if (std::ranges::adjacent_find(merged, same_name) != merged.end()) return std::unexpected(VfsError::Ambiguous);
        return merged;
    }

private:
    std::shared_ptr<const Mount> m_provider;
    NameTable m_alias_names;
    std::vector<core::Str> m_targets;
};

// Reject file/directory kind conflicts between alias paths and entries already in provider.
core::Expected<void, VfsError> ValidateAliasConflicts(const Mount& provider, const std::vector<PathAlias>& aliases) {
    std::set<core::Str> implied_dirs;
    for (const auto& entry : aliases) {
        const auto info = provider.Stat(entry.logical);
        if (info && info->directory) return std::unexpected(VfsError::Ambiguous);
        if (!info && info.error() != VfsError::NotFound) return std::unexpected(info.error());
        for (auto slash = entry.logical.find('/'); slash != core::Str::npos;
             slash = entry.logical.find('/', slash + 1)) {
            implied_dirs.emplace(entry.logical.substr(0, slash));
        }
    }
    for (const auto& dir : implied_dirs) {
        const auto info = provider.Stat(dir);
        if (info && !info->directory) return std::unexpected(VfsError::Ambiguous);
        if (!info && info.error() != VfsError::NotFound) return std::unexpected(info.error());
    }
    return {};
}

// Resolve each alias to its concrete file target within provider.
core::Expected<std::vector<core::Str>, VfsError>
ResolveAliasTargets(const Mount& provider, const NameTable& alias_names, const std::vector<PathAlias>& aliases) {
    std::vector<core::Str> resolved_targets(aliases.size());
    for (usize i = 0; i < aliases.size(); ++i) {
        if (!resolved_targets[i].empty()) continue;
        core::StrView target = aliases[i].canonical;
        std::vector<usize> chain;
        for (;;) {
            const auto info = provider.Stat(target);
            if (info) {
                if (info->directory) return std::unexpected(VfsError::Corrupt);
                resolved_targets[i] = core::Str(target);
                break;
            }
            if (info.error() != VfsError::NotFound) return std::unexpected(info.error());
            const auto next = alias_names.find(target);
            if (!next) return std::unexpected(VfsError::Corrupt);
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

core::Expected<NameTable, VfsError> NameTable::BuildAliases(std::vector<PathAlias>& aliases) {
    std::vector<core::StrView> raw_logicals;
    raw_logicals.reserve(aliases.size());
    for (auto& entry : aliases) {
        auto logical = NormalizePath(entry.logical);
        if (!logical) return std::unexpected(VfsError::InvalidPath);
        auto target = NormalizePath(entry.canonical);
        if (!target) return std::unexpected(VfsError::InvalidPath);
        entry.logical = std::move(*logical);
        entry.canonical = std::move(*target);
    }
    for (const auto& entry : aliases) raw_logicals.push_back(entry.logical);

    auto alias_names = NameTable::Build(raw_logicals);
    if (!alias_names) return std::unexpected(alias_names.error());

    // Reject self-loops and multi-hop alias cycles before consulting the backing mount.
    std::vector<u8> visit_state(aliases.size(), 0u);
    std::vector<usize> trail;
    for (usize start = 0; start < aliases.size(); ++start) {
        if (visit_state[start] != 0u) continue;
        trail.clear();
        for (core::Opt<usize> cur = start; cur; cur = alias_names->find(aliases[*cur].canonical)) {
            if (visit_state[*cur] == 1u) return std::unexpected(VfsError::Corrupt);
            if (visit_state[*cur] == 2u) break;
            visit_state[*cur] = 1u;
            trail.push_back(*cur);
        }
        for (const usize idx : trail) visit_state[idx] = 2u;
    }

    return alias_names;
}

core::Expected<std::shared_ptr<const Mount>, VfsError> MakeAliasedMount(std::shared_ptr<const Mount> provider,
                                                                        std::vector<PathAlias> aliases) {
    if (!provider) return std::unexpected(VfsError::Corrupt);
    if (aliases.empty()) return provider;

    auto alias_names = NameTable::BuildAliases(aliases);
    if (!alias_names) return std::unexpected(alias_names.error());

    const auto validated = ValidateAliasConflicts(*provider, aliases);
    if (!validated) return std::unexpected(validated.error());

    auto resolved_targets = ResolveAliasTargets(*provider, *alias_names, aliases);
    if (!resolved_targets) return std::unexpected(resolved_targets.error());

    return std::make_shared<const AliasedMount>(std::move(provider), std::move(*alias_names),
                                                std::move(*resolved_targets));
}

} // namespace io
