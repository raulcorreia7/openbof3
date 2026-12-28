#include <engine/core/utf8.hpp>

#include "file_watcher_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cstring>
#include <filesystem>
#include <platform/file_watcher.hpp>
#include <vector>

#if defined(__linux__)
  #include <cerrno>
  #include <sys/inotify.h>
  #include <unistd.h>
#endif

namespace platform {

using core::PathFromUtf8;

#if defined(__linux__)

struct FileWatcher::Impl {
    static constexpr u32 kWatchMask =
        IN_MODIFY | IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_CREATE | IN_DELETE | IN_DELETE_SELF;
    static constexpr usize kReadBufBytes = 8192u;

    struct WatchEntry {
        std::filesystem::path root;
        std::filesystem::path abs;
        Str rel;
    };

    int fd = -1;
    u64 debounce_ns = 0u;
    u64 last_poll_ns = 0u;
    std::vector<std::filesystem::path> roots;
    ankerl::unordered_dense::map<int, WatchEntry> wd_to_entry;
    std::vector<io::FileChangeEvent> pending;

    explicit Impl(u64 debounce_ms) : debounce_ns(internal::SaturatingDebounceNs(debounce_ms)) {}

    ~Impl() { Stop(); }

    static bool IsFatalWatchErrno(int err) noexcept {
        return err == ENOSPC || err == EMFILE || err == ENFILE || err == ENOMEM;
    }

    bool AddWatchTree(const std::filesystem::path& abs_dir, const std::filesystem::path& root_dir, bool is_root,
                      bool emit_existing, u64 now, std::vector<int>* added_wds) {
        if (fd < 0) return false;
        const Str abs_str = internal::GenericPathToUtf8(abs_dir);
        const int wd = inotify_add_watch(fd, abs_str.c_str(), kWatchMask);
        if (wd < 0) return !is_root && !IsFatalWatchErrno(errno);
        if (added_wds != nullptr && !wd_to_entry.contains(wd)) added_wds->push_back(wd);
        const auto rel = abs_dir.lexically_relative(root_dir);
        Str rel_str = (rel.empty() || rel == ".") ? Str{} : internal::GenericPathToUtf8(rel);
        wd_to_entry.insert_or_assign(wd, WatchEntry{root_dir, abs_dir, std::move(rel_str)});
        return ScanDirectoryChildren(abs_dir, root_dir, emit_existing, now, added_wds);
    }

    bool ScanDirectoryChildren(const std::filesystem::path& abs_dir, const std::filesystem::path& root_dir,
                               bool emit_existing, u64 now, std::vector<int>* added_wds) {
        std::error_code ec;
        for (std::filesystem::directory_iterator
                 it(abs_dir, std::filesystem::directory_options::skip_permission_denied, ec),
             end;
             it != end; it.increment(ec)) {
            if (ec) break;
            const auto st = it->symlink_status(ec);
            if (ec || std::filesystem::is_symlink(st)) continue;
            if (std::filesystem::is_directory(st)) {
                if (!AddWatchTree(it->path(), root_dir, false, emit_existing, now, added_wds)) return false;
                continue;
            }
            if (!emit_existing || !std::filesystem::is_regular_file(st)) continue;
            const auto file_rel = it->path().lexically_relative(root_dir);
            if (!internal::IsSafeRelativePath(file_rel)) continue;
            const Str file_rel_str = internal::GenericPathToUtf8(file_rel);
            pending.push_back(io::FileChangeEvent{file_rel_str, now, io::ClassifyWatchedPath(file_rel_str), false});
        }
        return true;
    }

    bool WatchDirectory(StrView directory) {
        if (directory.empty()) return false;
        const auto root = PathFromUtf8(directory).lexically_normal();
        if (root.empty()) return false;
        std::error_code ec;
        if (!std::filesystem::is_directory(root, ec) || ec) return false;
        const bool created_fd = fd < 0;
        if (created_fd) {
            fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
            if (fd < 0) return false;
        }
        std::vector<int> added_wds;
        if (!AddWatchTree(root, root, true, false, 0u, &added_wds)) {
            for (const int wd : added_wds) {
                ::inotify_rm_watch(fd, wd);
                wd_to_entry.erase(wd);
            }
            if (created_fd) Stop();
            return false;
        }
        if (std::ranges::find(roots, root) == roots.end()) roots.push_back(root);
        last_poll_ns = internal::NowNs();
        return true;
    }

    void HandleEvent(const inotify_event& ev, StrView name, u64 now, bool& overflowed) {
        if ((ev.mask & IN_Q_OVERFLOW) != 0u) {
            overflowed = true;
            return;
        }
        if ((ev.mask & IN_IGNORED) != 0u) {
            wd_to_entry.erase(ev.wd);
            return;
        }
        if (name.empty()) return;

        const auto it = wd_to_entry.find(ev.wd);
        if (it == wd_to_entry.end()) return;
        const bool is_dir = (ev.mask & IN_ISDIR) != 0u;
        const bool removed = (ev.mask & (IN_DELETE | IN_MOVED_FROM)) != 0u;
        if (is_dir && !removed) {
            // Copy paths before AddWatchTree can rehash wd_to_entry.
            const auto child_abs = it->second.abs / PathFromUtf8(name);
            const auto root_dir = it->second.root;
            (void)AddWatchTree(child_abs, root_dir, false, true, now, nullptr);
            return;
        }
        if (!is_dir) {
            Str rel_path = it->second.rel.empty() ? Str{name} : (it->second.rel + "/" + Str{name});
            const auto kind = io::ClassifyWatchedPath(rel_path);
            pending.push_back(io::FileChangeEvent{std::move(rel_path), now, kind, removed});
        }
    }

    void DrainKernelQueue(u64 now) {
        if (fd < 0) return;
        alignas(inotify_event) std::array<char, kReadBufBytes> buf{};
        bool overflowed = false;
        for (;;) {
            const ssize_t n = ::read(fd, buf.data(), buf.size());
            if (n < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (n == 0) break;
            ssize_t offset = 0;
            while (n - offset >= static_cast<ssize_t>(sizeof(inotify_event))) {
                inotify_event ev{};
                std::memcpy(&ev, buf.data() + offset, sizeof(ev));
                const ssize_t event_size = static_cast<ssize_t>(sizeof(inotify_event)) + static_cast<ssize_t>(ev.len);
                if (event_size > n - offset) break;
                const char* name_ptr = buf.data() + offset + sizeof(inotify_event);
                const StrView name = ev.len > 0u ? StrView{name_ptr, ::strnlen(name_ptr, ev.len)} : StrView{};
                offset += event_size;
                HandleEvent(ev, name, now, overflowed);
            }
        }
        if (overflowed) {
            for (const auto& root : roots) {
                (void)AddWatchTree(root, root, true, true, now, nullptr);
            }
        }
    }

    std::vector<io::FileChangeEvent> PollChanges() {
        const u64 now = internal::NowNs();
        DrainKernelQueue(now);
        if (pending.empty() || internal::WithinDebounceWindow(debounce_ns, last_poll_ns, now)) return {};
        last_poll_ns = now;
        std::vector<io::FileChangeEvent> out;
        out.swap(pending);
        internal::DeduplicateEvents(out);
        return out;
    }

    void Stop() {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
        roots.clear();
        wd_to_entry.clear();
        pending.clear();
        last_poll_ns = 0u;
    }
};

StrView FileWatcher::BackendName() noexcept {
    return "inotify";
}

#else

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

#endif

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
