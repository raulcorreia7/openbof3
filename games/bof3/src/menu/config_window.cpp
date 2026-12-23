#include "menu/config_window.hpp"

#include "ui/canvas.hpp"

#include <utility>

namespace bof3 {

namespace {

constexpr const char* kMsgSpeedLabels[] = {"Slow", "Normal", "Fast"};
constexpr const char* kWindowColorLabels[] = {"Stone", "Blue", "Green", "Amber"};
constexpr const char* kBackdropLabels[] = {"Tapestry 1", "Tapestry 2", "Tapestry 3", "Tapestry 4"};
constexpr i32 kMessageSpeedCount = 3;
constexpr i32 kWindowStyleCount = 4;
constexpr i32 kBackdropCount = 4;
constexpr u32 kOptionRowCount = 6u;
constexpr u32 kRowMessageSpeed = 0u;
constexpr u32 kRowWindowColor = 1u;
constexpr u32 kRowBackdrop = 2u;
constexpr u32 kRowSound = 3u;
constexpr u32 kRowAutorun = 4u;
constexpr u32 kRowController = 5u;
constexpr u32 kBackdropLayer = 4u;
constexpr u32 kWindowLayer = 10u;
constexpr u32 kTextLayer = 20u;
constexpr u32 kCursorLayer = 22u;
constexpr f32 kFirstOptionY = 56.0f;
constexpr f32 kOptionRowStepY = 20.0f;
constexpr f32 kStartRowY = 188.0f;
constexpr f32 kCursorStartX = 112.0f;
constexpr f32 kCursorOptionX = 38.0f;
constexpr f32 kCursorYOffset = 2.0f;
constexpr f32 kFontHeight = 12.0f;
constexpr f32 kWindowX = 32.0f;
constexpr f32 kWindowY = 20.0f;
constexpr f32 kWindowWidth = 256.0f;
constexpr f32 kWindowHeight = 200.0f;
constexpr f32 kTitleX = 56.0f;
constexpr f32 kTitleY = 32.0f;
constexpr f32 kOptionLabelX = 60.0f;
constexpr f32 kOptionValueX = 176.0f;
constexpr f32 kStartLabelX = 132.0f;
constexpr Vec4 kTitleColor{1.0f, 0.96f, 0.72f, 1.0f};
constexpr Vec4 kSelectedLabelColor{1.0f, 0.96f, 0.62f, 1.0f};
constexpr Vec4 kIdleLabelColor{0.92f, 0.94f, 1.0f, 1.0f};
constexpr Vec4 kSelectedValueColor{1.0f, 0.98f, 0.78f, 1.0f};
constexpr Vec4 kIdleValueColor{0.82f, 0.88f, 0.98f, 1.0f};

[[nodiscard]] u8 CycleOption(u8 current, i32 count, i32 dir) noexcept {
    return static_cast<u8>((static_cast<i32>(current) + count + dir) % count);
}

void AdjustOptionRow(u32 row, i32 dir, GameOptions& options) noexcept {
    switch (row) {
    case kRowMessageSpeed:
        options.message_speed = CycleOption(options.message_speed, kMessageSpeedCount, dir);
        break;
    case kRowWindowColor:
        options.window_style = CycleOption(options.window_style, kWindowStyleCount, dir);
        break;
    case kRowBackdrop:
        options.window_clut = CycleOption(options.window_clut, kBackdropCount, dir);
        break;
    case kRowSound:
        options.mono_sound = !options.mono_sound;
        break;
    case kRowAutorun:
        options.autorun = !options.autorun;
        break;
    case kRowController:
        options.controller_preset ^= 1u;
        break;
    default:
        break;
    }
}

} // namespace

ConfigResult ConfigWindow::Tick(u32 repeated, u32 pressed, GameOptions& options) noexcept {
    if ((repeated & sim::HostInputUp) != 0u) m_row = (m_row + kRowCount - 1u) % kRowCount;
    if ((repeated & sim::HostInputDown) != 0u) m_row = (m_row + 1u) % kRowCount;

    const bool left = (repeated & sim::HostInputLeft) != 0u;
    const bool right = (repeated & sim::HostInputRight) != 0u;
    if (left || right) AdjustOptionRow(m_row, right ? 1 : -1, options);

    if ((pressed & sim::HostInputCancel) != 0u) return ConfigResult::Cancelled;
    if ((pressed & sim::HostInputMenu) != 0u) return ConfigResult::Confirmed;
    if ((pressed & sim::HostInputConfirm) != 0u) {
        if (m_row == kRowCount - 1u) return ConfigResult::Confirmed;
        m_row = kRowCount - 1u;
    }
    return ConfigResult::Active;
}

void ConfigWindow::Render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio,
                          const GameOptions& options) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(ratio);

    // Retail Config previews tapestry backdrop (window_clut) and window swatch (window_style) independently.
    frame.window_style = options.window_clut % static_cast<u32>(kBackdropCount);
    DrawMenuBackdrop(frame, art, ratio, kBackdropLayer);

    frame.window_style = options.window_style % static_cast<u32>(kWindowStyleCount);
    DrawWindowArt(frame, art, ratio, c.X(kWindowX), c.Y(kWindowY), c.W(kWindowWidth), c.H(kWindowHeight), kWindowLayer,
                  true);

    Label(frame, c.X(kTitleX), c.Y(kTitleY), c.H(kFontHeight), "Config", kTitleColor, kTextLayer);

    const std::pair<const char*, const char*> rows[] = {
        {"Msg Speed", kMsgSpeedLabels[options.message_speed % static_cast<u32>(kMessageSpeedCount)]},
        {"Window Clr", kWindowColorLabels[options.window_style % static_cast<u32>(kWindowStyleCount)]},
        {"Background", kBackdropLabels[options.window_clut % static_cast<u32>(kBackdropCount)]},
        {"Sound", options.mono_sound ? "Mono" : "Stereo"},
        {"Autorun", options.autorun ? "On" : "Off"},
        {"Controller", options.controller_preset == 0u ? "Type A" : "Type B"},
    };

    for (u32 i = 0u; i < kOptionRowCount; ++i) {
        const f32 y = kFirstOptionY + static_cast<f32>(i) * kOptionRowStepY;
        const bool selected = (m_row == i);
        const Vec4 label_color = selected ? kSelectedLabelColor : kIdleLabelColor;
        const Vec4 value_color = selected ? kSelectedValueColor : kIdleValueColor;
        Label(frame, c.X(kOptionLabelX), c.Y(y), c.H(kFontHeight), rows[i].first, label_color, kTextLayer);
        Label(frame, c.X(kOptionValueX), c.Y(y), c.H(kFontHeight), rows[i].second, value_color, kTextLayer);
    }

    const bool start_selected = (m_row == kRowCount - 1u);
    Label(frame, c.X(kStartLabelX), c.Y(kStartRowY), c.H(kFontHeight), "Start",
          start_selected ? kSelectedLabelColor : kIdleLabelColor, kTextLayer);

    const f32 cursor_x = start_selected ? kCursorStartX : kCursorOptionX;
    const f32 cursor_y = start_selected ? kStartRowY : (kFirstOptionY + static_cast<f32>(m_row) * kOptionRowStepY);
    DrawCursorArt(frame, art, ratio, c.X(cursor_x), c.Y(cursor_y + kCursorYOffset), c.H(kFontHeight), kCursorLayer);
}

} // namespace bof3
