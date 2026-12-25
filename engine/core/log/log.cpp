#include <engine/core/log/log.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <spdlog/logger.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>
#include <string>
#include <vector>

namespace core {

namespace {

constexpr u8 kInheritLevel = 0xFFu;

struct LogState {
    std::atomic<u8> global_level{static_cast<u8>(LogLevel::Info)};
    std::array<std::atomic<u8>, kLogChannelCount> channel_levels = {
        kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel,
        kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel,
    };

    std::atomic<u64> log_sequence{0};
    std::mutex sink_mutex;
    StructuredLogSink structured_sink = nullptr;
    void* structured_sink_ud = nullptr;
    std::atomic<bool> has_structured_sink{false};

    std::mutex spdlog_mutex;
    spdlog::sink_ptr stderr_sink;
    spdlog::sink_ptr file_sink;
    std::shared_ptr<spdlog::logger> logger;
};

LogState& GetLogState() noexcept {
    static LogState state{};
    return state;
}

spdlog::level::level_enum ToSpdlogLevel(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Trace:
        return spdlog::level::trace;
    case LogLevel::Debug:
        return spdlog::level::debug;
    case LogLevel::Info:
        return spdlog::level::info;
    case LogLevel::Warn:
        return spdlog::level::warn;
    case LogLevel::Error:
        return spdlog::level::err;
    case LogLevel::Off:
        return spdlog::level::off;
    }
    return spdlog::level::info;
}

std::shared_ptr<spdlog::logger> EnsureLoggerLocked(LogState& state) {
    if (!state.stderr_sink) {
        state.stderr_sink = std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
    }
    if (!state.logger) {
        std::vector<spdlog::sink_ptr> sinks{state.stderr_sink};
        if (state.file_sink) sinks.push_back(state.file_sink);
        state.logger = std::make_shared<spdlog::logger>("openbof", sinks.begin(), sinks.end());
        state.logger->set_level(spdlog::level::trace);
        state.logger->set_pattern("[%l] %v");
        state.logger->flush_on(spdlog::level::trace);
    }
    return state.logger;
}

[[nodiscard]] u64 MonotonicNowNs() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    return ns > 0 ? static_cast<u64>(ns) : 0u;
}

void WriteToFileAndStderr(LogState& state, const LogRecord& rec, ZStrView category_override) noexcept {
    const ZStrView cat = category_override.empty() ? rec.channel_name : category_override;
    try {
        std::shared_ptr<spdlog::logger> logger;
        {
            std::lock_guard lock(state.spdlog_mutex);
            logger = EnsureLoggerLocked(state);
        }
        if (logger) {
            logger->log(ToSpdlogLevel(rec.level), "[{}] {}", cat.View(), rec.message.View());
        }
    } catch (...) {
        std::fprintf(stderr, "[%.*s] [%.*s] %.*s\n", static_cast<int>(rec.level_name.size()), rec.level_name.data(),
                     static_cast<int>(cat.size()), cat.data(), static_cast<int>(rec.message.size()),
                     rec.message.data());
    }
}

void DispatchRecord(LogChannel channel, LogLevel level, ZStrView category_override, ZStrView zmsg, cstr file,
                    u32 line) noexcept {
    LogState& state = GetLogState();
    const LogRecord rec{
        MonotonicNowNs(),
        state.log_sequence.fetch_add(1, std::memory_order_relaxed) + 1u,
        channel,
        level,
        LogChannelName(channel),
        LogLevelName(level),
        zmsg,
        file,
        line,
    };

    if (state.has_structured_sink.load(std::memory_order_acquire)) {
        StructuredLogSink sink = nullptr;
        void* ud = nullptr;
        {
            std::lock_guard lock(state.sink_mutex);
            sink = state.structured_sink;
            ud = state.structured_sink_ud;
        }
        if (sink != nullptr) {
            sink(rec, ud);
            return;
        }
    }

    WriteToFileAndStderr(state, rec, category_override);
}

constexpr usize kLogStackBufferBytes = 512u;

void EmitWithBuffer(LogChannel channel, LogLevel level, ZStrView category_override, StrView message, cstr file,
                    u32 line) noexcept {
    SmallStr<kLogStackBufferBytes> stack_buf{};
    if (stack_buf.Assign(message)) {
        DispatchRecord(channel, level, category_override, stack_buf.Zview(), file, line);
        return;
    }
    try {
        std::string heap_buf(message);
        DispatchRecord(channel, level, category_override, ZStrView{heap_buf}, file, line);
    } catch (...) {
        std::fputs("[ERROR] [engine] log heap allocation failed\n", stderr);
    }
}

} // namespace

void SetStructuredLogSink(StructuredLogSink sink, void* user_data) noexcept {
    LogState& state = GetLogState();
    std::lock_guard lock(state.sink_mutex);
    state.structured_sink = sink;
    state.structured_sink_ud = sink != nullptr ? user_data : nullptr;
    state.has_structured_sink.store(sink != nullptr, std::memory_order_release);
}

bool SetLogFile(StrView path) noexcept {
    LogState& state = GetLogState();
    std::lock_guard lock(state.spdlog_mutex);
    state.file_sink.reset();
    state.logger.reset();
    if (path.empty()) return true;
    try {
        const Str path_str(path);
        state.file_sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path_str, false);
        (void)EnsureLoggerLocked(state);
        return true;
    } catch (...) {
        state.file_sink.reset();
        return false;
    }
}

void CloseLogFile() noexcept {
    LogState& state = GetLogState();
    std::lock_guard lock(state.spdlog_mutex);
    if (state.logger) state.logger->flush();
    state.file_sink.reset();
    state.logger.reset();
}

void SetLogLevel(LogLevel min_level) noexcept {
    GetLogState().global_level.store(static_cast<u8>(min_level), std::memory_order_release);
}

LogLevel GetLogLevel() noexcept {
    return static_cast<LogLevel>(GetLogState().global_level.load(std::memory_order_acquire));
}

void SetChannelLogLevel(LogChannel channel, LogLevel min_level) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        GetLogState().channel_levels[idx].store(static_cast<u8>(min_level), std::memory_order_release);
    }
}

void ClearChannelLogLevel(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        GetLogState().channel_levels[idx].store(kInheritLevel, std::memory_order_release);
    }
}

Opt<LogLevel> GetChannelLogLevel(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx >= kLogChannelCount) return std::nullopt;
    const u8 raw = GetLogState().channel_levels[idx].load(std::memory_order_acquire);
    if (raw == kInheritLevel) return std::nullopt;
    return static_cast<LogLevel>(raw);
}

LogLevel EffectiveLogLevel(LogChannel channel) noexcept {
    LogState& state = GetLogState();
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        const u8 raw = state.channel_levels[idx].load(std::memory_order_acquire);
        if (raw != kInheritLevel) {
            return static_cast<LogLevel>(raw);
        }
    }
    return static_cast<LogLevel>(state.global_level.load(std::memory_order_acquire));
}

void ResetLogLevels() noexcept {
    LogState& state = GetLogState();
    state.global_level.store(static_cast<u8>(LogLevel::Info), std::memory_order_release);
    for (auto& lvl : state.channel_levels) {
        lvl.store(kInheritLevel, std::memory_order_release);
    }
}

bool ShouldLog(LogChannel channel, LogLevel level) noexcept {
    if (level == LogLevel::Off) return false;
    const LogLevel min_level = EffectiveLogLevel(channel);
    if (min_level == LogLevel::Off) return false;
    return static_cast<u8>(level) >= static_cast<u8>(min_level);
}

void LogEmit(LogChannel channel, LogLevel level, StrView message, cstr file, u32 line) noexcept {
    if (!ShouldLog(channel, level)) return;
    EmitWithBuffer(channel, level, ZStrView{}, message, file, line);
}

void LogMessage(LogLevel level, ZStrView category, StrView message) noexcept {
    const auto parsed = ParseLogChannel(category.View());
    const LogChannel channel = parsed.value_or(LogChannel::Engine);
    if (!ShouldLog(channel, level)) return;
    EmitWithBuffer(channel, level, category, message, nullptr, 0);
}

} // namespace core
