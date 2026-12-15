#pragma once

// Structured per-subsystem logging with runtime global and per-channel log-level filtering.
// Thread-safe, lock-free fast path on filtered messages, zero heap allocations for <= 512 B lines.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>

namespace engine::core {

using namespace engine::types;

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

using LogSink = void (*)(LogLevel level, ZStrView category, ZStrView message);
using StructuredLogSink = void (*)(const LogRecord& record, void* user_data);

[[nodiscard]] ZStrView log_channel_name(LogChannel channel) noexcept;
[[nodiscard]] ZStrView log_level_name(LogLevel level) noexcept;
[[nodiscard]] Opt<LogChannel> parse_log_channel(StrView name) noexcept;
[[nodiscard]] Opt<LogLevel> parse_log_level(StrView name) noexcept;

void set_log_sink(LogSink sink) noexcept;
void set_structured_log_sink(StructuredLogSink sink, void* user_data = nullptr) noexcept;
[[nodiscard]] bool set_log_file(StrView path) noexcept;
void close_log_file() noexcept;

void set_log_level(LogLevel min_level) noexcept;
[[nodiscard]] LogLevel get_log_level() noexcept;

void set_channel_log_level(LogChannel channel, LogLevel min_level) noexcept;
void clear_channel_log_level(LogChannel channel) noexcept;
[[nodiscard]] Opt<LogLevel> get_channel_log_level(LogChannel channel) noexcept;
[[nodiscard]] LogLevel effective_log_level(LogChannel channel) noexcept;
void reset_log_levels() noexcept;

// Parses comma/semicolon-separated runtime filter specs, e.g. "warn,hotreload=trace,battle=debug".
// Validates the entire spec before mutating runtime levels; returns false on unknown token.
[[nodiscard]] bool apply_log_filter(StrView spec) noexcept;

[[nodiscard]] bool should_log(LogChannel channel, LogLevel level) noexcept;

void log_emit(LogChannel channel, LogLevel level, StrView message, cstr file = nullptr, u32 line = 0) noexcept;
void log_message(LogLevel level, ZStrView category, StrView message) noexcept;

} // namespace engine::core

#define ENGINE_LOG(channel, level, message)                                                                            \
    do {                                                                                                               \
        if (::engine::core::should_log((channel), (level))) {                                                          \
            ::engine::core::log_emit((channel), (level), (message), __FILE__,                                          \
                                     static_cast<::engine::types::u32>(__LINE__));                                     \
        }                                                                                                              \
    } while (false)

#define ENGINE_LOG_CH_TRACE(channel, message) ENGINE_LOG((channel), ::engine::core::LogLevel::Trace, (message))
#define ENGINE_LOG_CH_DEBUG(channel, message) ENGINE_LOG((channel), ::engine::core::LogLevel::Debug, (message))
#define ENGINE_LOG_CH_INFO(channel, message) ENGINE_LOG((channel), ::engine::core::LogLevel::Info, (message))
#define ENGINE_LOG_CH_WARN(channel, message) ENGINE_LOG((channel), ::engine::core::LogLevel::Warn, (message))
#define ENGINE_LOG_CH_ERROR(channel, message) ENGINE_LOG((channel), ::engine::core::LogLevel::Error, (message))

#define ENGINE_LOG_TRACE(category, message)                                                                            \
    ::engine::core::log_message(::engine::core::LogLevel::Trace, (category), (message))
#define ENGINE_LOG_DEBUG(category, message)                                                                            \
    ::engine::core::log_message(::engine::core::LogLevel::Debug, (category), (message))
#define ENGINE_LOG_INFO(category, message)                                                                             \
    ::engine::core::log_message(::engine::core::LogLevel::Info, (category), (message))
#define ENGINE_LOG_WARN(category, message)                                                                             \
    ::engine::core::log_message(::engine::core::LogLevel::Warn, (category), (message))
#define ENGINE_LOG_ERROR(category, message)                                                                            \
    ::engine::core::log_message(::engine::core::LogLevel::Error, (category), (message))
