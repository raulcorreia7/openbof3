#include <engine/client/dev_console.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <mutex>
#include <utility>

namespace client {

namespace {

[[nodiscard]] StrView Trim(StrView sv) noexcept {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1u);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1u);
    return sv;
}

[[nodiscard]] bool ContainsIcase(StrView haystack, StrView needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    const auto lower = [](char c) noexcept { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; };
    for (usize i = 0u; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (usize j = 0u; j < needle.size(); ++j) {
            if (lower(haystack[i + j]) != lower(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

} // namespace

struct DevConsole::LogRing {
    [[nodiscard]] bool MatchesFilterLocked(const DevConsoleLogEntry& entry) const noexcept {
        if (log_filter.empty()) return true;
        return ContainsIcase(entry.channel, log_filter) || ContainsIcase(entry.message, log_filter) ||
               ContainsIcase(core::LogLevelName(entry.level).View(), log_filter);
    }

    mutable std::mutex mtx;
    std::array<DevConsoleLogEntry, kMaxLogLines> logs{};
    usize head = 0u;
    usize count = 0u;
    u64 local_sequence = 0u;
    Str log_filter;
};

DevConsole::DevConsole() : m_log_ring(core::MakeHeapBox<LogRing>()) {
    RegisterCommand("help", "List available console commands", [this](StrView) { return FormatHelp(); });
    RegisterCommand("clear", "Clear console log buffer", [this](StrView) {
        ClearLogs();
        return Str{"cleared"};
    });
    RegisterCommand("log", "Set log filter text or apply channel=level filter", [this](StrView args) {
        const StrView trimmed = Trim(args);
        if (trimmed.empty() || trimmed == "all" || trimmed == "reset") {
            SetLogFilterText({});
            return Str{"log filter cleared"};
        }
        if (trimmed.contains('=') && core::ApplyLogFilter(trimmed)) {
            return Str{"applied log filter: "} + Str(trimmed);
        }
        SetLogFilterText(trimmed);
        return Str{"console filter: "} + Str(trimmed);
    });
}

DevConsole::~DevConsole() {
    DetachLogSink();
}

void DevConsole::LogSinkCallback(const core::LogRecord& record, void* user_data) {
    auto* self = static_cast<DevConsole*>(user_data);
    if (!self) return;
    self->PushLogEntry(record.sequence, record.level, record.channel_name.View(), record.message.View());
}

void DevConsole::AttachLogSink() noexcept {
    if (m_sink_attached) return;
    core::SetStructuredLogSink(&DevConsole::LogSinkCallback, this);
    m_sink_attached = true;
}

void DevConsole::DetachLogSink() noexcept {
    if (!m_sink_attached) return;
    core::SetStructuredLogSink(nullptr, nullptr);
    m_sink_attached = false;
}

void DevConsole::PushLogEntry(u64 seq, core::LogLevel level, StrView channel, StrView message) {
    std::scoped_lock lock(m_log_ring->mtx);
    const u64 final_seq = seq == 0u ? ++m_log_ring->local_sequence : seq;
    m_log_ring->logs[m_log_ring->head] = DevConsoleLogEntry{final_seq, level, Str(channel), Str(message)};
    m_log_ring->head = (m_log_ring->head + 1u) % kMaxLogLines;
    if (m_log_ring->count < kMaxLogLines) ++m_log_ring->count;
}

void DevConsole::AppendLine(StrView text, core::LogLevel level, StrView channel) {
    PushLogEntry(0u, level, channel, text);
}

void DevConsole::ClearLogs() {
    std::scoped_lock lock(m_log_ring->mtx);
    m_log_ring->head = 0u;
    m_log_ring->count = 0u;
}

void DevConsole::SetLogFilterText(StrView filter) {
    std::scoped_lock lock(m_log_ring->mtx);
    m_log_ring->log_filter.assign(filter.data(), filter.size());
}

StrView DevConsole::LogFilterText() const noexcept {
    return m_log_ring->log_filter;
}

std::vector<DevConsoleLogEntry> DevConsole::SnapshotLogs(usize max_lines) const {
    std::scoped_lock lock(m_log_ring->mtx);
    std::vector<DevConsoleLogEntry> out;
    const usize cap = std::min(max_lines, m_log_ring->count);
    out.reserve(cap);
    for (usize i = 0u; i < m_log_ring->count && out.size() < cap; ++i) {
        const usize idx = (m_log_ring->head + kMaxLogLines - 1u - i) % kMaxLogLines;
        if (m_log_ring->MatchesFilterLocked(m_log_ring->logs[idx])) out.push_back(m_log_ring->logs[idx]);
    }
    std::ranges::reverse(out);
    return out;
}

usize DevConsole::LogCount() const {
    std::scoped_lock lock(m_log_ring->mtx);
    return m_log_ring->count;
}

Str DevConsole::Submit() {
    const Str command = std::move(m_input);
    m_input.clear();
    const StrView trimmed = Trim(command);
    if (trimmed.empty()) return {};
    PushHistory(Str(trimmed));
    return Execute(trimmed);
}

void DevConsole::RegisterCommand(Str name, Str help, DevCommandHandler handler) {
    for (auto& entry : m_commands) {
        if (entry.name == name) {
            entry.help = std::move(help);
            entry.handler = std::move(handler);
            return;
        }
    }
    m_commands.push_back(CommandEntry{std::move(name), std::move(help), std::move(handler)});
}

Str DevConsole::FormatHelp() const {
    Str out = "commands:";
    for (const auto& cmd : m_commands) {
        out += ' ';
        out += cmd.name;
    }
    return out;
}

Str DevConsole::Autocomplete(StrView prefix) const {
    const StrView trimmed = Trim(prefix);
    if (trimmed.empty()) return {};
    for (const auto& cmd : m_commands) {
        if (StrView{cmd.name}.starts_with(trimmed)) return cmd.name;
    }
    return {};
}

Str DevConsole::Execute(StrView command_line) {
    const StrView trimmed = Trim(command_line);
    if (trimmed.empty()) return {};
    AppendLine("> " + Str(trimmed), core::LogLevel::Info, "cmd");

    const usize split = trimmed.find(' ');
    const StrView name = split == StrView::npos ? trimmed : trimmed.substr(0u, split);
    const StrView args = split == StrView::npos ? StrView{} : Trim(trimmed.substr(split + 1u));

    for (const auto& entry : m_commands) {
        if (entry.name == name && entry.handler) {
            Str result = entry.handler(args);
            if (!result.empty()) AppendLine(result, core::LogLevel::Info, "console");
            return result;
        }
    }
    const Str err = "unknown command: " + Str(name) + " (try 'help')";
    AppendLine(err, core::LogLevel::Warn, "console");
    return err;
}

} // namespace client
