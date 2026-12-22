#include <engine/client/dev_console.hpp>

#include <algorithm>
#include <cctype>
#include <utility>

namespace engine::client {

namespace {

using sim::BlendMode;
using sim::RenderFrameOutput;
using sim::RenderLabel;
using sim::RenderQuad2D;

constexpr u32 kScancodeReturn = 40u;
constexpr u32 kScancodeEscape = 41u;
constexpr u32 kScancodeBackspace = 42u;
constexpr u32 kScancodeTab = 43u;
constexpr u32 kScancodeDown = 81u;
constexpr u32 kScancodeUp = 82u;

constexpr Vec4 kBackdrop{0.02f, 0.03f, 0.05f, 0.90f};
constexpr Vec4 kInputBg{0.07f, 0.10f, 0.15f, 0.96f};
constexpr Vec4 kBorder{0.40f, 0.72f, 0.95f, 0.85f};
constexpr Vec4 kTextInfo{0.86f, 0.90f, 0.96f, 1.0f};
constexpr Vec4 kTextDebug{0.62f, 0.72f, 0.82f, 1.0f};
constexpr Vec4 kTextWarn{1.0f, 0.82f, 0.42f, 1.0f};
constexpr Vec4 kTextError{1.0f, 0.46f, 0.42f, 1.0f};
constexpr Vec4 kTextInput{0.96f, 0.99f, 1.0f, 1.0f};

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

[[nodiscard]] Vec4 color_for_level(core::LogLevel level) noexcept {
    switch (level) {
    case core::LogLevel::Trace:
    case core::LogLevel::Debug:
        return kTextDebug;
    case core::LogLevel::Warn:
        return kTextWarn;
    case core::LogLevel::Error:
        return kTextError;
    case core::LogLevel::Info:
    case core::LogLevel::Off:
        return kTextInfo;
    }
    return kTextInfo;
}

void push_quad(RenderFrameOutput& frame, f32 x, f32 y, f32 w, f32 h, Vec4 rgba, u32 layer) {
    RenderQuad2D q{};
    q.x = std::clamp(x, 0.0f, 1.0f);
    q.y = std::clamp(y, 0.0f, 1.0f);
    q.w = std::clamp(w, 0.0f, 1.0f - q.x);
    q.h = std::clamp(h, 0.0f, 1.0f - q.y);
    q.rgba = rgba;
    q.layer = layer;
    q.blend = BlendMode::Alpha;
    frame.quads.push_back(q);
}

void push_label(RenderFrameOutput& frame, f32 x, f32 y, f32 height, Str text, Vec4 rgba, u32 layer) {
    if (text.empty()) return;
    RenderLabel lbl{};
    lbl.x = std::clamp(x, 0.0f, 1.0f);
    lbl.height = std::clamp(height, 0.005f, 0.1f);
    lbl.y = std::clamp(y, 0.0f, 1.0f - lbl.height);
    lbl.text = std::move(text);
    lbl.rgba = rgba;
    lbl.layer = layer;
    frame.labels.push_back(std::move(lbl));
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

void DevConsole::append_text(StrView utf8) {
    for (const char ch : utf8) {
        if (static_cast<unsigned char>(ch) < 0x20u || ch == '`' || ch == '~') continue;
        input_.push_back(ch);
    }
}

void DevConsole::backspace() {
    if (input_.empty()) return;
    while (!input_.empty() && (static_cast<unsigned char>(input_.back()) & 0xC0u) == 0x80u) {
        input_.pop_back();
    }
    if (!input_.empty()) input_.pop_back();
}

void DevConsole::set_input_line(StrView text) {
    input_.assign(text.data(), text.size());
}

void DevConsole::push_history(const Str& command) {
    if (command.empty()) return;
    if (!history_.empty() && history_.back() == command) {
        history_cursor_ = history_.size();
        return;
    }
    if (history_.size() >= kMaxHistory) history_.erase(history_.begin());
    history_.push_back(command);
    history_cursor_ = history_.size();
}

void DevConsole::history_prev() {
    if (history_.empty() || history_cursor_ == 0u) return;
    --history_cursor_;
    input_ = history_[history_cursor_];
}

void DevConsole::history_next() {
    if (history_.empty()) return;
    if (history_cursor_ + 1u < history_.size()) {
        ++history_cursor_;
        input_ = history_[history_cursor_];
        return;
    }
    history_cursor_ = history_.size();
    input_.clear();
}

void DevConsole::handle_scancode(u32 scancode) {
    switch (scancode) {
    case kScancodeBackspace:
        backspace();
        break;
    case kScancodeReturn:
        (void)submit();
        break;
    case kScancodeEscape:
        open_ = false;
        break;
    case kScancodeUp:
        history_prev();
        break;
    case kScancodeDown:
        history_next();
        break;
    case kScancodeTab: {
        const Str completed = autocomplete(input_);
        if (!completed.empty()) input_ = completed;
        break;
    }
    default:
        break;
    }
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

void DevConsole::draw(RenderFrameOutput& frame, u32 width, u32 height) {
    if (!open_ || width == 0u || height == 0u) return;
    if (lent_) reclaim(frame);

    const usize q0 = frame.quads.size();
    const usize l0 = frame.labels.size();

    constexpr f32 kDrawerH = 0.50f;
    constexpr f32 kInputH = 0.044f;
    constexpr f32 kLineH = 0.023f;
    constexpr f32 kLineStep = 0.027f;
    const auto max_visible = static_cast<usize>((kDrawerH - kInputH - 0.02f) / kLineStep);
    auto visible = snapshot_logs(max_visible);

    push_quad(frame, 0.0f, 0.0f, 1.0f, kDrawerH, kBackdrop, kDevConsoleBackdropLayer);
    push_quad(frame, 0.0f, kDrawerH - kInputH, 1.0f, kInputH, kInputBg, kDevConsoleShapeLayer);
    push_quad(frame, 0.0f, kDrawerH, 1.0f, 0.004f, kBorder, kDevConsoleShapeLayer);

    f32 y = 0.01f;
    for (const auto& entry : visible) {
        Str line = "[" + entry.channel + "] " + entry.message;
        push_label(frame, 0.012f, y, kLineH, std::move(line), color_for_level(entry.level), kDevConsoleLabelLayer);
        y += kLineStep;
    }

    push_label(frame, 0.012f, kDrawerH - kInputH + 0.009f, 0.026f, "> " + input_ + "_", kTextInput,
               kDevConsoleLabelLayer);

    lent_quad_count_ = frame.quads.size() - q0;
    lent_label_count_ = frame.labels.size() - l0;
    lent_ = lent_quad_count_ > 0u || lent_label_count_ > 0u;
}

void DevConsole::reclaim(RenderFrameOutput& frame) noexcept {
    if (!lent_) return;
    const usize q_count = lent_quad_count_;
    const usize l_count = lent_label_count_;
    lent_ = false;
    lent_quad_count_ = 0u;
    lent_label_count_ = 0u;

    if (frame.quads.size() >= q_count) {
        const usize q_start = frame.quads.size() - q_count;
        bool ok = true;
        for (usize i = q_start; i < frame.quads.size(); ++i) {
            if (frame.quads[i].layer < kDevConsoleLayerBase || frame.quads[i].layer >= kDevConsoleLayerBase + 10u) {
                ok = false;
                break;
            }
        }
        if (ok) frame.quads.resize(q_start);
    }
    if (frame.labels.size() >= l_count) {
        const usize l_start = frame.labels.size() - l_count;
        bool ok = true;
        for (usize i = l_start; i < frame.labels.size(); ++i) {
            if (frame.labels[i].layer < kDevConsoleLayerBase || frame.labels[i].layer >= kDevConsoleLayerBase + 10u) {
                ok = false;
                break;
            }
        }
        if (ok) frame.labels.resize(l_start);
    }
}

} // namespace engine::client
