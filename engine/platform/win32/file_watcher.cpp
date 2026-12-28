#include <engine/core/utf8.hpp>
#include <engine/platform/watch/file_watcher.hpp>
#include <engine/platform/watch/watcher_support.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace platform {

using core::PathFromUtf8;
using core::PathToUtf8;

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

    explicit Impl(u64 debounce_ms) : debounce_ns(internal::SaturatingDebounceNs(debounce_ms)) {}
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
            if (!internal::IsSafeRelativePath(rel)) continue;
            out.push_back(internal::GenericPathToUtf8(rel));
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
        const u64 now = internal::NowNs();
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
        const u64 now = internal::NowNs();
        for (auto& w : watches) {
            PollWatch(*w, now);
        }
        if (pending.empty() || internal::WithinDebounceWindow(debounce_ns, last_poll_ns, now)) return {};
        last_poll_ns = now;
        std::vector<io::FileChangeEvent> out;
        out.swap(pending);
        internal::DeduplicateEvents(out);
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
