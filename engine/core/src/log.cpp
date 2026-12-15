#include <engine/core/log.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>

namespace engine::core {

namespace {

constexpr u8 kInheritLevel = 0xFFu;

constexpr std::array<ZStrView, kLogChannelCount> kChannelNames = {
    ZStrView{"engine"}, ZStrView{"rhi"},   ZStrView{"audio"},  ZStrView{"vfs"},      ZStrView{"mods"},
    ZStrView{"game"},   ZStrView{"field"}, ZStrView{"battle"}, ZStrView{"scenario"}, ZStrView{"hotreload"},
};

std::atomic<u8> g_global_level{static_cast<u8>(LogLevel::Info)};
std::array<std::atomic<u8>, kLogChannelCount> g_channel_levels = {
    kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel,
    kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel,
};

std::atomic<u64> g_log_sequence{0};
std::atomic<LogSink> g_legacy_sink{nullptr};
std::mutex g_sink_mutex;
StructuredLogSink g_structured_sink = nullptr;
void* g_structured_sink_ud = nullptr;
std::atomic<bool> g_has_structured_sink{false};

std::mutex g_file_mutex;
std::FILE* g_log_file = nullptr;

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
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    return ns > 0 ? static_cast<u64>(ns) : 0u;
}

void write_to_file_and_stderr(const LogRecord& rec, ZStrView category_override) noexcept {
    const ZStrView cat = category_override.empty() ? rec.channel_name : category_override;
    {
        std::lock_guard lock(g_file_mutex);
        if (g_log_file != nullptr) {
            std::fprintf(g_log_file, "[%.*s] [%.*s] %.*s\n", static_cast<int>(rec.level_name.size()),
                         rec.level_name.data(), static_cast<int>(cat.size()), cat.data(),
                         static_cast<int>(rec.message.size()), rec.message.data());
            std::fflush(g_log_file);
        }
    }
    std::fprintf(stderr, "[%.*s] [%.*s] %.*s\n", static_cast<int>(rec.level_name.size()), rec.level_name.data(),
                 static_cast<int>(cat.size()), cat.data(), static_cast<int>(rec.message.size()), rec.message.data());
}

void dispatch_record(LogChannel channel, LogLevel level, ZStrView category_override, ZStrView zmsg, cstr file,
                     u32 line) noexcept {
    const LogRecord rec{
        monotonic_now_ns(),
        g_log_sequence.fetch_add(1, std::memory_order_relaxed) + 1u,
        channel,
        level,
        log_channel_name(channel),
        log_level_name(level),
        zmsg,
        file,
        line,
    };

    if (g_has_structured_sink.load(std::memory_order_acquire)) {
        StructuredLogSink sink = nullptr;
        void* ud = nullptr;
        {
            std::lock_guard lock(g_sink_mutex);
            sink = g_structured_sink;
            ud = g_structured_sink_ud;
        }
        if (sink != nullptr) {
            sink(rec, ud);
            return;
        }
    }

    const LogSink legacy = g_legacy_sink.load(std::memory_order_acquire);
    if (legacy != nullptr) {
        const ZStrView cat = category_override.empty() ? rec.channel_name : category_override;
        legacy(level, cat, zmsg);
        return;
    }

    write_to_file_and_stderr(rec, category_override);
}

void emit_with_buffer(LogChannel channel, LogLevel level, ZStrView category_override, StrView message, cstr file,
                      u32 line) noexcept {
    SmallStr<512> stack_buf{};
    if (stack_buf.assign(message)) {
        dispatch_record(channel, level, category_override, stack_buf.zview(), file, line);
        return;
    }
    try {
        std::string heap_buf(message);
        dispatch_record(channel, level, category_override, ZStrView{heap_buf}, file, line);
    } catch (...) {
        std::fputs("[ERROR] [engine] log heap allocation failed\n", stderr);
    }
}

} // namespace

ZStrView log_channel_name(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        return kChannelNames[idx];
    }
    return kChannelNames[0];
}

ZStrView log_level_name(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Trace:
        return ZStrView{"TRACE"};
    case LogLevel::Debug:
        return ZStrView{"DEBUG"};
    case LogLevel::Info:
        return ZStrView{"INFO"};
    case LogLevel::Warn:
        return ZStrView{"WARN"};
    case LogLevel::Error:
        return ZStrView{"ERROR"};
    case LogLevel::Off:
        return ZStrView{"OFF"};
    }
    return ZStrView{"INFO"};
}

Opt<LogChannel> parse_log_channel(StrView name) noexcept {
    const StrView trimmed = trim_ascii(name);
    for (usize i = 0; i < kLogChannelCount; ++i) {
        if (ascii_iequals(trimmed, kChannelNames[i].view())) {
            return static_cast<LogChannel>(i);
        }
    }
    return std::nullopt;
}

Opt<LogLevel> parse_log_level(StrView name) noexcept {
    const StrView trimmed = trim_ascii(name);
    if (ascii_iequals(trimmed, "trace")) return LogLevel::Trace;
    if (ascii_iequals(trimmed, "debug")) return LogLevel::Debug;
    if (ascii_iequals(trimmed, "info")) return LogLevel::Info;
    if (ascii_iequals(trimmed, "warn") || ascii_iequals(trimmed, "warning")) return LogLevel::Warn;
    if (ascii_iequals(trimmed, "error")) return LogLevel::Error;
    if (ascii_iequals(trimmed, "off") || ascii_iequals(trimmed, "none")) return LogLevel::Off;
    return std::nullopt;
}

void set_log_sink(LogSink sink) noexcept {
    g_legacy_sink.store(sink, std::memory_order_release);
}

void set_structured_log_sink(StructuredLogSink sink, void* user_data) noexcept {
    std::lock_guard lock(g_sink_mutex);
    g_structured_sink = sink;
    g_structured_sink_ud = sink != nullptr ? user_data : nullptr;
    g_has_structured_sink.store(sink != nullptr, std::memory_order_release);
}

bool set_log_file(StrView path) noexcept {
    std::lock_guard lock(g_file_mutex);
    if (g_log_file != nullptr) {
        std::fclose(g_log_file);
        g_log_file = nullptr;
    }
    if (path.empty()) return true;
    try {
        const Str path_str(path);
        g_log_file = std::fopen(path_str.c_str(), "a");
        return g_log_file != nullptr;
    } catch (...) {
        return false;
    }
}

void close_log_file() noexcept {
    std::lock_guard lock(g_file_mutex);
    if (g_log_file != nullptr) {
        std::fclose(g_log_file);
        g_log_file = nullptr;
    }
}

void set_log_level(LogLevel min_level) noexcept {
    g_global_level.store(static_cast<u8>(min_level), std::memory_order_release);
}

LogLevel get_log_level() noexcept {
    return static_cast<LogLevel>(g_global_level.load(std::memory_order_acquire));
}

void set_channel_log_level(LogChannel channel, LogLevel min_level) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        g_channel_levels[idx].store(static_cast<u8>(min_level), std::memory_order_release);
    }
}

void clear_channel_log_level(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        g_channel_levels[idx].store(kInheritLevel, std::memory_order_release);
    }
}

Opt<LogLevel> get_channel_log_level(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx >= kLogChannelCount) return std::nullopt;
    const u8 raw = g_channel_levels[idx].load(std::memory_order_acquire);
    if (raw == kInheritLevel) return std::nullopt;
    return static_cast<LogLevel>(raw);
}

LogLevel effective_log_level(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        const u8 raw = g_channel_levels[idx].load(std::memory_order_acquire);
        if (raw != kInheritLevel) {
            return static_cast<LogLevel>(raw);
        }
    }
    return static_cast<LogLevel>(g_global_level.load(std::memory_order_acquire));
}

void reset_log_levels() noexcept {
    g_global_level.store(static_cast<u8>(LogLevel::Info), std::memory_order_release);
    for (auto& lvl : g_channel_levels) {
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
            const usize eq = token.find('=');
            if (eq == StrView::npos) {
                const auto lvl = parse_log_level(token);
                if (!lvl) return false;
                next_global = *lvl;
            } else {
                const StrView lhs = trim_ascii(token.substr(0, eq));
                const StrView rhs = trim_ascii(token.substr(eq + 1));
                const auto lvl = parse_log_level(rhs);
                if (!lvl) return false;
                if (lhs == "*" || ascii_iequals(lhs, "all") || ascii_iequals(lhs, "default")) {
                    next_global = *lvl;
                } else {
                    const auto ch = parse_log_channel(lhs);
                    if (!ch) return false;
                    next_channels[static_cast<usize>(*ch)] = *lvl;
                }
            }
        }
        if (end == trimmed.size()) break;
        pos = end + 1;
    }

    if (!parsed_any) return false;
    if (next_global) {
        set_log_level(*next_global);
    }
    for (usize i = 0; i < kLogChannelCount; ++i) {
        if (next_channels[i]) {
            set_channel_log_level(static_cast<LogChannel>(i), *next_channels[i]);
        }
    }
    return true;
}

bool should_log(LogChannel channel, LogLevel level) noexcept {
    if (level == LogLevel::Off) return false;
    const LogLevel min_level = effective_log_level(channel);
    if (min_level == LogLevel::Off) return false;
    return static_cast<u8>(level) >= static_cast<u8>(min_level);
}

void log_emit(LogChannel channel, LogLevel level, StrView message, cstr file, u32 line) noexcept {
    if (!should_log(channel, level)) return;
    emit_with_buffer(channel, level, ZStrView{}, message, file, line);
}

void log_message(LogLevel level, ZStrView category, StrView message) noexcept {
    const auto parsed = parse_log_channel(category.view());
    const LogChannel channel = parsed.value_or(LogChannel::Engine);
    if (!should_log(channel, level)) return;
    emit_with_buffer(channel, level, category, message, nullptr, 0);
}

} // namespace engine::core
