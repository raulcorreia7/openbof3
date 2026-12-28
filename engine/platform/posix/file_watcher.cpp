#include <engine/core/utf8.hpp>
#include <engine/platform/watch/file_watcher.hpp>
#include <engine/platform/watch/watcher_support.hpp>

#include <ankerl/unordered_dense.h>
#include <filesystem>
#include <vector>

namespace platform {

using core::PathFromUtf8;

struct FileWatcher::Impl {
    struct Stamp {
        i64 mtime = 0;
        u64 size = 0;
    };
    using Snap = ankerl::unordered_dense::map<Str, Stamp>;
    struct Root {
        std::filesystem::path path;
        Snap prev;
        Snap curr;
    };

    u64 debounce_ns = 0u;
    u64 last_poll_ns = 0u;
    std::vector<Root> roots;

    explicit Impl(u64 debounce_ms) : debounce_ns(internal::SaturatingDebounceNs(debounce_ms)) {}

    static void Scan(const std::filesystem::path& root, Snap& out) {
        out.clear();
        std::error_code ec;
        for (std::filesystem::recursive_directory_iterator
                 it(root, std::filesystem::directory_options::skip_permission_denied, ec),
             end;
             it != end; it.increment(ec)) {
            if (ec) break;
            const auto st = it->symlink_status(ec);
            if (ec || std::filesystem::is_symlink(st) || !std::filesystem::is_regular_file(st)) continue;
            const auto mtime = it->last_write_time(ec);
            const auto fsize = it->file_size(ec);
            if (ec) continue;
            out.insert_or_assign(internal::GenericPathToUtf8(it->path().lexically_relative(root)),
                                 Stamp{static_cast<i64>(mtime.time_since_epoch().count()), static_cast<u64>(fsize)});
        }
    }

    bool WatchDirectory(StrView directory) {
        if (directory.empty()) return false;
        const auto root = PathFromUtf8(directory);
        if (root.empty()) return false;
        std::error_code ec;
        if (!std::filesystem::is_directory(root, ec) || ec) return false;
        Root r{root, {}, {}};
        Scan(root, r.prev);
        roots.push_back(std::move(r));
        return true;
    }

    std::vector<io::FileChangeEvent> PollChanges() {
        const u64 now = internal::NowNs();
        if (internal::WithinDebounceWindow(debounce_ns, last_poll_ns, now)) return {};
        last_poll_ns = now;
        std::vector<io::FileChangeEvent> events;
        for (auto& r : roots) {
            Scan(r.path, r.curr);
            for (const auto& [rel, st] : r.curr) {
                const auto it = r.prev.find(rel);
                if (it == r.prev.end() || it->second.mtime != st.mtime || it->second.size != st.size) {
                    events.push_back(io::FileChangeEvent{rel, now, io::ClassifyWatchedPath(rel), false});
                }
            }
            for (const auto& [rel, _] : r.prev) {
                if (!r.curr.contains(rel)) {
                    events.push_back(io::FileChangeEvent{rel, now, io::ClassifyWatchedPath(rel), true});
                }
            }
            r.prev.swap(r.curr);
        }
        internal::DeduplicateEvents(events);
        return events;
    }

    void Stop() {
        roots.clear();
        last_poll_ns = 0u;
    }
};

StrView FileWatcher::BackendName() noexcept {
    return "poll";
}

FileWatcher::FileWatcher(u64 debounce_ms) : m_impl(std::make_unique<Impl>(debounce_ms)) {}
FileWatcher::~FileWatcher() = default;

bool FileWatcher::WatchDirectory(StrView directory) {
    return m_impl->WatchDirectory(directory);
}

std::vector<io::FileChangeEvent> FileWatcher::PollChanges() {
    return m_impl->PollChanges();
}

void FileWatcher::Stop() {
    m_impl->Stop();
}

} // namespace platform
