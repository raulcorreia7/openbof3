#include <engine/core/log/log.hpp>
#include <engine/core/raii/unique_resource.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>

namespace core {

namespace {

constexpr u8 kInheritLevel = 0xFFu;

constexpr std::array<ZStrView, kLogChannelCount> kChannelNames = {
    ZStrView{"engine"}, ZStrView{"rhi"},   ZStrView{"audio"},  ZStrView{"vfs"},      ZStrView{"mods"},
    ZStrView{"game"},   ZStrView{"field"}, ZStrView{"battle"}, ZStrView{"scenario"}, ZStrView{"hotreload"},
};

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
    struct FileCloser {
        void operator()(std::FILE* f) const noexcept {
            if (f != nullptr) std::fclose(f);
        }
    };
    raii::UniqueResource<std::FILE*, FileCloser> log_file{};
};

LogState& GetLogState() noexcept {
    static LogState state{};
    return state;
}

[[nodiscard]] bool ascii_iequals(StrView a, StrView b) noexcept {
    if (a.size() != b.size()) return false;
    for (usize i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

[[nodiscard]] StrView trim_ascii(StrView sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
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
    LogState& state = GetLogState();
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

bool parse_filter_token(StrView token, Opt<LogLevel>& next_global,
                        std::array<Opt<LogLevel>, kLogChannelCount>& next_channels) noexcept {
    const usize eq = token.find('=');
    if (eq == StrView::npos) {
        const auto lvl = ParseLogLevel(token);
        if (!lvl) return false;
        next_global = *lvl;
        return true;
    }
    const StrView key = trim_ascii(token.substr(0, eq));
    const StrView val = trim_ascii(token.substr(eq + 1));
    const auto lvl = ParseLogLevel(val);
    if (!lvl) return false;
    if (ascii_iequals(key, "all") || key == "*") {
        next_global = *lvl;
        return true;
    }
    const auto ch = ParseLogChannel(key);
    if (!ch) return false;
    next_channels[static_cast<usize>(*ch)] = *lvl;
    return true;
}

} // namespace

ZStrView LogChannelName(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    return idx < kLogChannelCount ? kChannelNames[idx] : ZStrView{"engine"};
}

ZStrView LogLevelName(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Trace:
        return ZStrView{"trace"};
    case LogLevel::Debug:
        return ZStrView{"debug"};
    case LogLevel::Info:
        return ZStrView{"info"};
    case LogLevel::Warn:
        return ZStrView{"warn"};
    case LogLevel::Error:
        return ZStrView{"error"};
    case LogLevel::Off:
        return ZStrView{"off"};
    }
    return ZStrView{"info"};
}

Opt<LogChannel> ParseLogChannel(StrView name) noexcept {
    const StrView trimmed = trim_ascii(name);
    for (usize i = 0; i < kLogChannelCount; ++i) {
        if (ascii_iequals(trimmed, kChannelNames[i].View())) {
            return static_cast<LogChannel>(i);
        }
    }
    return std::nullopt;
}

Opt<LogLevel> ParseLogLevel(StrView name) noexcept {
    const StrView trimmed = trim_ascii(name);
    if (ascii_iequals(trimmed, "trace")) return LogLevel::Trace;
    if (ascii_iequals(trimmed, "debug")) return LogLevel::Debug;
    if (ascii_iequals(trimmed, "info")) return LogLevel::Info;
    if (ascii_iequals(trimmed, "warn") || ascii_iequals(trimmed, "warning")) return LogLevel::Warn;
    if (ascii_iequals(trimmed, "error")) return LogLevel::Error;
    if (ascii_iequals(trimmed, "off") || ascii_iequals(trimmed, "none")) return LogLevel::Off;
    return std::nullopt;
}

void set_structured_log_sink(StructuredLogSink sink, void* user_data) noexcept {
    LogState& state = GetLogState();
    std::lock_guard lock(state.sink_mutex);
    state.structured_sink = sink;
    state.structured_sink_ud = sink != nullptr ? user_data : nullptr;
}

bool set_log_file(StrView path) noexcept {
    LogState& state = GetLogState();
    std::lock_guard lock(state.sink_mutex);
    state.log_file.Reset();
    if (path.empty()) return true;
    const Str path_str(path);
    std::FILE* f = std::fopen(path_str.c_str(), "ab");
    if (f == nullptr) return false;
    state.log_file = raii::MakeUniqueResource(f, LogState::FileCloser{});
    return true;
}

void close_log_file() noexcept {
    LogState& state = GetLogState();
    std::lock_guard lock(state.sink_mutex);
    state.log_file.Reset();
}

void SetLogLevel(LogLevel min_level) noexcept {
    GetLogState().global_level.store(static_cast<u8>(min_level), std::memory_order_release);
}

LogLevel GetLogLevel() noexcept {
    return static_cast<LogLevel>(GetLogState().global_level.load(std::memory_order_acquire));
}

void set_channel_log_level(LogChannel channel, LogLevel min_level) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        GetLogState().channel_levels[idx].store(static_cast<u8>(min_level), std::memory_order_release);
    }
}

void clear_channel_log_level(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        GetLogState().channel_levels[idx].store(kInheritLevel, std::memory_order_release);
    }
}

Opt<LogLevel> get_channel_log_level(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx >= kLogChannelCount) return std::nullopt;
    const u8 raw = GetLogState().channel_levels[idx].load(std::memory_order_acquire);
    if (raw == kInheritLevel) return std::nullopt;
    return static_cast<LogLevel>(raw);
}

LogLevel effective_log_level(LogChannel channel) noexcept {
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

void reset_log_levels() noexcept {
    LogState& state = GetLogState();
    state.global_level.store(static_cast<u8>(LogLevel::Info), std::memory_order_release);
    for (auto& lvl : state.channel_levels) {
        lvl.store(kInheritLevel, std::memory_order_release);
    }
}

bool apply_log_filter(StrView spec) noexcept {
    const StrView trimmed = trim_ascii(spec);
    if (trimmed.empty()) return false;

    Opt<LogLevel> next_global{};
    std::array<Opt<LogLevel>, kLogChannelCount> next_channels{};

    usize pos = 0;
    bool parsed_any = false;
    while (pos <= trimmed.size()) {
        usize end = trimmed.find_first_of(",;", pos);
        if (end == StrView::npos) end = trimmed.size();
        const StrView token = trim_ascii(trimmed.substr(pos, end - pos));
        if (!token.empty()) {
            parsed_any = true;
            if (!parse_filter_token(token, next_global, next_channels)) return false;
        }
        if (end == trimmed.size()) break;
        pos = end + 1;
    }

    if (!parsed_any) return false;
    if (next_global) SetLogLevel(*next_global);
    for (usize i = 0; i < kLogChannelCount; ++i) {
        if (next_channels[i]) set_channel_log_level(static_cast<LogChannel>(i), *next_channels[i]);
    }
    return true;
}

bool ShouldLog(LogChannel channel, LogLevel level) noexcept {
    if (level == LogLevel::Off) return false;
    const LogLevel min_level = effective_log_level(channel);
    if (min_level == LogLevel::Off) return false;
    return static_cast<u8>(level) >= static_cast<u8>(min_level);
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
