#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <chrono>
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

std::filesystem::path PathFromUtf8Local(StrView text) {
    const std::u8string u8s(reinterpret_cast<const char8_t*>(text.data()), text.size());
    return {u8s};
}

Str GenericPathToUtf8(const std::filesystem::path& path) {
    const auto u8s = path.generic_u8string();
    return {reinterpret_cast<const char*>(u8s.data()), u8s.size()};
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

#if defined(__linux__)

struct FileWatcher::Impl {
    static constexpr u32 kWatchMask =
        IN_MODIFY | IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_CREATE | IN_DELETE | IN_DELETE_SELF;
    static constexpr usize kReadBufBytes = 8192u;

    int fd = -1;
    u64 debounce_ns = 0u;
    u64 last_poll_ns = 0u;
    ankerl::unordered_dense::map<int, Str> wd_to_rel;
    ankerl::unordered_dense::map<int, std::filesystem::path> wd_to_abs;
    std::vector<io::FileChangeEvent> pending;

    explicit Impl(u64 debounce_ms) : debounce_ns(SaturatingDebounceNs(debounce_ms)) {}

    ~Impl() { Stop(); }

    void AddWatchTree(const std::filesystem::path& abs_dir, const std::filesystem::path& root_dir) {
        if (fd < 0) return;
        std::error_code ec;
        const Str abs_str = GenericPathToUtf8(abs_dir);
        const int wd = inotify_add_watch(fd, abs_str.c_str(), kWatchMask);
        if (wd >= 0) {
            const auto rel = abs_dir.lexically_relative(root_dir);
            Str rel_str = (rel.empty() || rel == ".") ? Str{} : GenericPathToUtf8(rel);
            wd_to_rel.insert_or_assign(wd, std::move(rel_str));
            wd_to_abs.insert_or_assign(wd, abs_dir);
        }
        for (std::filesystem::directory_iterator
                 it(abs_dir, std::filesystem::directory_options::skip_permission_denied, ec),
             end;
             it != end; it.increment(ec)) {
            if (ec) break;
            const auto st = it->symlink_status(ec);
            if (!ec && !std::filesystem::is_symlink(st) && std::filesystem::is_directory(st)) {
                AddWatchTree(it->path(), root_dir);
            }
        }
    }

    bool WatchDirectory(StrView directory) {
        if (directory.empty()) return false;
        const auto root = PathFromUtf8Local(directory);
        std::error_code ec;
        if (!std::filesystem::is_directory(root, ec) || ec) return false;
        if (fd < 0) {
            fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
            if (fd < 0) return false;
        }
        AddWatchTree(root, root);
        return true;
    }

    void DrainKernelQueue(u64 now) {
        if (fd < 0) return;
        alignas(inotify_event) char buf[kReadBufBytes];
        for (;;) {
            const ssize_t n = ::read(fd, buf, sizeof(buf));
            if (n <= 0) break;
            ssize_t offset = 0;
            while (offset < n) {
                inotify_event ev{};
                std::memcpy(&ev, buf + offset, sizeof(ev));
                const char* name_ptr = buf + offset + sizeof(inotify_event);
                const StrView name = ev.len > 0u ? StrView{name_ptr, ::strnlen(name_ptr, ev.len)} : StrView{};
                offset += static_cast<ssize_t>(sizeof(inotify_event) + ev.len);
                if (name.empty()) continue;

                const auto rel_it = wd_to_rel.find(ev.wd);
                if (rel_it == wd_to_rel.end()) continue;
                Str rel_path = rel_it->second.empty() ? Str{name} : (rel_it->second + "/" + Str{name});
                const bool is_dir = (ev.mask & IN_ISDIR) != 0u;
                const bool removed = (ev.mask & (IN_DELETE | IN_MOVED_FROM)) != 0u;

                if (is_dir && !removed) {
                    const auto abs_it = wd_to_abs.find(ev.wd);
                    if (abs_it != wd_to_abs.end()) {
                        const auto child_abs = abs_it->second / PathFromUtf8Local(name);
                        const auto root_guess = rel_it->second.empty() ? abs_it->second : abs_it->second.parent_path();
                        AddWatchTree(child_abs, root_guess);
                    }
                    continue;
                }
                if (!is_dir) {
                    pending.push_back(io::FileChangeEvent{rel_path, now, io::ClassifyWatchedPath(rel_path), removed});
                }
            }
        }
    }

    std::vector<io::FileChangeEvent> PollChanges() {
        const u64 now = NowNs();
        DrainKernelQueue(now);
        if (pending.empty()) return {};
        if (debounce_ns > 0u && last_poll_ns > 0u && now >= last_poll_ns && (now - last_poll_ns) < debounce_ns) {
            return {};
        }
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
        wd_to_rel.clear();
        wd_to_abs.clear();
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

    struct WatchHandle {
        HANDLE dir = INVALID_HANDLE_VALUE;
        HANDLE event = nullptr;
        OVERLAPPED overlapped{};
        std::vector<u8> buffer;
        bool active = false;
    };

    u64 debounce_ns = 0u;
    u64 last_poll_ns = 0u;
    std::vector<WatchHandle> watches;
    std::vector<io::FileChangeEvent> pending;

    explicit Impl(u64 debounce_ms) : debounce_ns(SaturatingDebounceNs(debounce_ms)) {}
    ~Impl() { Stop(); }

    void ArmWatch(WatchHandle& w) {
        ResetEvent(w.event);
        w.overlapped = OVERLAPPED{};
        w.overlapped.hEvent = w.event;
        DWORD bytes = 0;
        w.active = ReadDirectoryChangesW(w.dir, w.buffer.data(), static_cast<DWORD>(w.buffer.size()), TRUE,
                                         kNotifyFilter, &bytes, &w.overlapped, nullptr) != 0;
    }

    bool WatchDirectory(StrView directory) {
        if (directory.empty()) return false;
        const auto root = PathFromUtf8Local(directory);
        std::error_code ec;
        if (!std::filesystem::is_directory(root, ec) || ec) return false;
        WatchHandle w{};
        w.dir = CreateFileW(root.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (w.dir == INVALID_HANDLE_VALUE) return false;
        w.event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        w.buffer.resize(kBufBytes);
        ArmWatch(w);
        watches.push_back(std::move(w));
        return true;
    }

    std::vector<io::FileChangeEvent> PollChanges() {
        const u64 now = NowNs();
        for (auto& w : watches) {
            if (!w.active) continue;
            DWORD bytes = 0;
            if (!GetOverlappedResult(w.dir, &w.overlapped, &bytes, FALSE)) continue;
            usize offset = 0u;
            while (offset < bytes) {
                const auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(w.buffer.data() + offset);
                const std::wstring wname(info->FileName, info->FileNameLength / sizeof(wchar_t));
                const Str rel = GenericPathToUtf8(std::filesystem::path(wname));
                const bool removed =
                    info->Action == FILE_ACTION_REMOVED || info->Action == FILE_ACTION_RENAMED_OLD_NAME;
                pending.push_back(io::FileChangeEvent{rel, now, io::ClassifyWatchedPath(rel), removed});
                if (info->NextEntryOffset == 0u) break;
                offset += info->NextEntryOffset;
            }
            ArmWatch(w);
        }
        if (pending.empty()) return {};
        if (debounce_ns > 0u && last_poll_ns > 0u && now >= last_poll_ns && (now - last_poll_ns) < debounce_ns) {
            return {};
        }
        last_poll_ns = now;
        std::vector<io::FileChangeEvent> out;
        out.swap(pending);
        DeduplicateEvents(out);
        return out;
    }

    void Stop() {
        for (auto& w : watches) {
            if (w.dir != INVALID_HANDLE_VALUE) {
                CancelIo(w.dir);
                CloseHandle(w.dir);
            }
            if (w.event != nullptr) CloseHandle(w.event);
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
        const auto root = PathFromUtf8Local(directory);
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

std::unique_ptr<io::IFileWatcher> MakeNativeFileWatcher(u64 debounce_ms) {
    return std::make_unique<FileWatcher>(debounce_ms);
}

} // namespace platform
