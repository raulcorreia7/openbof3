#include <engine/client/dev_console.hpp>

#include <algorithm>
#include <cctype>
#include <utility>

namespace client {

namespace {

[[nodiscard]] StrView trim(StrView sv) noexcept {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1u);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1u);
    return sv;
}

[[nodiscard]] bool contains_icase(StrView haystack, StrView needle) noexcept {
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

DevConsole::DevConsole() {
    register_command("help", "List available console commands", [this](StrView) { return format_help(); });
    register_command("clear", "Clear console log buffer", [this](StrView) {
        clear_logs();
        return Str{"cleared"};
    });
    register_command("log", "Set log filter text or apply channel=level filter", [this](StrView args) {
        const StrView trimmed = trim(args);
        if (trimmed.empty() || trimmed == "all" || trimmed == "reset") {
            set_log_filter_text({});
            return Str{"log filter cleared"};
        }
        if (trimmed.contains('=') && core::apply_log_filter(trimmed)) {
            return Str{"applied log filter: "} + Str(trimmed);
        }
        set_log_filter_text(trimmed);
        return Str{"console filter: "} + Str(trimmed);
    });
}

DevConsole::~DevConsole() {
    detach_log_sink();
}

void DevConsole::log_sink_callback(const core::LogRecord& record, void* user_data) {
    auto* self = static_cast<DevConsole*>(user_data);
    if (!self) return;
    self->push_log_entry(record.sequence, record.level, record.channel_name.view(), record.message.view());
}

void DevConsole::attach_log_sink() noexcept {
    if (sink_attached_) return;
    core::set_structured_log_sink(&DevConsole::log_sink_callback, this);
    sink_attached_ = true;
}

void DevConsole::detach_log_sink() noexcept {
    if (!sink_attached_) return;
    core::set_structured_log_sink(nullptr, nullptr);
    sink_attached_ = false;
}

void DevConsole::push_log_entry(u64 seq, core::LogLevel level, StrView channel, StrView message) {
    std::scoped_lock lock(log_mtx_);
    const u64 final_seq = seq == 0u ? ++local_sequence_ : seq;
    logs_[log_head_] = DevConsoleLogEntry{final_seq, level, Str(channel), Str(message)};
    log_head_ = (log_head_ + 1u) % kMaxLogLines;
    if (log_count_ < kMaxLogLines) ++log_count_;
}

void DevConsole::append_line(StrView text, core::LogLevel level, StrView channel) {
    push_log_entry(0u, level, channel, text);
}

void DevConsole::clear_logs() {
    std::scoped_lock lock(log_mtx_);
    log_head_ = 0u;
    log_count_ = 0u;
}

void DevConsole::set_log_filter_text(StrView filter) {
    std::scoped_lock lock(log_mtx_);
    log_filter_.assign(filter.data(), filter.size());
}

bool DevConsole::matches_filter_locked(const DevConsoleLogEntry& entry) const noexcept {
    if (log_filter_.empty()) return true;
    return contains_icase(entry.channel, log_filter_) || contains_icase(entry.message, log_filter_) ||
           contains_icase(core::log_level_name(entry.level).view(), log_filter_);
}

std::vector<DevConsoleLogEntry> DevConsole::snapshot_logs(usize max_lines) const {
    std::scoped_lock lock(log_mtx_);
    std::vector<DevConsoleLogEntry> out;
    const usize cap = std::min(max_lines, log_count_);
    out.reserve(cap);
    for (usize i = 0u; i < log_count_ && out.size() < cap; ++i) {
        const usize idx = (log_head_ + kMaxLogLines - 1u - i) % kMaxLogLines;
        if (matches_filter_locked(logs_[idx])) out.push_back(logs_[idx]);
    }
    std::ranges::reverse(out);
    return out;
}

usize DevConsole::log_count() const {
    std::scoped_lock lock(log_mtx_);
    return log_count_;
}

Str DevConsole::submit() {
    const Str command = std::move(input_);
    input_.clear();
    const StrView trimmed = trim(command);
    if (trimmed.empty()) return {};
    push_history(Str(trimmed));
    return execute(trimmed);
}

void DevConsole::register_command(Str name, Str help, DevCommandHandler handler) {
    for (auto& entry : commands_) {
        if (entry.name == name) {
            entry.help = std::move(help);
            entry.handler = std::move(handler);
            return;
        }
    }
    commands_.push_back(CommandEntry{std::move(name), std::move(help), std::move(handler)});
}

Str DevConsole::format_help() const {
    Str out = "commands:";
    for (const auto& cmd : commands_) {
        out += ' ';
        out += cmd.name;
    }
    return out;
}

Str DevConsole::autocomplete(StrView prefix) const {
    const StrView trimmed = trim(prefix);
    if (trimmed.empty()) return {};
    for (const auto& cmd : commands_) {
        if (StrView{cmd.name}.starts_with(trimmed)) return cmd.name;
    }
    return {};
}

Str DevConsole::execute(StrView command_line) {
    const StrView trimmed = trim(command_line);
    if (trimmed.empty()) return {};
    append_line("> " + Str(trimmed), core::LogLevel::Info, "cmd");

    const usize split = trimmed.find(' ');
    const StrView name = split == StrView::npos ? trimmed : trimmed.substr(0u, split);
    const StrView args = split == StrView::npos ? StrView{} : trim(trimmed.substr(split + 1u));

    for (const auto& entry : commands_) {
        if (entry.name == name && entry.handler) {
            Str result = entry.handler(args);
            if (!result.empty()) append_line(result, core::LogLevel::Info, "console");
            return result;
        }
    }
    const Str err = "unknown command: " + Str(name) + " (try 'help')";
    append_line(err, core::LogLevel::Warn, "console");
    return err;
}

} // namespace client
