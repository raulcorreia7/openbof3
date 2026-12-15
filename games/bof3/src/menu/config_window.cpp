#include "menu/config_window.hpp"

#include "ui/canvas.hpp"

#include <utility>

namespace bof3 {

namespace {

constexpr const char* kMsgSpeedLabels[] = {"Slow", "Normal", "Fast"};
constexpr const char* kWindowColorLabels[] = {"Stone", "Blue", "Green", "Amber"};
constexpr const char* kBackdropLabels[] = {"Tapestry 1", "Tapestry 2", "Tapestry 3", "Tapestry 4"};

} // namespace

ConfigResult ConfigWindow::tick(u32 repeated, u32 pressed, GameOptions& options) noexcept {
    if ((repeated & engine::sim::HostInputUp) != 0u) {
        row_ = (row_ + kRowCount - 1u) % kRowCount;
    }
    if ((repeated & engine::sim::HostInputDown) != 0u) {
        row_ = (row_ + 1u) % kRowCount;
    }

    const bool left = (repeated & engine::sim::HostInputLeft) != 0u;
    const bool right = (repeated & engine::sim::HostInputRight) != 0u;
    if (left || right) {
        const i32 dir = right ? 1 : -1;
        switch (row_) {
        case 0u:
            options.message_speed = static_cast<u8>((static_cast<i32>(options.message_speed) + 3 + dir) % 3);
            break;
        case 1u:
            options.window_style = static_cast<u8>((static_cast<i32>(options.window_style) + 4 + dir) % 4);
            break;
        case 2u:
            options.window_clut = static_cast<u8>((static_cast<i32>(options.window_clut) + 4 + dir) % 4);
            break;
        case 3u:
            options.mono_sound = !options.mono_sound;
            break;
        case 4u:
            options.autorun = !options.autorun;
            break;
        case 5u:
            options.controller_preset ^= 1u;
            break;
        default:
            break;
        }
    }

    if ((pressed & engine::sim::HostInputCancel) != 0u) {
        return ConfigResult::Cancelled;
    }
    if ((pressed & engine::sim::HostInputMenu) != 0u) {
        return ConfigResult::Confirmed;
    }
    if ((pressed & engine::sim::HostInputConfirm) != 0u) {
        if (row_ == kRowCount - 1u) return ConfigResult::Confirmed;
        row_ = kRowCount - 1u;
    }
    return ConfigResult::Active;
}

void ConfigWindow::render(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, f32 ratio,
                          const GameOptions& options) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const PsxCanvas c = make_psx_canvas(ratio);

    // Retail Config previews tapestry backdrop (window_clut) and window swatch (window_style) independently.
    frame.window_style = options.window_clut % 4u;
    draw_menu_backdrop(frame, art, ratio, 4u);

    frame.window_style = options.window_style % 4u;
    draw_window_art(frame, art, ratio, c.x(32.0f), c.y(20.0f), c.w(256.0f), c.h(200.0f), 10u, true);

    label(frame, c.x(56.0f), c.y(32.0f), c.h(12.0f), "Config", Vec4{1.0f, 0.96f, 0.72f, 1.0f}, 20u);

    const std::pair<const char*, const char*> rows[] = {
        {"Msg Speed", kMsgSpeedLabels[options.message_speed % 3u]},
        {"Window Clr", kWindowColorLabels[options.window_style % 4u]},
        {"Background", kBackdropLabels[options.window_clut % 4u]},
        {"Sound", options.mono_sound ? "Mono" : "Stereo"},
        {"Autorun", options.autorun ? "On" : "Off"},
        {"Controller", options.controller_preset == 0u ? "Type A" : "Type B"},
    };

    for (u32 i = 0u; i < 6u; ++i) {
        const f32 y = 56.0f + static_cast<f32>(i) * 20.0f;
        const bool selected = (row_ == i);
        const Vec4 label_color = selected ? Vec4{1.0f, 0.96f, 0.62f, 1.0f} : Vec4{0.92f, 0.94f, 1.0f, 1.0f};
        const Vec4 value_color = selected ? Vec4{1.0f, 0.98f, 0.78f, 1.0f} : Vec4{0.82f, 0.88f, 0.98f, 1.0f};
        label(frame, c.x(60.0f), c.y(y), c.h(12.0f), rows[i].first, label_color, 20u);
        label(frame, c.x(176.0f), c.y(y), c.h(12.0f), rows[i].second, value_color, 20u);
    }

    const bool start_selected = (row_ == kRowCount - 1u);
    label(frame, c.x(132.0f), c.y(188.0f), c.h(12.0f), "Start",
          start_selected ? Vec4{1.0f, 0.96f, 0.62f, 1.0f} : Vec4{0.92f, 0.94f, 1.0f, 1.0f}, 20u);

    const f32 cursor_x = start_selected ? 112.0f : 38.0f;
    const f32 cursor_y = start_selected ? 188.0f : (56.0f + static_cast<f32>(row_) * 20.0f);
    draw_cursor_art(frame, art, ratio, c.x(cursor_x), c.y(cursor_y + 2.0f), c.h(12.0f), 22u);
}

} // namespace bof3
