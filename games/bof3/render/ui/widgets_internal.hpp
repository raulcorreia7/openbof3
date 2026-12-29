#pragma once

// Zero-allocation stack string formatter, shared stat colors, and scroll/prompt helpers for UI widget rendering.

#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <array>
#include <contract/game_module.hpp>
#include <format>

namespace bof3::ui {

inline constexpr sdk::ColorRGBA kCriticalStatColor{0.95f, 0.32f, 0.32f, 1.0f};
inline constexpr sdk::ColorRGBA kLowStatColor{1.0f, 0.85f, 0.30f, 1.0f};
inline constexpr sdk::ColorRGBA kBattleHpColor{0.25f, 0.85f, 0.42f, 1.0f};
inline constexpr ::core::i64 kLowStatDenominator = 4;

[[nodiscard]] inline sdk::ColorRGBA ResolveHpColor(::core::i64 hp, ::core::i64 max_hp, sdk::ColorRGBA normal) noexcept {
    if (hp <= 1) return kCriticalStatColor;
    if (max_hp > 0 && hp * kLowStatDenominator < max_hp) return kLowStatColor;
    return normal;
}

[[nodiscard]] inline sdk::ColorRGBA ResolveApColor(::core::i64 ap, ::core::i64 max_ap, bool ko,
                                                   sdk::ColorRGBA normal) noexcept {
    if (ko || ap <= 0) return kCriticalStatColor;
    if (max_ap > 0 && ap * kLowStatDenominator < max_ap) return kLowStatColor;
    return normal;
}

inline constexpr ::core::usize kDefaultStackTextCap = 96u;

template <::core::usize N = kDefaultStackTextCap> struct StackText {
    std::array<char, N> buf{};
    ::core::usize len = 0u;

    [[nodiscard]] ::core::StrView View() const noexcept { return ::core::StrView{buf.data(), len}; }
};

template <::core::usize N = kDefaultStackTextCap, class... Args>
[[nodiscard]] StackText<N> FormatStack(std::format_string<Args...> fmt, Args&&... args) {
    StackText<N> out{};
    const auto res =
        std::format_to_n(out.buf.data(), static_cast<::core::isize>(N - 1u), fmt, std::forward<Args>(args)...);
    out.len = static_cast<::core::usize>(res.out - out.buf.data());
    out.buf[out.len] = '\0';
    return out;
}

struct ScrollListWindow {
    ::core::usize start = 0u;
    ::core::usize end = 0u;

    [[nodiscard]] static ScrollListWindow Compute(::core::usize total, ::core::usize selected,
                                                  ::core::usize visible_cap) noexcept {
        const ::core::usize scroll = selected >= visible_cap ? (selected - visible_cap + 1u) : 0u;
        return {scroll, std::min(total, scroll + visible_cap)};
    }
};

struct YesNoPromptLayout {
    ChromeRect rect{};
    ::core::StrView title{};
    ::core::f32 title_x = 0.0f;
    ::core::f32 title_y = 0.0f;
    ::core::f32 cursor_x = 0.0f;
    ::core::f32 yes_cursor_y = 0.0f;
    ::core::f32 no_cursor_y = 0.0f;
    ::core::f32 text_x = 0.0f;
    ::core::f32 yes_text_y = 0.0f;
    ::core::f32 no_text_y = 0.0f;
    ::core::f32 font_px = 9.0f;
    ::core::f32 cursor_px = 8.0f;
    ::core::u32 layer_offset = 2u;
};

inline void DrawYesNoPrompt(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                            WindowSkin skin, const SkinPalette& pal, const YesNoPromptLayout& l, bool selected_yes,
                            ::core::u32 tick, ::core::u32 viewport_w, ::core::u32 viewport_h) {
    presenter.DrawWindow(out, skin, c, l.rect, kDefaultWindowLayer + l.layer_offset);
    if (!l.title.empty()) {
        (void)presenter.DrawText(out, c, l.title_x, l.title_y, l.font_px, l.title, pal.accent,
                                 kDefaultTextLayer + l.layer_offset, viewport_w, viewport_h);
    }
    presenter.DrawHandCursor(out, c, l.cursor_x, selected_yes ? l.yes_cursor_y : l.no_cursor_y, l.cursor_px, tick,
                             kDefaultCursorLayer + l.layer_offset);
    (void)presenter.DrawText(out, c, l.text_x, l.yes_text_y, l.font_px, "Yes", selected_yes ? pal.accent : pal.text,
                             kDefaultTextLayer + l.layer_offset, viewport_w, viewport_h);
    (void)presenter.DrawText(out, c, l.text_x, l.no_text_y, l.font_px, "No", !selected_yes ? pal.accent : pal.text,
                             kDefaultTextLayer + l.layer_offset, viewport_w, viewport_h);
}

} // namespace bof3::ui
