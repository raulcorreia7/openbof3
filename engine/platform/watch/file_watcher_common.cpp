#include <engine/core/utf8.hpp>
#include <engine/platform/watch/file_watcher.hpp>

#include "watcher_support.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>

namespace platform {

namespace {

using core::PathFromUtf8;
using core::PathToUtf8;

constexpr u64 kNsPerMs = 1'000'000ull;

Str FormatEventPath(StrView root, StrView relative, PollFileWatcher::PathMode mode) {
    if (mode == PollFileWatcher::PathMode::Relative) return Str{relative};
    return PathToUtf8(PathFromUtf8(root) / PathFromUtf8(relative));
}

bool ReadRegularEntryStamp(const std::filesystem::directory_entry& entry, const std::filesystem::path& root_path,
                           Str& rel_out, i64& ticks_out, u64& size_out) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto status = entry.symlink_status(ec);
    if (ec || fs::is_symlink(status) || !fs::is_regular_file(status)) return false;

    const fs::path relative = entry.path().lexically_relative(root_path);
    if (!internal::IsSafeRelativePath(relative)) return false;

    const auto ftime = entry.last_write_time(ec);
    if (ec) return false;
    const auto fsize = entry.file_size(ec);
    if (ec) return false;

    rel_out = internal::GenericPathToUtf8(relative);
    ticks_out = static_cast<i64>(ftime.time_since_epoch().count());
    size_out = static_cast<u64>(fsize);
    return true;
}

template <typename SnapshotMap>
void CollectRootDiff(StrView root_path, const SnapshotMap& previous, const SnapshotMap& current, u64 now,
                     PollFileWatcher::PathMode mode, std::vector<io::FileChangeEvent>& events) {
    for (const auto& [relative, stamp] : current) {
        const auto it = previous.find(relative);
        const bool changed =
            it == previous.end() || it->second.mtime_ticks != stamp.mtime_ticks || it->second.size != stamp.size;
        if (changed) {
            events.push_back(io::FileChangeEvent{FormatEventPath(root_path, relative, mode), now,
                                                 io::ClassifyWatchedPath(relative), false});
        }
    }
    for (const auto& [relative, _] : previous) {
        if (!current.contains(relative)) {
            events.push_back(io::FileChangeEvent{FormatEventPath(root_path, relative, mode), now,
                                                 io::ClassifyWatchedPath(relative), true});
        }
    }
}

} // namespace

namespace internal {

u64 NowNs() noexcept {
    return static_cast<u64>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

u64 SaturatingDebounceNs(u64 debounce_ms) noexcept {
    constexpr u64 kMaxMs = std::numeric_limits<u64>::max() / kNsPerMs;
    return debounce_ms > kMaxMs ? std::numeric_limits<u64>::max() : debounce_ms * kNsPerMs;
}

Str GenericPathToUtf8(const std::filesystem::path& path) {
    const auto u8s = path.generic_u8string();
    return {reinterpret_cast<const char*>(u8s.data()), u8s.size()};
}

bool WithinDebounceWindow(u64 debounce_ns, u64 last_poll_ns, u64 now) noexcept {
    if (debounce_ns == 0u) return false;
    const u64 elapsed = now >= last_poll_ns ? now - last_poll_ns : 0u;
    return elapsed < debounce_ns;
}

bool IsSafeRelativePath(const std::filesystem::path& relative) {
    if (relative.empty() || relative.is_absolute()) return false;
    return std::ranges::none_of(relative, [](const auto& part) { return part == ".."; });
}

bool EventLess(const io::FileChangeEvent& a, const io::FileChangeEvent& b) noexcept {
    if (a.path != b.path) return a.path < b.path;
    if (a.removed != b.removed) return a.removed < b.removed;
    return a.kind < b.kind;
}

void DeduplicateEvents(std::vector<io::FileChangeEvent>& events) {
    std::ranges::sort(events, EventLess);
    const auto dup = std::ranges::unique(events, [](const io::FileChangeEvent& a, const io::FileChangeEvent& b) {
        return a.path == b.path && a.removed == b.removed;
    });
    events.erase(dup.begin(), dup.end());
}

bool ParseWin32NotifyBuffer(std::span<const u8> buffer, u64 now_ns, std::vector<io::FileChangeEvent>& out_events) {
    constexpr usize kHeaderBytes = 3u * sizeof(u32);
    constexpr u32 kActionRemoved = 2u;
    constexpr u32 kActionRenamedOld = 4u;
    usize offset = 0u;
    while (offset < buffer.size()) {
        if (buffer.size() - offset < kHeaderBytes) return false;
        u32 next_entry_offset = 0u;
        u32 action = 0u;
        u32 file_name_length = 0u;
        std::memcpy(&next_entry_offset, buffer.data() + offset, sizeof(u32));
        std::memcpy(&action, buffer.data() + offset + sizeof(u32), sizeof(u32));
        std::memcpy(&file_name_length, buffer.data() + offset + 2u * sizeof(u32), sizeof(u32));

        const usize remaining_name_bytes = buffer.size() - offset - kHeaderBytes;
        if (file_name_length > remaining_name_bytes || (file_name_length % sizeof(char16_t)) != 0u) {
            return false;
        }

        const usize char_count = file_name_length / sizeof(char16_t);
        std::u16string u16_name(char_count, u'\0');
        if (file_name_length > 0u) {
            std::memcpy(u16_name.data(), buffer.data() + offset + kHeaderBytes, file_name_length);
        }
        Str rel = GenericPathToUtf8(std::filesystem::path(u16_name));
        std::ranges::replace(rel, '\\', '/');
        if (!rel.empty()) {
            const auto kind = io::ClassifyWatchedPath(rel);
            const bool removed = action == kActionRemoved || action == kActionRenamedOld;
            out_events.push_back(io::FileChangeEvent{std::move(rel), now_ns, kind, removed});
        }

        if (next_entry_offset == 0u) break;
        if (next_entry_offset < kHeaderBytes + file_name_length || next_entry_offset > buffer.size() - offset) {
            return false;
        }
        offset += next_entry_offset;
    }
    return true;
}

void RescanWatchedRoot(StrView root_dir, u64 now_ns, std::vector<Str>& known_files,
                       std::vector<io::FileChangeEvent>& out_events) {
    namespace fs = std::filesystem;
    const fs::path root = PathFromUtf8(root_dir);
    std::vector<Str> current;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; it != end;
         it.increment(ec)) {
        if (ec) break;
        const auto st = it->symlink_status(ec);
        if (ec || fs::is_symlink(st) || !fs::is_regular_file(st)) continue;
        const fs::path rel = it->path().lexically_relative(root);
        if (!IsSafeRelativePath(rel)) continue;
        Str rel_str = GenericPathToUtf8(rel);
        out_events.push_back(io::FileChangeEvent{rel_str, now_ns, io::ClassifyWatchedPath(rel_str), false});
        current.push_back(std::move(rel_str));
    }
    std::ranges::sort(current);
    for (const Str& old_rel : known_files) {
        if (!std::ranges::binary_search(current, old_rel)) {
            out_events.push_back(io::FileChangeEvent{old_rel, now_ns, io::ClassifyWatchedPath(old_rel), true});
        }
    }
    known_files.swap(current);
}

} // namespace internal

struct PollFileWatcher::Impl {
    struct FileStamp {
        i64 mtime_ticks = 0;
        u64 size = 0;
    };

    using Snapshot = ankerl::unordered_dense::map<Str, FileStamp>;
    struct WatchedRoot {
        Str root;
        Str key;
        Snapshot snapshot;
        Snapshot scratch;
    };

    static bool ScanSnapshot(StrView root, Snapshot& out) {
        namespace fs = std::filesystem;
        out.clear();

        const fs::path root_path = PathFromUtf8(root);
        if (root_path.empty()) return false;
        std::error_code ec;
        const bool is_dir = fs::is_directory(root_path, ec);
        if (ec) return false;
        if (!is_dir) return true;

        Str relative;
        i64 ticks = 0;
        u64 fsize = 0;
        for (fs::recursive_directory_iterator it(root_path, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec)) {
            if (ec) return false;
            if (ReadRegularEntryStamp(*it, root_path, relative, ticks, fsize)) {
                out.insert_or_assign(relative, FileStamp{ticks, fsize});
            }
        }
        return !ec;
    }

    u64 debounce_ns = 0u;
    u64 last_poll_ns = 0u;
    PathMode path_mode = PathMode::Full;
    std::vector<WatchedRoot> roots;
};

PollFileWatcher::PollFileWatcher() : PollFileWatcher(0u, PathMode::Full) {}

PollFileWatcher::PollFileWatcher(u64 debounce_ms, PathMode path_mode) : m_impl(core::MakeHeapBox<Impl>()) {
    m_impl->debounce_ns = internal::SaturatingDebounceNs(debounce_ms);
    m_impl->path_mode = path_mode;
}

PollFileWatcher::~PollFileWatcher() = default;

bool PollFileWatcher::WatchDirectory(StrView directory) {
    namespace fs = std::filesystem;
    if (directory.empty()) return false;

    const fs::path root = PathFromUtf8(directory);
    if (root.empty()) return false;
    std::error_code ec;
    if (!fs::is_directory(root, ec) || ec) return false;

    std::error_code canon_ec;
    const fs::path canonical = fs::weakly_canonical(root, canon_ec);
    Impl::WatchedRoot entry;
    entry.root = PathToUtf8(root);
    entry.key = internal::GenericPathToUtf8(canon_ec ? root.lexically_normal() : canonical);
    Impl::ScanSnapshot(entry.root, entry.snapshot);

    const auto existing = std::ranges::find(m_impl->roots, entry.key, &Impl::WatchedRoot::key);
    if (existing != m_impl->roots.end()) {
        *existing = std::move(entry);
    } else {
        m_impl->roots.push_back(std::move(entry));
    }
    m_impl->last_poll_ns = internal::NowNs();
    return true;
}

std::vector<io::FileChangeEvent> PollFileWatcher::PollChanges() {
    std::vector<io::FileChangeEvent> events;
    if (m_impl->roots.empty()) return events;

    const u64 now = internal::NowNs();
    if (internal::WithinDebounceWindow(m_impl->debounce_ns, m_impl->last_poll_ns, now)) return events;
    m_impl->last_poll_ns = now;

    for (auto& root : m_impl->roots) {
        if (!Impl::ScanSnapshot(root.root, root.scratch)) continue;
        CollectRootDiff(root.root, root.snapshot, root.scratch, now, m_impl->path_mode, events);
        root.snapshot.swap(root.scratch);
    }

    std::ranges::sort(events, internal::EventLess);
    return events;
}

void PollFileWatcher::Stop() {
    m_impl->roots.clear();
    m_impl->last_poll_ns = 0u;
}

std::unique_ptr<io::IFileWatcher> MakeNativeFileWatcher(u64 debounce_ms) {
    return std::make_unique<FileWatcher>(debounce_ms);
}

std::unique_ptr<io::IFileWatcher> MakePollingFileWatcher(u64 debounce_ms) {
    return std::make_unique<PollFileWatcher>(debounce_ms, PollFileWatcher::PathMode::Relative);
}

std::unique_ptr<io::IFileWatcher> OpenDirectoryWatcher(StrView directory, u64 debounce_ms) {
    if (auto native = MakeNativeFileWatcher(debounce_ms); native && native->WatchDirectory(directory)) {
        return native;
    }
    if (auto polling = MakePollingFileWatcher(debounce_ms); polling && polling->WatchDirectory(directory)) {
        return polling;
    }
    return nullptr;
}

} // namespace platform
