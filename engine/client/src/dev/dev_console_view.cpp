#include <engine/client/dev_console.hpp>

#include "overlay_draw.hpp"

#include <utility>

namespace client {

namespace {

using detail::PushLabel;
using detail::PushQuad;
using sim::RenderFrameOutput;

constexpr u32 kScancodeReturn = 40u;
constexpr u32 kScancodeEscape = 41u;
constexpr u32 kScancodeBackspace = 42u;
constexpr u32 kScancodeTab = 43u;
constexpr u32 kScancodeDown = 81u;
constexpr u32 kScancodeUp = 82u;

constexpr unsigned char kMinPrintableAscii = 0x20u;
constexpr unsigned char kUtf8ContinuationMask = 0xC0u;
constexpr unsigned char kUtf8ContinuationTag = 0x80u;
constexpr f32 kDrawerBorderH = 0.004f;
constexpr f32 kLogStartY = 0.01f;
constexpr f32 kDrawerPadX = 0.012f;
constexpr f32 kInputTextOffsetY = 0.009f;
constexpr f32 kInputTextH = 0.026f;

constexpr Vec4 kBackdrop{0.02f, 0.03f, 0.05f, 0.90f};
constexpr Vec4 kInputBg{0.07f, 0.10f, 0.15f, 0.96f};
constexpr Vec4 kBorder{0.40f, 0.72f, 0.95f, 0.85f};
constexpr Vec4 kTextInfo{0.86f, 0.90f, 0.96f, 1.0f};
constexpr Vec4 kTextDebug{0.62f, 0.72f, 0.82f, 1.0f};
constexpr Vec4 kTextWarn{1.0f, 0.82f, 0.42f, 1.0f};
constexpr Vec4 kTextError{1.0f, 0.46f, 0.42f, 1.0f};
constexpr Vec4 kTextInput{0.96f, 0.99f, 1.0f, 1.0f};

[[nodiscard]] Vec4 ColorForLevel(core::LogLevel level) noexcept {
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

void DevConsole::AppendText(StrView utf8) {
    for (const char ch : utf8) {
        if (static_cast<unsigned char>(ch) < kMinPrintableAscii || ch == '`' || ch == '~') continue;
        m_input.push_back(ch);
    }
}

void DevConsole::Backspace() {
    if (m_input.empty()) return;
    while (!m_input.empty() &&
           (static_cast<unsigned char>(m_input.back()) & kUtf8ContinuationMask) == kUtf8ContinuationTag) {
        m_input.pop_back();
    }
    if (!m_input.empty()) m_input.pop_back();
}

void DevConsole::SetInputLine(StrView text) {
    m_input.assign(text.data(), text.size());
}

void DevConsole::PushHistory(const Str& command) {
    if (command.empty()) return;
    if (!m_history.empty() && m_history.back() == command) {
        m_history_cursor = m_history.size();
        return;
    }
    if (m_history.size() >= kMaxHistory) m_history.erase(m_history.begin());
    m_history.push_back(command);
    m_history_cursor = m_history.size();
}

void DevConsole::HistoryPrev() {
    if (m_history.empty() || m_history_cursor == 0u) return;
    --m_history_cursor;
    m_input = m_history[m_history_cursor];
}

void DevConsole::HistoryNext() {
    if (m_history.empty()) return;
    if (m_history_cursor + 1u < m_history.size()) {
        ++m_history_cursor;
        m_input = m_history[m_history_cursor];
        return;
    }
    m_history_cursor = m_history.size();
    m_input.clear();
}

void DevConsole::HandleScancode(u32 scancode) {
    switch (scancode) {
    case kScancodeBackspace:
        Backspace();
        break;
    case kScancodeReturn:
        (void)Submit();
        break;
    case kScancodeEscape:
        m_open = false;
        break;
    case kScancodeUp:
        HistoryPrev();
        break;
    case kScancodeDown:
        HistoryNext();
        break;
    case kScancodeTab: {
        const Str completed = Autocomplete(m_input);
        if (!completed.empty()) m_input = completed;
        break;
    }
    default:
        break;
    }
}

void DevConsole::Draw(RenderFrameOutput& frame, u32 width, u32 height) {
    if (!m_open || width == 0u || height == 0u) return;
    if (m_lent) Reclaim(frame);

    const usize q0 = frame.quads.size();
    const usize l0 = frame.labels.size();

    constexpr f32 kDrawerH = 0.50f;
    constexpr f32 kInputH = 0.044f;
    constexpr f32 kLineH = 0.023f;
    constexpr f32 kLineStep = 0.027f;
    const auto max_visible = static_cast<usize>((kDrawerH - kInputH - 0.02f) / kLineStep);
    auto visible = SnapshotLogs(max_visible);

    PushQuad(frame, 0.0f, 0.0f, 1.0f, kDrawerH, kBackdrop, kDevConsoleBackdropLayer);
    PushQuad(frame, 0.0f, kDrawerH - kInputH, 1.0f, kInputH, kInputBg, kDevConsoleShapeLayer);
    PushQuad(frame, 0.0f, kDrawerH, 1.0f, kDrawerBorderH, kBorder, kDevConsoleShapeLayer);

    f32 y = kLogStartY;
    for (const auto& entry : visible) {
        Str line = "[" + entry.channel + "] " + entry.message;
        PushLabel(frame, kDrawerPadX, y, kLineH, std::move(line), ColorForLevel(entry.level), kDevConsoleLabelLayer);
        y += kLineStep;
    }

    PushLabel(frame, kDrawerPadX, kDrawerH - kInputH + kInputTextOffsetY, kInputTextH, "> " + m_input + "_", kTextInput,
              kDevConsoleLabelLayer);

    m_lent_quad_count = frame.quads.size() - q0;
    m_lent_label_count = frame.labels.size() - l0;
    m_lent = m_lent_quad_count > 0u || m_lent_label_count > 0u;
}

void DevConsole::Reclaim(RenderFrameOutput& frame) noexcept {
    detail::ReclaimOverlay(frame, m_lent, m_lent_quad_count, m_lent_label_count, kDevConsoleLayerBase);
}

} // namespace client
