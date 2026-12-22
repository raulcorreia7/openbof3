#include <engine/base/paths/utf8.hpp>
#include <engine/client/platform.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <limits>

namespace client {

namespace {

using core::PathFromUtf8;
using core::PathToUtf8;

Str GenericPathToUtf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return Str{text.begin(), text.end()};
}

constexpr u64 kNsPerMs = 1'000'000ull;

constexpr u64 SaturatingDebounceNs(u64 debounce_ms) noexcept {
    constexpr u64 kMaxMs = std::numeric_limits<u64>::max() / kNsPerMs;
    return debounce_ms > kMaxMs ? std::numeric_limits<u64>::max() : debounce_ms * kNsPerMs;
}

bool WithinDebounceWindow(u64 debounce_ns, u64 last_poll_ns, u64 now) noexcept {
    if (debounce_ns == 0u) return false;
    const u64 elapsed = now >= last_poll_ns ? now - last_poll_ns : 0u;
    return elapsed < debounce_ns;
}

bool FileChangeLess(const io::FileChangeEvent& a, const io::FileChangeEvent& b) noexcept {
    if (a.path != b.path) return a.path < b.path;
    if (a.removed != b.removed) return a.removed < b.removed;
    return a.kind < b.kind;
}

Str FormatEventPath(StrView root, StrView relative, PollFileWatcher::PathMode mode) {
    if (mode == PollFileWatcher::PathMode::Relative) return Str{relative};
    return PathToUtf8(PathFromUtf8(root) / PathFromUtf8(relative));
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

bool IsSafeRelativePath(const std::filesystem::path& relative) {
    if (relative.empty() || relative.is_absolute()) return false;
    return std::ranges::none_of(relative, [](const auto& part) { return part == ".."; });
}

bool ReadRegularEntryStamp(const std::filesystem::directory_entry& entry, const std::filesystem::path& root_path,
                           Str& rel_out, i64& ticks_out, u64& size_out) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto status = entry.symlink_status(ec);
    if (ec || fs::is_symlink(status) || !fs::is_regular_file(status)) return false;

    const fs::path relative = entry.path().lexically_relative(root_path);
    if (!IsSafeRelativePath(relative)) return false;

    const auto ftime = entry.last_write_time(ec);
    if (ec) return false;
    const auto fsize = entry.file_size(ec);
    if (ec) return false;

    rel_out = GenericPathToUtf8(relative);
    ticks_out = static_cast<i64>(ftime.time_since_epoch().count());
    size_out = static_cast<u64>(fsize);
    return true;
}

} // namespace

PollFileWatcher::PollFileWatcher() noexcept : PollFileWatcher(0u, PathMode::Full) {}

PollFileWatcher::PollFileWatcher(u64 debounce_ms, PathMode path_mode) noexcept
    : m_debounce_ns(SaturatingDebounceNs(debounce_ms)), m_path_mode(path_mode) {}

u64 PollFileWatcher::NowNs() noexcept {
    return static_cast<u64>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

bool PollFileWatcher::WatchDirectory(StrView directory) {
    namespace fs = std::filesystem;
    if (directory.empty()) return false;

    const fs::path root = PathFromUtf8(directory);
    if (root.empty()) return false;
    std::error_code ec;
    if (!fs::is_directory(root, ec) || ec) return false;

    std::error_code canon_ec;
    const fs::path canonical = fs::weakly_canonical(root, canon_ec);
    WatchedRoot entry;
    entry.root = PathToUtf8(root);
    entry.key = GenericPathToUtf8(canon_ec ? root.lexically_normal() : canonical);
    ScanSnapshot(entry.root, entry.snapshot);

    const auto existing = std::ranges::find(m_roots, entry.key, &WatchedRoot::key);
    if (existing != m_roots.end()) {
        *existing = std::move(entry);
    } else {
        m_roots.push_back(std::move(entry));
    }
    m_last_poll_ns = NowNs();
    return true;
}

std::vector<io::FileChangeEvent> PollFileWatcher::PollChanges() {
    std::vector<io::FileChangeEvent> events;
    if (m_roots.empty()) return events;

    const u64 now = NowNs();
    if (WithinDebounceWindow(m_debounce_ns, m_last_poll_ns, now)) return events;
    m_last_poll_ns = now;

    for (auto& root : m_roots) {
        if (!ScanSnapshot(root.root, root.scratch)) continue;
        CollectRootDiff(root.root, root.snapshot, root.scratch, now, m_path_mode, events);
        root.snapshot.swap(root.scratch);
    }

    std::ranges::sort(events, FileChangeLess);
    return events;
}

void PollFileWatcher::Stop() {
    m_roots.clear();
    m_last_poll_ns = 0u;
}

bool PollFileWatcher::ScanSnapshot(StrView root, Snapshot& out) {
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

std::unique_ptr<io::IFileWatcher> MakePollingFileWatcher(u64 debounce_ms) {
    return std::make_unique<PollFileWatcher>(debounce_ms, PollFileWatcher::PathMode::Relative);
}

} // namespace client
