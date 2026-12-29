#include <engine/core/vfs/overlay.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/source.hpp>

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

using namespace core;

namespace io {

// What one priority level says about a path.
struct Vfs::Claim {
    enum class Kind : u8 { None, File, Directory, Hidden, Ambiguous };
    Kind what = Kind::None;
    Resolution found{};
    std::vector<const Slot*> directories; // the level's mounts that hold the path as a directory
};

namespace {

// Whether a file at one of path's ancestors hides it within this mount.
core::Expected<bool, VfsError> UnderFile(const Mount& provider, const core::Str& path) {
    for (auto slash = path.find('/'); slash != core::Str::npos; slash = path.find('/', slash + 1)) {
        const auto info = provider.Stat(core::StrView(path).substr(0, slash));
        if (info && !info->directory) return true;
        if (!info && info.error() != VfsError::NotFound) return std::unexpected(info.error());
    }
    return false;
}

// Keeps the mount alive while a source it handed out is still open.
class LeasedSource final : public ByteSource {
public:
    LeasedSource(std::shared_ptr<const Mount> owner, std::unique_ptr<ByteSource> source)
        : m_owner(std::move(owner)), m_source(std::move(source)) {}

    u64 size() const noexcept override { return m_source->size(); }
    core::Expected<usize, ReadError> ReadAt(u64 offset, core::MutByteSpan out) const override {
        return m_source->ReadAt(offset, out);
    }

private:
    std::shared_ptr<const Mount> m_owner; // declared first so it is destroyed after the source
    std::unique_ptr<ByteSource> m_source;
};

template <class Slot>
core::Expected<void, VfsError> MergeLevelEntries(const std::vector<const Slot*>& directories,
                                                 const core::Str& canonical, std::vector<DirEntry>& merged) {
    std::vector<DirEntry> level_entries;
    for (const Slot* holder : directories) {
        const auto entries = holder->provider->List(canonical);
        if (!entries && entries.error() == VfsError::NotFound) continue;
        if (!entries) return std::unexpected(entries.error());
        level_entries.insert(level_entries.end(), entries->begin(), entries->end());
    }
    // Names a higher level already decided are hidden here, conflicts included.
    std::erase_if(level_entries, [&](const DirEntry& entry) {
        return std::ranges::binary_search(merged, entry.name, {}, &DirEntry::name);
    });
    std::ranges::sort(level_entries);
    const auto [first, last] = std::ranges::unique(level_entries);
    level_entries.erase(first, last);
    const auto same_name = [](const DirEntry& a, const DirEntry& b) { return a.name == b.name; };
    if (std::ranges::adjacent_find(level_entries, same_name) != level_entries.end())
        return std::unexpected(VfsError::Ambiguous);

    for (auto& entry : level_entries) {
        const auto at = std::ranges::lower_bound(merged, entry.name, {}, &DirEntry::name);
        if (at == merged.end() || at->name != entry.name) merged.insert(at, std::move(entry));
    }
    return {};
}

} // namespace

Vfs::mount_id Vfs::insert(std::shared_ptr<const Mount> provider, i64 priority) {
    const auto id = m_next_id++;
    const auto position = std::ranges::find_if(m_slots, [&](const Slot& s) { return s.priority < priority; });
    m_slots.insert(position, Slot{id, priority, std::move(provider)});
    return id;
}

Vfs::mount_id Vfs::Add(std::shared_ptr<const Mount> provider, i32 priority) {
    return insert(std::move(provider), priority);
}

Vfs::mount_id Vfs::Add(std::shared_ptr<const Mount> provider) {
    if (m_slots.empty()) return insert(std::move(provider), 0);
    const auto top = m_slots.front().priority;
    if (top == std::numeric_limits<i64>::max())
        throw std::overflow_error("no priority level is left above the top mount");
    return insert(std::move(provider), top + 1);
}

bool Vfs::Remove(mount_id id) {
    return std::erase_if(m_slots, [id](const Slot& s) { return s.id == id; }) != 0;
}

// Calls visit(claim) for each priority level, highest first, until visit returns false.
template <class Visit> core::Expected<void, VfsError> Vfs::ForEachLevel(const core::Str& path, Visit&& visit) const {
    for (auto level = m_slots.begin(); level != m_slots.end();) {
        const auto level_end =
            std::ranges::find_if(level, m_slots.end(), [&](const Slot& s) { return s.priority != level->priority; });
        Claim result;
        for (auto it = level; it != level_end; ++it) {
            auto what = Claim::Kind::Directory; // every mount holds the root
            EntryInfo info{0, true};
            if (!path.empty()) {
                const auto stat = it->provider->Stat(path);
                if (stat) {
                    info = *stat;
                    what = stat->directory ? Claim::Kind::Directory : Claim::Kind::File;
                } else if (stat.error() != VfsError::NotFound) {
                    return std::unexpected(stat.error());
                } else {
                    const auto hidden = UnderFile(*it->provider, path);
                    if (!hidden) return std::unexpected(hidden.error());
                    if (!*hidden) continue;
                    what = Claim::Kind::Hidden;
                }
            }

            if (what == Claim::Kind::Directory) result.directories.push_back(&*it);
            if (result.what == Claim::Kind::None) {
                result.what = what;
                result.found = Resolution{it->id, info};
            } else if (result.what != what || what == Claim::Kind::File) {
                result.what = Claim::Kind::Ambiguous;
            }
        }
        if (result.what != Claim::Kind::None && !visit(result)) return {};
        level = level_end;
    }
    return {};
}

core::Expected<Vfs::Resolution, VfsError> Vfs::Resolve(core::StrView path) const {
    const auto canonical = NormalizePath(path);
    if (!canonical) return std::unexpected(VfsError::InvalidPath);

    return ResolveCanonical(*canonical);
}

core::Expected<Vfs::Resolution, VfsError> Vfs::ResolveCanonical(const core::Str& path) const {
    core::Expected<Resolution, VfsError> decided = std::unexpected(VfsError::NotFound);
    const auto walked = ForEachLevel(path, [&](const Claim& level) {
        if (level.what == Claim::Kind::Ambiguous) decided = std::unexpected(VfsError::Ambiguous);
        if (level.what == Claim::Kind::File || level.what == Claim::Kind::Directory) decided = level.found;
        return false; // the first level with a claim decides; hidden stays not_found
    });
    if (!walked) return std::unexpected(walked.error());
    return decided;
}

core::Expected<EntryInfo, VfsError> Vfs::Stat(core::StrView path) const {
    return Resolve(path).transform([](const Resolution& found) { return found.info; });
}

core::Expected<Vfs::FileRef, VfsError> Vfs::SelectFile(core::StrView path) const {
    auto canonical = NormalizePath(path);
    if (!canonical) return std::unexpected(VfsError::InvalidPath);
    const auto found = ResolveCanonical(*canonical);
    if (!found) return std::unexpected(found.error());
    if (found->info.directory) return std::unexpected(VfsError::NotFound);
    const auto winner = std::ranges::find(m_slots, found->mount, &Slot::id);
    return FileRef{winner->provider, std::move(*canonical), found->info.size};
}

core::Expected<std::unique_ptr<ByteSource>, VfsError> Vfs::FileRef::Open() const {
    auto source = m_owner->Open(m_path);
    if (!source) return std::unexpected(source.error());
    if ((*source)->size() != m_size) return std::unexpected(VfsError::Io);
    return std::make_unique<LeasedSource>(m_owner, std::move(*source));
}

core::Expected<std::unique_ptr<ByteSource>, VfsError> Vfs::Open(core::StrView path) const {
    const auto file = SelectFile(path);
    if (!file) return std::unexpected(file.error());
    return file->Open();
}

core::Expected<usize, VfsError> Vfs::ReadRange(core::StrView path, u64 offset, core::MutByteSpan out) const {
    const auto file = SelectFile(path);
    if (!file) return std::unexpected(file.error());
    auto source = file->m_owner->Open(file->m_path);
    if (!source) return std::unexpected(source.error());
    if ((*source)->size() != file->m_size) return std::unexpected(VfsError::Io);
    return (*source)->ReadAt(offset, out).transform_error([](ReadError error) {
        return error == ReadError::OutOfRange ? VfsError::OutOfRange : VfsError::Io;
    });
}

core::Expected<std::vector<DirEntry>, VfsError> Vfs::List(core::StrView directory) const {
    const auto canonical = NormalizeDirectory(directory);
    if (!canonical) return std::unexpected(VfsError::InvalidPath);

    std::vector<DirEntry> merged; // sorted by name; higher levels first decided each name
    core::Expected<void, VfsError> failure;
    bool decided = canonical->empty();
    const auto walked = ForEachLevel(*canonical, [&](const Claim& level) {
        if (level.what != Claim::Kind::Directory) {
            // Above the deciding level this is the answer; below it a file or conflict hides the rest.
            if (!decided)
                failure =
                    std::unexpected(level.what == Claim::Kind::Ambiguous ? VfsError::Ambiguous : VfsError::NotFound);
            return false;
        }
        decided = true;
        const auto merged_level = MergeLevelEntries(level.directories, *canonical, merged);
        if (!merged_level) {
            failure = std::unexpected(merged_level.error());
            return false;
        }
        return true;
    });
    if (!walked) return std::unexpected(walked.error());
    if (!failure) return std::unexpected(failure.error());
    if (!decided) return std::unexpected(VfsError::NotFound);
    return merged;
}

core::Expected<std::vector<Vfs::Overlap>, VfsError> Vfs::Overlaps() const {
    std::set<core::Str> files;
    for (const auto& s : m_slots) {
        auto result = detail::CollectFiles(*s.provider, "", [&](core::Str path) { files.insert(std::move(path)); });
        if (!result) return std::unexpected(result.error());
    }

    std::vector<Overlap> report;
    for (const auto& path : files) {
        Overlap entry{path, {}, std::unexpected(VfsError::NotFound)};
        for (const auto& s : m_slots) {
            const auto info = s.provider->Stat(path);
            if (info && !info->directory) entry.holders.push_back(s.id);
            if (!info && info.error() != VfsError::NotFound) return std::unexpected(info.error());
        }
        const auto resolved = Resolve(path);
        if (resolved)
            entry.winner = resolved->mount;
        else if (resolved.error() == VfsError::Ambiguous || resolved.error() == VfsError::NotFound)
            entry.winner = std::unexpected(resolved.error());
        else
            return std::unexpected(resolved.error());
        if (!entry.holders.empty() && (entry.holders.size() > 1 || entry.winner != entry.holders.front()))
            report.push_back(std::move(entry));
    }
    return report;
}

} // namespace io
