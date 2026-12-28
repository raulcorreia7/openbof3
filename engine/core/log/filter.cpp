#include <engine/core/log/log.hpp>
#include <engine/core/strings.hpp>

#include <array>
#if defined(__EMSCRIPTEN__)
  #include <atomic>
#endif

namespace core {

namespace {

#if defined(__EMSCRIPTEN__)
constexpr u8 kInheritLevel = 0xFFu;

struct LevelFilterState {
    std::atomic<u8> global_level{static_cast<u8>(LogLevel::Info)};
    std::array<std::atomic<u8>, kLogChannelCount> channel_levels = {
        kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel,
        kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel, kInheritLevel,
    };
};

LevelFilterState& GetLevelFilterState() noexcept {
    static LevelFilterState state{};
    return state;
}
#endif

constexpr std::array<ZStrView, kLogChannelCount> kChannelNames = {
    ZStrView{"engine"}, ZStrView{"rhi"},   ZStrView{"audio"},  ZStrView{"vfs"},      ZStrView{"mods"},
    ZStrView{"game"},   ZStrView{"field"}, ZStrView{"battle"}, ZStrView{"scenario"}, ZStrView{"hotreload"},
};

bool ParseFilterToken(StrView token, Opt<LogLevel>& next_global,
                      std::array<Opt<LogLevel>, kLogChannelCount>& next_channels) noexcept {
    const usize eq = token.find('=');
    if (eq == StrView::npos) {
        const auto lvl = ParseLogLevel(token);
        if (!lvl) return false;
        next_global = lvl;
        return true;
    }
    const StrView lhs = TrimAscii(token.substr(0, eq));
    const StrView rhs = TrimAscii(token.substr(eq + 1));
    const auto lvl = ParseLogLevel(rhs);
    if (!lvl) return false;
    if (lhs == "*" || EqualsIgnoreCaseAscii(lhs, "all") || EqualsIgnoreCaseAscii(lhs, "default")) {
        next_global = lvl;
        return true;
    }
    const auto ch = ParseLogChannel(lhs);
    if (!ch) return false;
    next_channels[static_cast<usize>(*ch)] = lvl;
    return true;
}

} // namespace

ZStrView LogChannelName(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        return kChannelNames[idx];
    }
    return kChannelNames[0];
}

ZStrView LogLevelName(LogLevel level) noexcept {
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

Opt<LogChannel> ParseLogChannel(StrView name) noexcept {
    const StrView trimmed = TrimAscii(name);
    for (usize i = 0; i < kLogChannelCount; ++i) {
        if (EqualsIgnoreCaseAscii(trimmed, kChannelNames[i].View())) {
            return static_cast<LogChannel>(i);
        }
    }
    return std::nullopt;
}

Opt<LogLevel> ParseLogLevel(StrView name) noexcept {
    const StrView trimmed = TrimAscii(name);
    if (EqualsIgnoreCaseAscii(trimmed, "trace")) return LogLevel::Trace;
    if (EqualsIgnoreCaseAscii(trimmed, "debug")) return LogLevel::Debug;
    if (EqualsIgnoreCaseAscii(trimmed, "info")) return LogLevel::Info;
    if (EqualsIgnoreCaseAscii(trimmed, "warn") || EqualsIgnoreCaseAscii(trimmed, "warning")) return LogLevel::Warn;
    if (EqualsIgnoreCaseAscii(trimmed, "error")) return LogLevel::Error;
    if (EqualsIgnoreCaseAscii(trimmed, "off") || EqualsIgnoreCaseAscii(trimmed, "none")) return LogLevel::Off;
    return std::nullopt;
}

bool ApplyLogFilter(StrView spec) noexcept {
    const StrView trimmed = TrimAscii(spec);
    if (trimmed.empty()) return false;

    Opt<LogLevel> next_global{};
    std::array<Opt<LogLevel>, kLogChannelCount> next_channels{};

    usize pos = 0;
    bool parsed_any = false;
    while (pos <= trimmed.size()) {
        usize end = trimmed.find_first_of(",;", pos);
        if (end == StrView::npos) end = trimmed.size();
        const StrView token = TrimAscii(trimmed.substr(pos, end - pos));
        if (!token.empty()) {
            parsed_any = true;
            if (!ParseFilterToken(token, next_global, next_channels)) return false;
        }
        if (end == trimmed.size()) break;
        pos = end + 1;
    }

    if (!parsed_any) return false;
    if (next_global) {
        SetLogLevel(*next_global);
    }
    for (usize i = 0; i < kLogChannelCount; ++i) {
        if (next_channels[i]) {
            SetChannelLogLevel(static_cast<LogChannel>(i), *next_channels[i]);
        }
    }
    return true;
}

#if defined(__EMSCRIPTEN__)
void SetLogLevel(LogLevel min_level) noexcept {
    GetLevelFilterState().global_level.store(static_cast<u8>(min_level), std::memory_order_release);
}

LogLevel GetLogLevel() noexcept {
    return static_cast<LogLevel>(GetLevelFilterState().global_level.load(std::memory_order_acquire));
}

void SetChannelLogLevel(LogChannel channel, LogLevel min_level) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        GetLevelFilterState().channel_levels[idx].store(static_cast<u8>(min_level), std::memory_order_release);
    }
}

void ClearChannelLogLevel(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx < kLogChannelCount) {
        GetLevelFilterState().channel_levels[idx].store(kInheritLevel, std::memory_order_release);
    }
}

Opt<LogLevel> GetChannelLogLevel(LogChannel channel) noexcept {
    const auto idx = static_cast<usize>(channel);
    if (idx >= kLogChannelCount) return std::nullopt;
    const u8 raw = GetLevelFilterState().channel_levels[idx].load(std::memory_order_acquire);
    if (raw == kInheritLevel) return std::nullopt;
    return static_cast<LogLevel>(raw);
}

LogLevel EffectiveLogLevel(LogChannel channel) noexcept {
    LevelFilterState& state = GetLevelFilterState();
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
    LevelFilterState& state = GetLevelFilterState();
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
#endif

} // namespace core
