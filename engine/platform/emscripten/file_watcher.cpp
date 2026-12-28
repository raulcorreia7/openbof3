#include <engine/platform/watch/file_watcher.hpp>

namespace platform {

struct FileWatcher::Impl {};

StrView FileWatcher::BackendName() noexcept {
    return "emscripten";
}

FileWatcher::FileWatcher(u64 /*debounce_ms*/) : m_impl(std::make_unique<Impl>()) {}
FileWatcher::~FileWatcher() = default;

bool FileWatcher::WatchDirectory(StrView /*directory*/) {
    return false;
}

std::vector<io::FileChangeEvent> FileWatcher::PollChanges() {
    return {};
}

void FileWatcher::Stop() {}

} // namespace platform
