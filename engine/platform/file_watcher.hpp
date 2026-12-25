#pragma once

#include <engine/core/io/async_vfs.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <memory>
#include <vector>

namespace platform {

using core::Str;
using core::StrView;
using core::u64;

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

[[nodiscard]] std::unique_ptr<io::IFileWatcher> MakeNativeFileWatcher(u64 debounce_ms = kDefaultFileWatcherDebounceMs);

} // namespace platform
