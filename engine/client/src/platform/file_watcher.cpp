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
    if (debounce_ns_ > 0u) {
        const u64 elapsed = now >= last_poll_ns_ ? now - last_poll_ns_ : 0u;
        if (elapsed < debounce_ns_) return events;
    }
    last_poll_ns_ = now;

    for (auto& root : roots_) {
        if (!scan_snapshot(root.root, root.scratch)) continue;

        const auto emit = [&](StrView relative, bool removed) {
            Str path = path_mode_ == PathMode::Relative
                           ? Str{relative}
                           : path_to_utf8(path_from_utf8(root.root) / path_from_utf8(relative));
            events.push_back(
                core::FileChangeEvent{std::move(path), now, core::classify_watched_path(relative), removed});
        };

        for (const auto& [relative, stamp] : root.scratch) {
            const auto it = root.snapshot.find(relative);
            if (it == root.snapshot.end() || it->second.mtime_ticks != stamp.mtime_ticks ||
                it->second.size != stamp.size) {
                emit(relative, false);
            }
        }
        for (const auto& [relative, _] : root.snapshot) {
            if (!root.scratch.contains(relative)) emit(relative, true);
        }
        root.snapshot.swap(root.scratch);
    }

    std::ranges::sort(events, [](const core::FileChangeEvent& a, const core::FileChangeEvent& b) {
        if (a.path != b.path) return a.path < b.path;
        if (a.removed != b.removed) return a.removed < b.removed;
        return a.kind < b.kind;
    });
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

    for (fs::recursive_directory_iterator it(root_path, fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) return false;

        std::error_code entry_ec;
        const auto status = it->symlink_status(entry_ec);
        if (entry_ec || fs::is_symlink(status) || !fs::is_regular_file(status)) continue;

        const fs::path relative = it->path().lexically_relative(root_path);
        if (relative.empty() || relative.is_absolute()) continue;
        bool escapes_root = false;
        for (const auto& part : relative) {
            if (part == "..") {
                escapes_root = true;
                break;
            }
        }
        if (escapes_root) continue;

        const auto ftime = it->last_write_time(entry_ec);
        if (entry_ec) continue;
        const auto fsize = it->file_size(entry_ec);
        if (entry_ec) continue;

        const i64 ticks = static_cast<i64>(ftime.time_since_epoch().count());
        out.insert_or_assign(generic_path_to_utf8(relative), FileStamp{ticks, static_cast<u64>(fsize)});
    }
    return !ec;
}

std::unique_ptr<core::IFileWatcher> make_polling_file_watcher(u64 debounce_ms) {
    return std::make_unique<PollFileWatcher>(debounce_ms, PollFileWatcher::PathMode::Relative);
}

} // namespace engine::client
