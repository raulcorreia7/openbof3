#include <engine/client/platform.hpp>
#include <foundation/paths/utf8.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <limits>

namespace engine::client {

namespace {

using foundation::paths::path_from_utf8;
using foundation::paths::path_to_utf8;

Str generic_path_to_utf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return Str{text.begin(), text.end()};
}

constexpr u64 kNsPerMs = 1'000'000ull;

constexpr u64 saturating_debounce_ns(u64 debounce_ms) noexcept {
    constexpr u64 max_ms = std::numeric_limits<u64>::max() / kNsPerMs;
    return debounce_ms > max_ms ? std::numeric_limits<u64>::max() : debounce_ms * kNsPerMs;
}

bool within_debounce_window(u64 debounce_ns, u64 last_poll_ns, u64 now) noexcept {
    if (debounce_ns == 0u) return false;
    const u64 elapsed = now >= last_poll_ns ? now - last_poll_ns : 0u;
    return elapsed < debounce_ns;
}

bool file_change_less(const core::FileChangeEvent& a, const core::FileChangeEvent& b) noexcept {
    if (a.path != b.path) return a.path < b.path;
    if (a.removed != b.removed) return a.removed < b.removed;
    return a.kind < b.kind;
}

Str format_event_path(StrView root, StrView relative, PollFileWatcher::PathMode mode) {
    if (mode == PollFileWatcher::PathMode::Relative) return Str{relative};
    return path_to_utf8(path_from_utf8(root) / path_from_utf8(relative));
}

template <typename SnapshotMap>
void collect_root_diff(StrView root_path, const SnapshotMap& previous, const SnapshotMap& current, u64 now,
                       PollFileWatcher::PathMode mode, std::vector<core::FileChangeEvent>& events) {
    for (const auto& [relative, stamp] : current) {
        const auto it = previous.find(relative);
        const bool changed =
            it == previous.end() || it->second.mtime_ticks != stamp.mtime_ticks || it->second.size != stamp.size;
        if (changed) {
            events.push_back(core::FileChangeEvent{format_event_path(root_path, relative, mode), now,
                                                   core::classify_watched_path(relative), false});
        }
    }
    for (const auto& [relative, _] : previous) {
        if (!current.contains(relative)) {
            events.push_back(core::FileChangeEvent{format_event_path(root_path, relative, mode), now,
                                                   core::classify_watched_path(relative), true});
        }
    }
}

bool is_safe_relative_path(const std::filesystem::path& relative) {
    if (relative.empty() || relative.is_absolute()) return false;
    return std::ranges::none_of(relative, [](const auto& part) { return part == ".."; });
}

bool read_regular_entry_stamp(const std::filesystem::directory_entry& entry, const std::filesystem::path& root_path,
                              Str& rel_out, i64& ticks_out, u64& size_out) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto status = entry.symlink_status(ec);
    if (ec || fs::is_symlink(status) || !fs::is_regular_file(status)) return false;

    const fs::path relative = entry.path().lexically_relative(root_path);
    if (!is_safe_relative_path(relative)) return false;

    const auto ftime = entry.last_write_time(ec);
    if (ec) return false;
    const auto fsize = entry.file_size(ec);
    if (ec) return false;

    rel_out = generic_path_to_utf8(relative);
    ticks_out = static_cast<i64>(ftime.time_since_epoch().count());
    size_out = static_cast<u64>(fsize);
    return true;
}

} // namespace

PollFileWatcher::PollFileWatcher() noexcept : PollFileWatcher(0u, PathMode::Full) {}

PollFileWatcher::PollFileWatcher(u64 debounce_ms, PathMode path_mode) noexcept
    : debounce_ns_(saturating_debounce_ns(debounce_ms)), path_mode_(path_mode) {}

u64 PollFileWatcher::now_ns() noexcept {
    return static_cast<u64>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

bool PollFileWatcher::watch_directory(StrView directory) {
    namespace fs = std::filesystem;
    if (directory.empty()) return false;

    const fs::path root = path_from_utf8(directory);
    if (root.empty()) return false;
    std::error_code ec;
    if (!fs::is_directory(root, ec) || ec) return false;

    std::error_code canon_ec;
    const fs::path canonical = fs::weakly_canonical(root, canon_ec);
    WatchedRoot entry;
    entry.root = path_to_utf8(root);
    entry.key = generic_path_to_utf8(canon_ec ? root.lexically_normal() : canonical);
    scan_snapshot(entry.root, entry.snapshot);

    const auto existing = std::ranges::find(roots_, entry.key, &WatchedRoot::key);
    if (existing != roots_.end()) {
        *existing = std::move(entry);
    } else {
        roots_.push_back(std::move(entry));
    }
    last_poll_ns_ = now_ns();
    return true;
}

std::vector<core::FileChangeEvent> PollFileWatcher::poll_changes() {
    std::vector<core::FileChangeEvent> events;
    if (roots_.empty()) return events;

    const u64 now = now_ns();
    if (within_debounce_window(debounce_ns_, last_poll_ns_, now)) return events;
    last_poll_ns_ = now;

    for (auto& root : roots_) {
        if (!scan_snapshot(root.root, root.scratch)) continue;
        collect_root_diff(root.root, root.snapshot, root.scratch, now, path_mode_, events);
        root.snapshot.swap(root.scratch);
    }

    std::ranges::sort(events, file_change_less);
    return events;
}

void PollFileWatcher::stop() {
    roots_.clear();
    last_poll_ns_ = 0u;
}

bool PollFileWatcher::scan_snapshot(StrView root, Snapshot& out) {
    namespace fs = std::filesystem;
    out.clear();

    const fs::path root_path = path_from_utf8(root);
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
        if (read_regular_entry_stamp(*it, root_path, relative, ticks, fsize)) {
            out.insert_or_assign(relative, FileStamp{ticks, fsize});
        }
    }
    return !ec;
}

std::unique_ptr<core::IFileWatcher> make_polling_file_watcher(u64 debounce_ms) {
    return std::make_unique<PollFileWatcher>(debounce_ms, PollFileWatcher::PathMode::Relative);
}

} // namespace engine::client
