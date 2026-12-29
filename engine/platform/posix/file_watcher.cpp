#include <engine/platform/watch/file_watcher.hpp>

namespace platform {

struct FileWatcher::Impl {
    PollFileWatcher poller;
    explicit Impl(u64 debounce_ms) : poller(debounce_ms, PollFileWatcher::PathMode::Relative) {}
};

StrView FileWatcher::BackendName() noexcept {
    return "posix_poll";
}

FileWatcher::FileWatcher(u64 debounce_ms) : m_impl(std::make_unique<Impl>(debounce_ms)) {}
FileWatcher::~FileWatcher() = default;

bool FileWatcher::WatchDirectory(StrView directory) {
    return m_impl->poller.WatchDirectory(directory);
}

std::vector<io::FileChangeEvent> FileWatcher::PollChanges() {
    return m_impl->poller.PollChanges();
}

void FileWatcher::Stop() {
    m_impl->poller.Stop();
}

} // namespace platform
