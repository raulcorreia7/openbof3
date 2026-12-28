#include <engine/core/log/log.hpp>
#include <engine/core/raii/unique_resource.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>

// Reuse canonical level/channel names, parsers, filter logic, and level atomics.
#if !defined(__EMSCRIPTEN__)
  #define __EMSCRIPTEN__ 1
  #include "filter.cpp"
  #undef __EMSCRIPTEN__
#else
  #include "filter.cpp"
#endif

namespace core {

namespace {

struct LogSinkState {
    std::atomic<u64> log_sequence{0};
    std::mutex sink_mutex;
    StructuredLogSink structured_sink = nullptr;
    void* structured_sink_ud = nullptr;
    struct FileCloser {
        void operator()(std::FILE* f) const noexcept {
            if (f != nullptr) std::fclose(f);
        }
    };
    raii::UniqueResource<std::FILE*, FileCloser> log_file{};
};

LogSinkState& GetLogSinkState() noexcept {
    static LogSinkState state{};
    return state;
}

[[nodiscard]] u64 monotonic_now_ns() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

constexpr usize kLogBufferBytes = 512u;

void emit_line(LogChannel channel, LogLevel level, ZStrView category, StrView message, cstr file, u32 line) noexcept {
    std::array<char, kLogBufferBytes> buf{};
    const usize len = message.size() < buf.size() - 1 ? message.size() : buf.size() - 1;
    for (usize i = 0; i < len; ++i) buf[i] = message[i];
    buf[len] = '\0';

    const ZStrView ch_name = LogChannelName(channel);
    const ZStrView lvl_name = LogLevelName(level);
    const ZStrView cat = category.empty() ? ch_name : category;
    LogSinkState& state = GetLogSinkState();
    const u64 seq = state.log_sequence.fetch_add(1, std::memory_order_relaxed);

    std::lock_guard lock(state.sink_mutex);
    if (state.structured_sink != nullptr) {
        const LogRecord rec{monotonic_now_ns(),        seq,  channel, level, ch_name, lvl_name,
                            ZStrView{buf.data(), len}, file, line};
        state.structured_sink(rec, state.structured_sink_ud);
    }
    std::fprintf(stderr, "[%.*s] [%.*s] %.*s\n", static_cast<int>(lvl_name.size()), lvl_name.data(),
                 static_cast<int>(cat.size()), cat.data(), static_cast<int>(len), buf.data());
    if (state.log_file) {
        std::fprintf(state.log_file.Get(), "[%.*s] [%.*s] %.*s\n", static_cast<int>(lvl_name.size()), lvl_name.data(),
                     static_cast<int>(cat.size()), cat.data(), static_cast<int>(len), buf.data());
        std::fflush(state.log_file.Get());
    }
}

} // namespace

void SetStructuredLogSink(StructuredLogSink sink, void* user_data) noexcept {
    LogSinkState& state = GetLogSinkState();
    std::lock_guard lock(state.sink_mutex);
    state.structured_sink = sink;
    state.structured_sink_ud = sink != nullptr ? user_data : nullptr;
}

bool SetLogFile(StrView path) noexcept {
    LogSinkState& state = GetLogSinkState();
    std::lock_guard lock(state.sink_mutex);
    state.log_file.Reset();
    if (path.empty()) return true;
    const Str path_str(path);
    std::FILE* f = std::fopen(path_str.c_str(), "ab");
    if (f == nullptr) return false;
    state.log_file = raii::MakeUniqueResource(f, LogSinkState::FileCloser{});
    return true;
}

void CloseLogFile() noexcept {
    LogSinkState& state = GetLogSinkState();
    std::lock_guard lock(state.sink_mutex);
    state.log_file.Reset();
}

void LogEmit(LogChannel channel, LogLevel level, StrView message, cstr file, u32 line) noexcept {
    if (!ShouldLog(channel, level)) return;
    emit_line(channel, level, ZStrView{}, message, file, line);
}

void LogMessage(LogLevel level, ZStrView category, StrView message) noexcept {
    const auto parsed = ParseLogChannel(category.View());
    const LogChannel channel = parsed.value_or(LogChannel::Engine);
    if (!ShouldLog(channel, level)) return;
    emit_line(channel, level, category, message, nullptr, 0);
}

} // namespace core
