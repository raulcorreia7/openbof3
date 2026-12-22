#include <engine/base/log.hpp>

#include <array>

namespace core {

namespace {

constexpr std::array<ZStrView, kLogChannelCount> kChannelNames = {
    ZStrView{"engine"}, ZStrView{"rhi"},   ZStrView{"audio"},  ZStrView{"vfs"},      ZStrView{"mods"},
    ZStrView{"game"},   ZStrView{"field"}, ZStrView{"battle"}, ZStrView{"scenario"}, ZStrView{"hotreload"},
};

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

bool parse_filter_token(StrView token, Opt<LogLevel>& next_global,
                        std::array<Opt<LogLevel>, kLogChannelCount>& next_channels) noexcept {
    const usize eq = token.find('=');
    if (eq == StrView::npos) {
        const auto lvl = parse_log_level(token);
        if (!lvl) return false;
        next_global = lvl;
        return true;
    }
    const StrView lhs = trim_ascii(token.substr(0, eq));
    const StrView rhs = trim_ascii(token.substr(eq + 1));
    const auto lvl = parse_log_level(rhs);
    if (!lvl) return false;
    if (lhs == "*" || ascii_iequals(lhs, "all") || ascii_iequals(lhs, "default")) {
        next_global = lvl;
        return true;
    }
    const auto ch = parse_log_channel(lhs);
    if (!ch) return false;
    next_channels[static_cast<usize>(*ch)] = lvl;
    return true;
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

} // namespace core
