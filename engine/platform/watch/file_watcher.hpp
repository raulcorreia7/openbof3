#pragma once

#include <engine/core/memory/heap_box.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <memory>
#include <span>
#include <vector>

namespace platform {

using core::i64;
using core::Str;
using core::StrView;
using core::u64;
using core::u8;

inline constexpr u64 kDefaultFileWatcherDebounceMs = 50u;

// Zero-dependency OS-native recursive file watcher:
// inotify on Linux, ReadDirectoryChangesW on Win32, polling fallback elsewhere.
class FileWatcher final : public io::IFileWatcher {
public:
    explicit FileWatcher(u64 debounce_ms = kDefaultFileWatcherDebounceMs);
    ~FileWatcher() override;

    FileWatcher(const FileWatcher&) = delete;
    FileWatcher& operator=(const FileWatcher&) = delete;

    bool WatchDirectory(StrView directory) override;
    [[nodiscard]] std::vector<io::FileChangeEvent> PollChanges() override;
    void Stop() override;

    [[nodiscard]] static StrView BackendName() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// Portable recursive directory polling watcher implementing io::IFileWatcher for mod/asset hot reload.
class PollFileWatcher final : public io::IFileWatcher {
public:
    enum class PathMode : u8 { Relative, Full };

    PollFileWatcher();
    explicit PollFileWatcher(u64 debounce_ms, PathMode path_mode = PathMode::Full);
    ~PollFileWatcher() override;

    PollFileWatcher(const PollFileWatcher&) = delete;
    PollFileWatcher& operator=(const PollFileWatcher&) = delete;

    bool WatchDirectory(StrView directory) override;
    [[nodiscard]] std::vector<io::FileChangeEvent> PollChanges() override;
    void Stop() override;

private:
    struct Impl;
    core::HeapBox<Impl> m_impl;
};

[[nodiscard]] std::unique_ptr<io::IFileWatcher> MakeNativeFileWatcher(u64 debounce_ms = kDefaultFileWatcherDebounceMs);
[[nodiscard]] std::unique_ptr<io::IFileWatcher> MakePollingFileWatcher(u64 debounce_ms = kDefaultFileWatcherDebounceMs);
[[nodiscard]] std::unique_ptr<io::IFileWatcher> OpenDirectoryWatcher(StrView directory,
                                                                     u64 debounce_ms = kDefaultFileWatcherDebounceMs);

namespace internal {
// Parses a Win32 ReadDirectoryChangesW FILE_NOTIFY_INFORMATION buffer with strict bounds checks.
// Returns false if any record header, FileNameLength, or NextEntryOffset is truncated or out of bounds.
[[nodiscard]] bool ParseWin32NotifyBuffer(std::span<const u8> buffer, u64 now_ns,
                                          std::vector<io::FileChangeEvent>& out_events);

// Rescans a watched directory root after notification buffer overflow (e.g. ERROR_NOTIFY_ENUM_DIR),
// emitting modification events for existing regular files and removal events for vanished files.
void RescanWatchedRoot(StrView root_dir, u64 now_ns, std::vector<Str>& known_files,
                       std::vector<io::FileChangeEvent>& out_events);
} // namespace internal

} // namespace platform
