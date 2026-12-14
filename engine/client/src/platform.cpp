#include <engine/client/platform.hpp>

#include <chrono>
#include <filesystem>

namespace engine::client {

bool HeadlessPlatform::initialize(const WindowDesc& desc) {
    size_ = UVec2{desc.width, desc.height};
    closed_ = false;
    return true;
}

void HeadlessPlatform::poll_events() {}

void HeadlessPlatform::shutdown() {
    closed_ = true;
}

bool PollFileWatcher::watch_directory(StrView directory) {
    std::error_code ec;
    const std::filesystem::path dir{Str(directory)};
    if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
        return false;
    }
    directories_.emplace_back(directory);
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const auto ft = entry.last_write_time(ec);
        if (!ec) {
            mtimes_[entry.path().string()] = static_cast<i64>(ft.time_since_epoch().count());
        }
    }
    return true;
}

std::vector<core::FileChangeEvent> PollFileWatcher::poll_changes() {
    std::vector<core::FileChangeEvent> events;
    std::error_code ec;
    const u64 now_ns = static_cast<u64>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());

    for (const Str& dir_str : directories_) {
        for (const auto& entry : std::filesystem::directory_iterator(dir_str, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const auto ft = entry.last_write_time(ec);
            if (ec) continue;
            const i64 ticks = static_cast<i64>(ft.time_since_epoch().count());
            const Str path_str = entry.path().string();
            const auto it = mtimes_.find(path_str);
            if (it == mtimes_.end() || it->second != ticks) {
                mtimes_[path_str] = ticks;
                events.push_back(core::FileChangeEvent{path_str, now_ns});
            }
        }
    }
    return events;
}

void PollFileWatcher::stop() {
    directories_.clear();
    mtimes_.clear();
}

} // namespace engine::client
