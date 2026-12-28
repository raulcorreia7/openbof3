#include <engine/core/utf8.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <limits>
#include <platform/file_watcher.hpp>

#if defined(__linux__)
  #include <cerrno>
  #include <sys/inotify.h>
  #include <unistd.h>
#elif defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
#endif

namespace platform {

namespace {

using core::PathFromUtf8;
using core::PathToUtf8;

constexpr u64 kNsPerMs = 1'000'000ull;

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

Str FormatEventPath(StrView root, StrView relative, PollFileWatcher::PathMode mode) {
    if (mode == PollFileWatcher::PathMode::Relative) return Str{relative};
    return PathToUtf8(PathFromUtf8(root) / PathFromUtf8(relative));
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

} // namespace

namespace internal {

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

    explicit Impl(u64 debounce_ms) : debounce_ns(SaturatingDebounceNs(debounce_ms)) {}

    ~Impl() { Stop(); }

    static bool IsFatalWatchErrno(int err) noexcept {
        return err == ENOSPC || err == EMFILE || err == ENFILE || err == ENOMEM;
    }

    bool AddWatchTree(const std::filesystem::path& abs_dir, const std::filesystem::path& root_dir, bool is_root,
                      bool emit_existing, u64 now, std::vector<int>* added_wds) {
        if (fd < 0) return false;
        const Str abs_str = GenericPathToUtf8(abs_dir);
        const int wd = inotify_add_watch(fd, abs_str.c_str(), kWatchMask);
        if (wd < 0) return !is_root && !IsFatalWatchErrno(errno);
        if (added_wds != nullptr && !wd_to_entry.contains(wd)) added_wds->push_back(wd);
        const auto rel = abs_dir.lexically_relative(root_dir);
        Str rel_str = (rel.empty() || rel == ".") ? Str{} : GenericPathToUtf8(rel);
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
            if (!IsSafeRelativePath(file_rel)) continue;
            const Str file_rel_str = GenericPathToUtf8(file_rel);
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
        last_poll_ns = NowNs();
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
        alignas(inotify_event) char buf[kReadBufBytes];
        bool overflowed = false;
        for (;;) {
            const ssize_t n = ::read(fd, buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (n == 0) break;
            ssize_t offset = 0;
            while (n - offset >= static_cast<ssize_t>(sizeof(inotify_event))) {
                inotify_event ev{};
                std::memcpy(&ev, buf + offset, sizeof(ev));
                const ssize_t event_size = static_cast<ssize_t>(sizeof(inotify_event)) + static_cast<ssize_t>(ev.len);
                if (event_size > n - offset) break;
                const char* name_ptr = buf + offset + sizeof(inotify_event);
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
        const u64 now = NowNs();
        DrainKernelQueue(now);
        if (pending.empty() || WithinDebounceWindow(debounce_ns, last_poll_ns, now)) return {};
        last_poll_ns = now;
        std::vector<io::FileChangeEvent> out;
        out.swap(pending);
        DeduplicateEvents(out);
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

#elif defined(_WIN32)

struct FileWatcher::Impl {
    static constexpr DWORD kNotifyFilter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                           FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;
    static constexpr usize kBufBytes = 16384u;

    static_assert(offsetof(FILE_NOTIFY_INFORMATION, FileName) == 3u * sizeof(u32));
    static_assert(FILE_ACTION_REMOVED == 2u && FILE_ACTION_RENAMED_OLD_NAME == 4u);

    struct WatchHandle {
        HANDLE dir = INVALID_HANDLE_VALUE;
        HANDLE event = nullptr;
        OVERLAPPED overlapped{};
        alignas(DWORD) std::array<u8, kBufBytes> buffer{};
        Str root_utf8;
        std::vector<Str> known_files;
        bool active = false;
    };

    u64 debounce_ns = 0u;
    u64 last_poll_ns = 0u;
    std::vector<std::unique_ptr<WatchHandle>> watches;
    std::vector<io::FileChangeEvent> pending;

    explicit Impl(u64 debounce_ms) : debounce_ns(SaturatingDebounceNs(debounce_ms)) {}
    ~Impl() { Stop(); }

    static void SnapshotKnownFiles(const std::filesystem::path& root, std::vector<Str>& out) {
        out.clear();
        std::error_code ec;
        for (std::filesystem::recursive_directory_iterator
                 it(root, std::filesystem::directory_options::skip_permission_denied, ec),
             end;
             it != end; it.increment(ec)) {
            if (ec) break;
            const auto st = it->symlink_status(ec);
            if (ec || std::filesystem::is_symlink(st) || !std::filesystem::is_regular_file(st)) continue;
            const auto rel = it->path().lexically_relative(root);
            if (!IsSafeRelativePath(rel)) continue;
            out.push_back(GenericPathToUtf8(rel));
        }
        std::ranges::sort(out);
    }

    static void SyncKnownFilesFromRange(std::vector<Str>& known, std::span<const io::FileChangeEvent> added) {
        for (const auto& ev : added) {
            const auto pos = std::ranges::lower_bound(known, ev.path);
            if (ev.removed) {
                if (pos != known.end() && *pos == ev.path) known.erase(pos);
            } else if (pos == known.end() || *pos != ev.path) {
                known.insert(pos, ev.path);
            }
        }
    }

    static void CancelAndClose(WatchHandle& w) noexcept {
        if (w.dir != INVALID_HANDLE_VALUE) {
            if (w.active) {
                const BOOL cancelled = CancelIoEx(w.dir, &w.overlapped);
                if (cancelled != 0 || GetLastError() != ERROR_NOT_FOUND) {
                    DWORD transferred = 0;
                    (void)GetOverlappedResult(w.dir, &w.overlapped, &transferred, TRUE);
                }
                w.active = false;
            }
            CloseHandle(w.dir);
            w.dir = INVALID_HANDLE_VALUE;
        }
        if (w.event != nullptr) {
            CloseHandle(w.event);
            w.event = nullptr;
        }
    }

    bool ArmWatch(WatchHandle& w, u64 now_ns) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            ResetEvent(w.event);
            w.overlapped = OVERLAPPED{};
            w.overlapped.hEvent = w.event;
            DWORD bytes = 0;
            const BOOL ok = ReadDirectoryChangesW(w.dir, w.buffer.data(), static_cast<DWORD>(w.buffer.size()), TRUE,
                                                  kNotifyFilter, &bytes, &w.overlapped, nullptr);
            if (ok != 0) {
                w.active = true;
                return true;
            }
            if (GetLastError() == ERROR_NOTIFY_ENUM_DIR) {
                internal::RescanWatchedRoot(w.root_utf8, now_ns, w.known_files, pending);
                continue;
            }
            w.active = false;
            return false;
        }
        w.active = false;
        return false;
    }

    bool WatchDirectory(StrView directory) {
        if (directory.empty()) return false;
        const auto root = PathFromUtf8(directory);
        if (root.empty()) return false;
        std::error_code ec;
        if (!std::filesystem::is_directory(root, ec) || ec) return false;
        auto w = std::make_unique<WatchHandle>();
        w->dir = CreateFileW(root.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (w->dir == INVALID_HANDLE_VALUE) return false;
        w->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (w->event == nullptr) {
            CloseHandle(w->dir);
            return false;
        }
        w->root_utf8 = PathToUtf8(root);
        SnapshotKnownFiles(root, w->known_files);
        const u64 now = NowNs();
        if (!ArmWatch(*w, now)) {
            CancelAndClose(*w);
            return false;
        }
        watches.push_back(std::move(w));
        last_poll_ns = now;
        return true;
    }

    void PollWatch(WatchHandle& w, u64 now) {
        if (!w.active && !ArmWatch(w, now)) return;
        DWORD bytes = 0;
        if (!GetOverlappedResult(w.dir, &w.overlapped, &bytes, FALSE)) {
            const DWORD err = GetLastError();
            if (err == ERROR_IO_INCOMPLETE) return;
            w.active = false;
            if (err == ERROR_NOTIFY_ENUM_DIR) {
                internal::RescanWatchedRoot(w.root_utf8, now, w.known_files, pending);
                (void)ArmWatch(w, now);
            }
            return;
        }
        w.active = false;
        const usize count = std::min<usize>(static_cast<usize>(bytes), w.buffer.size());
        const usize before = pending.size();
        if (count == 0u ||
            !internal::ParseWin32NotifyBuffer(std::span<const u8>{w.buffer.data(), count}, now, pending)) {
            pending.resize(before);
            internal::RescanWatchedRoot(w.root_utf8, now, w.known_files, pending);
        } else {
            SyncKnownFilesFromRange(w.known_files, std::span<const io::FileChangeEvent>{pending}.subspan(before));
        }
        (void)ArmWatch(w, now);
    }

    std::vector<io::FileChangeEvent> PollChanges() {
        const u64 now = NowNs();
        for (auto& w : watches) {
            PollWatch(*w, now);
        }
        if (pending.empty() || WithinDebounceWindow(debounce_ns, last_poll_ns, now)) return {};
        last_poll_ns = now;
        std::vector<io::FileChangeEvent> out;
        out.swap(pending);
        DeduplicateEvents(out);
        return out;
    }

    void Stop() {
        for (auto& w : watches) {
            CancelAndClose(*w);
        }
        watches.clear();
        pending.clear();
        last_poll_ns = 0u;
    }
};

StrView FileWatcher::BackendName() noexcept {
    return "win32";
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

    explicit Impl(u64 debounce_ms) : debounce_ns(SaturatingDebounceNs(debounce_ms)) {}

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
            out.insert_or_assign(GenericPathToUtf8(it->path().lexically_relative(root)),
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
        const u64 now = NowNs();
        if (debounce_ns > 0u && last_poll_ns > 0u && now >= last_poll_ns && (now - last_poll_ns) < debounce_ns) {
            return {};
        }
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
        DeduplicateEvents(events);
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
    m_impl->debounce_ns = SaturatingDebounceNs(debounce_ms);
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
    entry.key = GenericPathToUtf8(canon_ec ? root.lexically_normal() : canonical);
    Impl::ScanSnapshot(entry.root, entry.snapshot);

    const auto existing = std::ranges::find(m_impl->roots, entry.key, &Impl::WatchedRoot::key);
    if (existing != m_impl->roots.end()) {
        *existing = std::move(entry);
    } else {
        m_impl->roots.push_back(std::move(entry));
    }
    m_impl->last_poll_ns = NowNs();
    return true;
}

std::vector<io::FileChangeEvent> PollFileWatcher::PollChanges() {
    std::vector<io::FileChangeEvent> events;
    if (m_impl->roots.empty()) return events;

    const u64 now = NowNs();
    if (WithinDebounceWindow(m_impl->debounce_ns, m_impl->last_poll_ns, now)) return events;
    m_impl->last_poll_ns = now;

    for (auto& root : m_impl->roots) {
        if (!Impl::ScanSnapshot(root.root, root.scratch)) continue;
        CollectRootDiff(root.root, root.snapshot, root.scratch, now, m_impl->path_mode, events);
        root.snapshot.swap(root.scratch);
    }

    std::ranges::sort(events, EventLess);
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
