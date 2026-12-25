#pragma once

// Structured per-subsystem logging with runtime global and per-channel log-level filtering.
// Thread-safe, lock-free fast path on filtered messages, zero heap allocations for <= 512 B lines.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <array>

namespace core {

enum class LogLevel : u8 {
    Trace = 0,
    Debug,
    Info,
    Warn,
    Error,
    Off,
};

enum class LogChannel : u8 {
    Engine = 0,
    Rhi,
    Audio,
    Vfs,
    Mods,
    Game,
    Field,
    Battle,
    Scenario,
    HotReload,
    Count,
};

inline constexpr usize kLogChannelCount = static_cast<usize>(LogChannel::Count);

struct LogRecord {
    u64 timestamp_ns = 0;
    u64 sequence = 0;
    LogChannel channel = LogChannel::Engine;
    LogLevel level = LogLevel::Info;
    ZStrView channel_name{};
    ZStrView level_name{};
    ZStrView message{};
    cstr file = nullptr;
    u32 line = 0;
};

using StructuredLogSink = void (*)(const LogRecord& record, void* user_data);

[[nodiscard]] ZStrView LogChannelName(LogChannel channel) noexcept;
[[nodiscard]] ZStrView LogLevelName(LogLevel level) noexcept;
[[nodiscard]] Opt<LogChannel> ParseLogChannel(StrView name) noexcept;
[[nodiscard]] Opt<LogLevel> ParseLogLevel(StrView name) noexcept;

void SetStructuredLogSink(StructuredLogSink sink, void* user_data = nullptr) noexcept;
[[nodiscard]] bool SetLogFile(StrView path) noexcept;
void CloseLogFile() noexcept;

void SetLogLevel(LogLevel min_level) noexcept;
[[nodiscard]] LogLevel GetLogLevel() noexcept;

void SetChannelLogLevel(LogChannel channel, LogLevel min_level) noexcept;
void ClearChannelLogLevel(LogChannel channel) noexcept;
[[nodiscard]] Opt<LogLevel> GetChannelLogLevel(LogChannel channel) noexcept;
[[nodiscard]] LogLevel EffectiveLogLevel(LogChannel channel) noexcept;
void ResetLogLevels() noexcept;

// Parses comma/semicolon-separated runtime filter specs, e.g. "warn,hotreload=trace,battle=debug".
// Validates the entire spec before mutating runtime levels; returns false on unknown token.
[[nodiscard]] bool ApplyLogFilter(StrView spec) noexcept;

[[nodiscard]] bool ShouldLog(LogChannel channel, LogLevel level) noexcept;

void LogEmit(LogChannel channel, LogLevel level, StrView message, cstr file = nullptr, u32 line = 0) noexcept;
void LogMessage(LogLevel level, ZStrView category, StrView message) noexcept;

} // namespace core

#define ENGINE_LOG(channel, level, message)                                                                            \
    do {                                                                                                               \
        if (::core::ShouldLog((channel), (level))) {                                                                   \
            ::core::LogEmit((channel), (level), (message), __FILE__, static_cast<::core::u32>(__LINE__));              \
        }                                                                                                              \
    } while (false)

#define ENGINE_LOG_CH_TRACE(channel, message) ENGINE_LOG((channel), ::core::LogLevel::Trace, (message))
#define ENGINE_LOG_CH_DEBUG(channel, message) ENGINE_LOG((channel), ::core::LogLevel::Debug, (message))
#define ENGINE_LOG_CH_INFO(channel, message) ENGINE_LOG((channel), ::core::LogLevel::Info, (message))
#define ENGINE_LOG_CH_WARN(channel, message) ENGINE_LOG((channel), ::core::LogLevel::Warn, (message))
#define ENGINE_LOG_CH_ERROR(channel, message) ENGINE_LOG((channel), ::core::LogLevel::Error, (message))

#define ENGINE_LOG_TRACE(category, message) ::core::LogMessage(::core::LogLevel::Trace, (category), (message))
#define ENGINE_LOG_DEBUG(category, message) ::core::LogMessage(::core::LogLevel::Debug, (category), (message))
#define ENGINE_LOG_INFO(category, message) ::core::LogMessage(::core::LogLevel::Info, (category), (message))
#define ENGINE_LOG_WARN(category, message) ::core::LogMessage(::core::LogLevel::Warn, (category), (message))
#define ENGINE_LOG_ERROR(category, message) ::core::LogMessage(::core::LogLevel::Error, (category), (message))
