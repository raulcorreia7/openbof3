#pragma once

// Internal WCAG 2.1 contrast and design-token audit helpers for UIScreenValidator.

#include <bof3/ui/ui_screen_validator.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <optional>

namespace bof3::ui::detail {

inline constexpr u32 kMinTouchTargetDp = 48u;
inline constexpr f64 kMinWcagAaRatio = 4.5;
inline constexpr f64 kHexChannelMax = 255.0;
inline constexpr f64 kSrgbLinearThreshold = 0.04045;
inline constexpr f64 kSrgbLinearScale = 12.92;
inline constexpr f64 kSrgbGammaOffset = 0.055;
inline constexpr f64 kSrgbGammaScale = 1.055;
inline constexpr f64 kSrgbGammaExp = 2.4;
inline constexpr f64 kLumWeightR = 0.2126;
inline constexpr f64 kLumWeightG = 0.7152;
inline constexpr f64 kLumWeightB = 0.0722;
inline constexpr f64 kContrastOffset = 0.05;
inline constexpr usize kRgbHexLen = 6u;
inline constexpr usize kRgbaHexLen = 8u;
inline constexpr usize kHexBase = 16u;
inline constexpr usize kGreenOffset = 2u;
inline constexpr usize kBlueOffset = 4u;
inline constexpr usize kAlphaOffset = 6u;
inline constexpr usize kChannelChars = 2u;
inline constexpr StrView kTouchTokenKey = "--touch-min-size:";
inline constexpr StrView kBlackBackdrop = "#000000ff";

struct Rgba {
    f64 r = 0.0;
    f64 g = 0.0;
    f64 b = 0.0;
    f64 a = 1.0;
};

struct ColorPair {
    StrView fg;
    StrView bg;
};

inline constexpr std::array<StrView, 23u> kRequiredTokens = {
    "--color-cta-bg:",
    "--color-cta-text:",
    "--color-cta-border:",
    "--color-card-bg:",
    "--color-card-border:",
    "--color-card-text:",
    "--color-meta-bg:",
    "--color-meta-text:",
    "--tier-cta-weight:",
    "--tier-card-weight:",
    "--tier-meta-weight:",
    "--font-numeric-variant:",
    "--font-numeric-spacing:",
    "--font-numeric-size:",
    "--optical-play-nudge-x:",
    "--optical-icon-inset:",
    "--optical-badge-overshoot:",
    "--optical-cap-height-align:",
    "--optical-cap-height-offset:",
    "--safe-inset-top:",
    "--safe-inset-right:",
    "--safe-inset-bottom:",
    "--safe-inset-left:",
};

inline constexpr std::array<ColorPair, 7u> kContrastPairs = {{
    {.fg = "--color-text:", .bg = "--color-surface:"},
    {.fg = "--color-text:", .bg = "--color-surface-alt:"},
    {.fg = "--color-text-muted:", .bg = "--color-surface:"},
    {.fg = "--color-accent:", .bg = "--color-surface:"},
    {.fg = "--color-cta-text:", .bg = "--color-cta-bg:"},
    {.fg = "--color-card-text:", .bg = "--color-card-bg:"},
    {.fg = "--color-meta-text:", .bg = "--color-meta-bg:"},
}};

[[nodiscard]] inline std::optional<f64> ParseHexByte(StrView hex, usize offset) noexcept {
    u32 val = 0u;
    const StrView pair = hex.substr(offset, kChannelChars);
    const auto [ptr, ec] = std::from_chars(pair.data(), pair.data() + pair.size(), val, static_cast<int>(kHexBase));
    if (ec != std::errc{} || ptr != pair.data() + pair.size()) return std::nullopt;
    return static_cast<f64>(val) / kHexChannelMax;
}

[[nodiscard]] inline std::optional<Rgba> ParseHexColor(StrView hex) noexcept {
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1u);
    if (hex.size() != kRgbHexLen && hex.size() != kRgbaHexLen) return std::nullopt;
    const auto r = ParseHexByte(hex, 0u);
    const auto g = ParseHexByte(hex, kGreenOffset);
    const auto b = ParseHexByte(hex, kBlueOffset);
    const auto a = hex.size() == kRgbaHexLen ? ParseHexByte(hex, kAlphaOffset) : std::optional<f64>{1.0};
    if (!r || !g || !b || !a) return std::nullopt;
    return Rgba{.r = *r, .g = *g, .b = *b, .a = *a};
}

[[nodiscard]] inline Rgba CompositeOver(Rgba fg, Rgba bg) noexcept {
    const f64 inv = 1.0 - fg.a;
    return Rgba{.r = fg.r * fg.a + bg.r * inv, .g = fg.g * fg.a + bg.g * inv, .b = fg.b * fg.a + bg.b * inv, .a = 1.0};
}

[[nodiscard]] inline f64 Linearize(f64 c) noexcept {
    return c <= kSrgbLinearThreshold ? c / kSrgbLinearScale
                                     : std::pow((c + kSrgbGammaOffset) / kSrgbGammaScale, kSrgbGammaExp);
}

[[nodiscard]] inline f64 RelativeLuminance(Rgba c) noexcept {
    return kLumWeightR * Linearize(c.r) + kLumWeightG * Linearize(c.g) + kLumWeightB * Linearize(c.b);
}

[[nodiscard]] inline StrView FindTokenValue(StrView rcss_text, StrView token_name) noexcept {
    const usize key = rcss_text.find(token_name);
    if (key == StrView::npos) return {};
    usize start = key + token_name.size();
    while (start < rcss_text.size() &&
           (rcss_text[start] == ':' || rcss_text[start] == ' ' || rcss_text[start] == '\t')) {
        ++start;
    }
    const usize end = rcss_text.find(';', start);
    return end == StrView::npos ? StrView{} : rcss_text.substr(start, end - start);
}

inline void CheckTouchAndTokens(StrView rcss_text, std::vector<Str>& errors) {
    const StrView touch_val = FindTokenValue(rcss_text, kTouchTokenKey);
    if (touch_val.empty()) {
        errors.emplace_back("tokens.rcss missing --touch-min-size");
    } else if (const usize dp = touch_val.find("dp"); dp == StrView::npos) {
        errors.emplace_back("--touch-min-size must use dp units");
    } else {
        u32 value = 0u;
        const StrView digits = touch_val.substr(0u, dp);
        const auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        if (ec != std::errc{} || ptr != digits.data() + digits.size() || value < kMinTouchTargetDp) {
            errors.emplace_back("--touch-min-size must be >= 48dp");
        }
    }
    for (const StrView token : kRequiredTokens) {
        if (rcss_text.find(token) == StrView::npos) {
            errors.push_back(Str{"tokens.rcss missing required design token "} + Str{token});
        }
    }
}

inline void CheckWcagContrastPairs(StrView rcss_text, std::vector<Str>& errors) {
    const StrView backdrop = FindTokenValue(rcss_text, "--color-bg-backdrop:");
    const StrView resolved_backdrop = backdrop.empty() ? kBlackBackdrop : backdrop;
    for (const ColorPair& pair : kContrastPairs) {
        const StrView fg = FindTokenValue(rcss_text, pair.fg);
        const StrView bg = FindTokenValue(rcss_text, pair.bg);
        if (fg.empty() || bg.empty()) continue;
        if (UIScreenValidator::ComputeContrastRatio(fg, bg, resolved_backdrop) < kMinWcagAaRatio) {
            const StrView fg_name = pair.fg.substr(0u, pair.fg.size() - 1u);
            const StrView bg_name = pair.bg.substr(0u, pair.bg.size() - 1u);
            errors.push_back(Str{"WCAG AA contrast below 4.5:1 for "} + Str{fg_name} + " on " + Str{bg_name});
        }
    }
}

} // namespace bof3::ui::detail
