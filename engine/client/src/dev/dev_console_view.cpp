#include <engine/client/dev_console.hpp>

#include "overlay_draw.hpp"

#include <utility>

namespace client {

namespace {

using detail::push_label;
using detail::push_quad;
using sim::RenderFrameOutput;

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

} // namespace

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
    detail::reclaim_overlay(frame, lent_, lent_quad_count_, lent_label_count_, kDevConsoleLayerBase);
}

} // namespace client
