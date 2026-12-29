#include <engine/client/ui/layout_craft.hpp>

#include <algorithm>
#include <cmath>

namespace client::ui {

namespace {

// WCAG 2.1 sRGB linearization and relative luminance coefficients.
constexpr f32 kSrgbLinearThreshold = 0.04045f;
constexpr f32 kSrgbLinearDivisor = 12.92f;
constexpr f32 kSrgbGammaOffset = 0.055f;
constexpr f32 kSrgbGammaScale = 1.055f;
constexpr f32 kSrgbGammaExponent = 2.4f;
constexpr f32 kWcagLuminanceRed = 0.2126f;
constexpr f32 kWcagLuminanceGreen = 0.7152f;
constexpr f32 kWcagLuminanceBlue = 0.0722f;
constexpr f32 kWcagContrastOffset = 0.05f;

// ClassicRoyalBlue palette tokens (classic royal-blue beveled chrome default).
constexpr Vec3 kClassicRoyalBgSurface{0.06f, 0.16f, 0.44f};
constexpr Vec3 kClassicRoyalBgElevated{0.10f, 0.24f, 0.58f};
constexpr Vec3 kClassicRoyalTextPrimary{1.0f, 1.0f, 1.0f};
constexpr Vec3 kClassicRoyalTextSecondary{0.86f, 0.91f, 0.98f};
constexpr Vec3 kClassicRoyalAccent{1.0f, 0.90f, 0.50f};
constexpr Vec3 kClassicRoyalHairline{0.90f, 0.93f, 0.99f};
constexpr f32 kClassicRoyalHairlineAlpha = 0.78f;
constexpr Vec3 kClassicRoyalFocusPill{1.0f, 0.95f, 0.66f};
constexpr f32 kClassicRoyalSurfaceAlpha = 0.95f;

// MidnightSlate palette tokens.
constexpr Vec3 kMidnightBgSurface{0.07f, 0.09f, 0.13f};
constexpr Vec3 kMidnightBgElevated{0.11f, 0.14f, 0.19f};
constexpr Vec3 kMidnightTextPrimary{0.94f, 0.96f, 0.98f};
constexpr Vec3 kMidnightTextSecondary{0.72f, 0.78f, 0.86f};
constexpr Vec3 kMidnightAccent{0.42f, 0.72f, 1.0f};
constexpr Vec3 kMidnightHairline{0.68f, 0.76f, 0.88f};
constexpr f32 kMidnightHairlineAlpha = 0.18f;
constexpr Vec3 kMidnightFocusPill{0.50f, 0.80f, 1.0f};
constexpr f32 kMidnightSurfaceAlpha = 0.92f;

// AzureCrystal palette tokens.
constexpr Vec3 kAzureBgSurface{0.06f, 0.10f, 0.18f};
constexpr Vec3 kAzureBgElevated{0.10f, 0.16f, 0.26f};
constexpr Vec3 kAzureTextPrimary{0.95f, 0.97f, 1.0f};
constexpr Vec3 kAzureTextSecondary{0.75f, 0.84f, 0.94f};
constexpr Vec3 kAzureAccent{0.35f, 0.84f, 0.98f};
constexpr Vec3 kAzureHairline{0.58f, 0.82f, 0.98f};
constexpr f32 kAzureHairlineAlpha = 0.22f;
constexpr Vec3 kAzureFocusPill{0.48f, 0.88f, 1.0f};
constexpr f32 kAzureSurfaceAlpha = 0.90f;

// WarmPaper palette tokens.
constexpr Vec3 kPaperBgSurface{0.96f, 0.94f, 0.90f};
constexpr Vec3 kPaperBgElevated{0.92f, 0.89f, 0.84f};
constexpr Vec3 kPaperTextPrimary{0.10f, 0.10f, 0.12f};
constexpr Vec3 kPaperTextSecondary{0.26f, 0.24f, 0.22f};
constexpr Vec3 kPaperAccent{0.10f, 0.34f, 0.62f};
constexpr Vec3 kPaperHairline{0.28f, 0.25f, 0.22f};
constexpr f32 kPaperHairlineAlpha = 0.20f;
constexpr Vec3 kPaperFocusPill{0.08f, 0.30f, 0.58f};
constexpr f32 kPaperSurfaceAlpha = 0.96f;

// HighContrast palette tokens (WCAG AAA >= 7.0:1).
constexpr Vec3 kHighContrastBgSurface{0.02f, 0.02f, 0.03f};
constexpr Vec3 kHighContrastBgElevated{0.08f, 0.08f, 0.10f};
constexpr Vec3 kHighContrastTextPrimary{1.0f, 1.0f, 1.0f};
constexpr Vec3 kHighContrastTextSecondary{0.90f, 0.92f, 0.96f};
constexpr Vec3 kHighContrastAccent{1.0f, 0.86f, 0.20f};
constexpr Vec3 kHighContrastHairline{0.92f, 0.92f, 0.96f};
constexpr f32 kHighContrastHairlineAlpha = 0.65f;
constexpr Vec3 kHighContrastFocusPill{1.0f, 0.92f, 0.30f};
constexpr f32 kHighContrastSurfaceAlpha = 1.0f;

// Surface geometry tokens per density.
constexpr f32 kModernCornerRadiusPx = 10.0f;
constexpr f32 kModernPaddingXPx = 16.0f;
constexpr f32 kModernPaddingYPx = 12.0f;
constexpr f32 kModernFocusRadiusPx = 8.0f;
constexpr f32 kModernSpacingPx = 10.0f;

constexpr f32 kCompactCornerRadiusPx = 6.0f;
constexpr f32 kCompactPaddingXPx = 10.0f;
constexpr f32 kCompactPaddingYPx = 8.0f;
constexpr f32 kCompactFocusRadiusPx = 5.0f;
constexpr f32 kCompactSpacingPx = 6.0f;

constexpr f32 kHandheldCornerRadiusPx = 12.0f;
constexpr f32 kHandheldPaddingXPx = 18.0f;
constexpr f32 kHandheldPaddingYPx = 14.0f;
constexpr f32 kHandheldFocusBorderPx = 3.0f;
constexpr f32 kHandheldFocusRadiusPx = 10.0f;
constexpr f32 kHandheldSpacingPx = 12.0f;

constexpr f32 kClassicCornerRadiusPx = 2.0f;
constexpr f32 kClassicPaddingXPx = 12.0f;
constexpr f32 kClassicPaddingYPx = 10.0f;
constexpr f32 kClassicFocusRadiusPx = 2.0f;
constexpr f32 kClassicSpacingPx = 8.0f;

constexpr f32 kHighContrastFocusBorderPx = 3.0f;

// Motion timing tokens (always <= 100 ms).
constexpr f32 kCrispTransitionMs = 65.0f;
constexpr f32 kCrispHoverMs = 45.0f;
constexpr f32 kCrispFocusRingMs = 55.0f;

constexpr f32 kFluidTransitionMs = 95.0f;
constexpr f32 kFluidHoverMs = 65.0f;
constexpr f32 kFluidFocusRingMs = 80.0f;

// Non-stretchy 1:1 layout solver constants.
constexpr f32 kReferenceViewportHeight = 1080.0f;
constexpr f32 kMinUniformScale = 0.5f;
constexpr f32 kMaxUniformScale = 2.0f;
constexpr f32 kSmpteTitleSafeMargin = 0.05f;
constexpr f32 kSmpteActionSafeMargin = 0.035f;
constexpr f32 kMaxDrawerViewportFraction = 0.27f;
constexpr f32 kMaxDrawerLogicalWidthPx = 500.0f;
constexpr f32 kMaxPanelLogicalWidthPx = 920.0f;
constexpr f32 kMaxPanelLogicalHeightPx = 760.0f;

constexpr f32 kDrawerWidthModernPx = 440.0f;
constexpr f32 kDrawerWidthCompactPx = 360.0f;
constexpr f32 kDrawerWidthHandheldPx = 480.0f;
constexpr f32 kDrawerWidthClassicPx = 400.0f;

constexpr f32 kPanelWidthModernPx = 760.0f;
constexpr f32 kPanelWidthCompactPx = 640.0f;
constexpr f32 kPanelWidthHandheldPx = 820.0f;
constexpr f32 kPanelWidthClassicPx = 700.0f;

constexpr f32 kPanelHeightModernPx = 640.0f;
constexpr f32 kPanelHeightCompactPx = 560.0f;
constexpr f32 kPanelHeightHandheldPx = 680.0f;
constexpr f32 kPanelHeightClassicPx = 600.0f;

// Studio viewport progressive disclosure chrome dimensions (at 1.0 scale).
constexpr f32 kStudioTopBarBeginnerPx = 44.0f;
constexpr f32 kStudioLeftRailBeginnerPx = 220.0f;
constexpr f32 kStudioRightInspectorBeginnerPx = 260.0f;
constexpr f32 kStudioBottomBarBeginnerPx = 28.0f;

constexpr f32 kStudioTopBarCreatorPx = 48.0f;
constexpr f32 kStudioLeftRailCreatorPx = 260.0f;
constexpr f32 kStudioRightInspectorCreatorPx = 300.0f;
constexpr f32 kStudioBottomBarCreatorPx = 140.0f;

constexpr f32 kStudioTopBarEngineerPx = 48.0f;
constexpr f32 kStudioLeftRailEngineerPx = 260.0f;
constexpr f32 kStudioRightInspectorEngineerPx = 320.0f;
constexpr f32 kStudioBottomBarEngineerPx = 160.0f;

constexpr f32 kMaxStudioSideChromeFraction = 0.40f;
constexpr f32 kMaxStudioVerticalChromeFraction = 0.35f;

// Preview compare wipe ratio clamps.
constexpr f32 kMinWipeRatio = 0.05f;
constexpr f32 kMaxWipeRatio = 0.95f;

[[nodiscard]] f32 LinearizeSrgbChannel(f32 channel) noexcept {
    const f32 clamped = std::clamp(channel, 0.0f, 1.0f);
    if (clamped <= kSrgbLinearThreshold) {
        return clamped / kSrgbLinearDivisor;
    }
    return std::pow((clamped + kSrgbGammaOffset) / kSrgbGammaScale, kSrgbGammaExponent);
}

[[nodiscard]] f32 DesiredPanelLogicalWidth(LayoutDensityStyle density, bool is_preview_drawer) noexcept {
    if (is_preview_drawer) {
        switch (density) {
        case LayoutDensityStyle::Modern:
            return kDrawerWidthModernPx;
        case LayoutDensityStyle::Compact:
            return kDrawerWidthCompactPx;
        case LayoutDensityStyle::Handheld:
            return kDrawerWidthHandheldPx;
        case LayoutDensityStyle::Classic:
            return kDrawerWidthClassicPx;
        }
    }
    switch (density) {
    case LayoutDensityStyle::Modern:
        return kPanelWidthModernPx;
    case LayoutDensityStyle::Compact:
        return kPanelWidthCompactPx;
    case LayoutDensityStyle::Handheld:
        return kPanelWidthHandheldPx;
    case LayoutDensityStyle::Classic:
        return kPanelWidthClassicPx;
    }
    return kPanelWidthModernPx;
}

[[nodiscard]] f32 DesiredPanelLogicalHeight(LayoutDensityStyle density) noexcept {
    switch (density) {
    case LayoutDensityStyle::Modern:
        return kPanelHeightModernPx;
    case LayoutDensityStyle::Compact:
        return kPanelHeightCompactPx;
    case LayoutDensityStyle::Handheld:
        return kPanelHeightHandheldPx;
    case LayoutDensityStyle::Classic:
        return kPanelHeightClassicPx;
    }
    return kPanelHeightModernPx;
}

struct StudioChromeInsets {
    f32 left = 0.0f;
    f32 right = 0.0f;
    f32 top = 0.0f;
    f32 bottom = 0.0f;
};

[[nodiscard]] StudioChromeInsets ResolveStudioChrome(StudioDisclosureTier tier) noexcept {
    switch (tier) {
    case StudioDisclosureTier::Beginner:
        return {.left = kStudioLeftRailBeginnerPx,
                .right = kStudioRightInspectorBeginnerPx,
                .top = kStudioTopBarBeginnerPx,
                .bottom = kStudioBottomBarBeginnerPx};
    case StudioDisclosureTier::Creator:
        return {.left = kStudioLeftRailCreatorPx,
                .right = kStudioRightInspectorCreatorPx,
                .top = kStudioTopBarCreatorPx,
                .bottom = kStudioBottomBarCreatorPx};
    case StudioDisclosureTier::Engineer:
        return {.left = kStudioLeftRailEngineerPx,
                .right = kStudioRightInspectorEngineerPx,
                .top = kStudioTopBarEngineerPx,
                .bottom = kStudioBottomBarEngineerPx};
    }
    return {.left = kStudioLeftRailCreatorPx,
            .right = kStudioRightInspectorCreatorPx,
            .top = kStudioTopBarCreatorPx,
            .bottom = kStudioBottomBarCreatorPx};
}

} // namespace

f32 ComputeWcagRelativeLuminance(Vec3 srgb) noexcept {
    const f32 r = LinearizeSrgbChannel(srgb.r);
    const f32 g = LinearizeSrgbChannel(srgb.g);
    const f32 b = LinearizeSrgbChannel(srgb.b);
    return (kWcagLuminanceRed * r) + (kWcagLuminanceGreen * g) + (kWcagLuminanceBlue * b);
}

f32 ComputeWcagContrastRatio(Vec3 fg_srgb, Vec3 bg_srgb) noexcept {
    const f32 lum_fg = ComputeWcagRelativeLuminance(fg_srgb);
    const f32 lum_bg = ComputeWcagRelativeLuminance(bg_srgb);
    const f32 lighter = std::max(lum_fg, lum_bg);
    const f32 darker = std::min(lum_fg, lum_bg);
    return (lighter + kWcagContrastOffset) / (darker + kWcagContrastOffset);
}

ThemePalette ResolveThemePalette(UiThemePreset preset) noexcept {
    switch (preset) {
    case UiThemePreset::ClassicRoyalBlue:
        return {.bg_surface = kClassicRoyalBgSurface,
                .bg_elevated = kClassicRoyalBgElevated,
                .text_primary = kClassicRoyalTextPrimary,
                .text_secondary = kClassicRoyalTextSecondary,
                .accent = kClassicRoyalAccent,
                .hairline_rgb = kClassicRoyalHairline,
                .hairline_alpha = kClassicRoyalHairlineAlpha,
                .focus_pill_rgb = kClassicRoyalFocusPill,
                .surface_alpha = kClassicRoyalSurfaceAlpha};
    case UiThemePreset::MidnightSlate:
        return {.bg_surface = kMidnightBgSurface,
                .bg_elevated = kMidnightBgElevated,
                .text_primary = kMidnightTextPrimary,
                .text_secondary = kMidnightTextSecondary,
                .accent = kMidnightAccent,
                .hairline_rgb = kMidnightHairline,
                .hairline_alpha = kMidnightHairlineAlpha,
                .focus_pill_rgb = kMidnightFocusPill,
                .surface_alpha = kMidnightSurfaceAlpha};
    case UiThemePreset::AzureCrystal:
        return {.bg_surface = kAzureBgSurface,
                .bg_elevated = kAzureBgElevated,
                .text_primary = kAzureTextPrimary,
                .text_secondary = kAzureTextSecondary,
                .accent = kAzureAccent,
                .hairline_rgb = kAzureHairline,
                .hairline_alpha = kAzureHairlineAlpha,
                .focus_pill_rgb = kAzureFocusPill,
                .surface_alpha = kAzureSurfaceAlpha};
    case UiThemePreset::WarmPaper:
        return {.bg_surface = kPaperBgSurface,
                .bg_elevated = kPaperBgElevated,
                .text_primary = kPaperTextPrimary,
                .text_secondary = kPaperTextSecondary,
                .accent = kPaperAccent,
                .hairline_rgb = kPaperHairline,
                .hairline_alpha = kPaperHairlineAlpha,
                .focus_pill_rgb = kPaperFocusPill,
                .surface_alpha = kPaperSurfaceAlpha};
    case UiThemePreset::HighContrast:
        return {.bg_surface = kHighContrastBgSurface,
                .bg_elevated = kHighContrastBgElevated,
                .text_primary = kHighContrastTextPrimary,
                .text_secondary = kHighContrastTextSecondary,
                .accent = kHighContrastAccent,
                .hairline_rgb = kHighContrastHairline,
                .hairline_alpha = kHighContrastHairlineAlpha,
                .focus_pill_rgb = kHighContrastFocusPill,
                .surface_alpha = kHighContrastSurfaceAlpha};
    }
    return ResolveThemePalette(UiThemePreset::ClassicRoyalBlue);
}

SurfaceStyleTokens ResolveSurfaceStyle(LayoutDensityStyle density, UiThemePreset theme) noexcept {
    const ThemePalette palette = ResolveThemePalette(theme);
    SurfaceStyleTokens tokens{};
    tokens.hairline_px = 1.0f;
    tokens.hairline_alpha = palette.hairline_alpha;
    tokens.surface_alpha = palette.surface_alpha;

    switch (density) {
    case LayoutDensityStyle::Modern:
        tokens.corner_radius_px = kModernCornerRadiusPx;
        tokens.padding_x_px = kModernPaddingXPx;
        tokens.padding_y_px = kModernPaddingYPx;
        tokens.focus_pill_border_px = 2.0f;
        tokens.focus_pill_radius_px = kModernFocusRadiusPx;
        tokens.spacing_px = kModernSpacingPx;
        break;
    case LayoutDensityStyle::Compact:
        tokens.corner_radius_px = kCompactCornerRadiusPx;
        tokens.padding_x_px = kCompactPaddingXPx;
        tokens.padding_y_px = kCompactPaddingYPx;
        tokens.focus_pill_border_px = 2.0f;
        tokens.focus_pill_radius_px = kCompactFocusRadiusPx;
        tokens.spacing_px = kCompactSpacingPx;
        break;
    case LayoutDensityStyle::Handheld:
        tokens.corner_radius_px = kHandheldCornerRadiusPx;
        tokens.padding_x_px = kHandheldPaddingXPx;
        tokens.padding_y_px = kHandheldPaddingYPx;
        tokens.focus_pill_border_px = kHandheldFocusBorderPx;
        tokens.focus_pill_radius_px = kHandheldFocusRadiusPx;
        tokens.spacing_px = kHandheldSpacingPx;
        break;
    case LayoutDensityStyle::Classic:
        tokens.corner_radius_px = kClassicCornerRadiusPx;
        tokens.padding_x_px = kClassicPaddingXPx;
        tokens.padding_y_px = kClassicPaddingYPx;
        tokens.focus_pill_border_px = 2.0f;
        tokens.focus_pill_radius_px = kClassicFocusRadiusPx;
        tokens.spacing_px = kClassicSpacingPx;
        break;
    }

    if (theme == UiThemePreset::HighContrast) {
        tokens.focus_pill_border_px = std::max(tokens.focus_pill_border_px, kHighContrastFocusBorderPx);
    }
    return tokens;
}

MotionTimingSpec ResolveMotionTiming(MotionFeelProfile profile, bool reduced_motion) noexcept {
    if (reduced_motion || profile == MotionFeelProfile::Instant) {
        return {.transition_ms = 0.0f, .hover_ms = 0.0f, .focus_ring_ms = 0.0f, .interruptible = true};
    }
    if (profile == MotionFeelProfile::Crisp) {
        return {.transition_ms = kCrispTransitionMs,
                .hover_ms = kCrispHoverMs,
                .focus_ring_ms = kCrispFocusRingMs,
                .interruptible = true};
    }
    return {.transition_ms = kFluidTransitionMs,
            .hover_ms = kFluidHoverMs,
            .focus_ring_ms = kFluidFocusRingMs,
            .interruptible = true};
}

NonStretchyPanelRect ComputeNonStretchyPanelRect(u32 viewport_w, u32 viewport_h, LayoutDensityStyle density,
                                                 bool is_preview_drawer, bool smpte_title_safe) noexcept {
    if (viewport_w == 0u || viewport_h == 0u) {
        return {};
    }

    const f32 vw = static_cast<f32>(viewport_w);
    const f32 vh = static_cast<f32>(viewport_h);
    const f32 scale = std::clamp(vh / kReferenceViewportHeight, kMinUniformScale, kMaxUniformScale);

    const f32 margin_ratio = smpte_title_safe ? kSmpteTitleSafeMargin : kSmpteActionSafeMargin;
    const f32 safe_x = vw * margin_ratio;
    const f32 safe_y = vh * margin_ratio;
    const f32 safe_w = vw - (2.0f * safe_x);
    const f32 safe_h = vh - (2.0f * safe_y);

    const f32 desired_w = DesiredPanelLogicalWidth(density, is_preview_drawer) * scale;
    if (is_preview_drawer) {
        const f32 max_drawer_w = std::min(vw * kMaxDrawerViewportFraction, kMaxDrawerLogicalWidthPx * scale);
        const f32 panel_w = std::min({desired_w, max_drawer_w, safe_w});
        return {.x = safe_x + (safe_w - panel_w),
                .y = safe_y,
                .w = panel_w,
                .h = safe_h,
                .pixel_aspect = 1.0f,
                .uniform_scale = scale};
    }

    const f32 max_panel_w = kMaxPanelLogicalWidthPx * scale;
    const f32 max_panel_h = kMaxPanelLogicalHeightPx * scale;
    const f32 desired_h = DesiredPanelLogicalHeight(density) * scale;
    const f32 panel_w = std::min({desired_w, max_panel_w, safe_w});
    const f32 panel_h = std::min({desired_h, max_panel_h, safe_h});
    return {.x = safe_x + ((safe_w - panel_w) * 0.5f),
            .y = safe_y + ((safe_h - panel_h) * 0.5f),
            .w = panel_w,
            .h = panel_h,
            .pixel_aspect = 1.0f,
            .uniform_scale = scale};
}

StudioViewportMetrics ComputeStudioViewportLayout(u32 window_w, u32 window_h, StudioDisclosureTier tier,
                                                  bool focus_mode) noexcept {
    if (window_w == 0u || window_h == 0u) {
        return {};
    }

    const f32 ww = static_cast<f32>(window_w);
    const f32 wh = static_cast<f32>(window_h);
    if (focus_mode) {
        return {.viewport_x = 0.0f,
                .viewport_y = 0.0f,
                .viewport_w = ww,
                .viewport_h = wh,
                .area_ratio = 1.0f,
                .pixel_aspect = 1.0f};
    }

    const StudioChromeInsets chrome = ResolveStudioChrome(tier);
    const f32 max_side_total = ww * kMaxStudioSideChromeFraction;
    const f32 raw_side_total = chrome.left + chrome.right;
    const f32 side_scale =
        (raw_side_total > max_side_total && raw_side_total > 0.0f) ? (max_side_total / raw_side_total) : 1.0f;
    const f32 left_px = chrome.left * side_scale;
    const f32 right_px = chrome.right * side_scale;

    const f32 max_vert_total = wh * kMaxStudioVerticalChromeFraction;
    const f32 raw_vert_total = chrome.top + chrome.bottom;
    const f32 vert_scale =
        (raw_vert_total > max_vert_total && raw_vert_total > 0.0f) ? (max_vert_total / raw_vert_total) : 1.0f;
    const f32 top_px = chrome.top * vert_scale;
    const f32 bottom_px = chrome.bottom * vert_scale;

    const f32 vp_w = std::max(0.0f, ww - left_px - right_px);
    const f32 vp_h = std::max(0.0f, wh - top_px - bottom_px);
    const f32 area_ratio = (vp_w * vp_h) / (ww * wh);

    return {.viewport_x = left_px,
            .viewport_y = top_px,
            .viewport_w = vp_w,
            .viewport_h = vp_h,
            .area_ratio = area_ratio,
            .pixel_aspect = 1.0f};
}

void StudioPreviewCompare::SetMode(StudioCompareMode mode) noexcept {
    m_mode = mode;
}

void StudioPreviewCompare::SetWipeRatio(f32 ratio) noexcept {
    m_wipe_ratio = std::clamp(ratio, kMinWipeRatio, kMaxWipeRatio);
}

void StudioPreviewCompare::ToggleBlink() noexcept {
    m_blink_showing_b = !m_blink_showing_b;
}

bool StudioPreviewCompare::CaptureSnapshot(usize slot, StrView label, u64 settings_hash, f32 gpu_ms) {
    if (slot >= kSnapshotSlotCount) {
        return false;
    }
    CompareSlot& target = m_slots[slot];
    target.occupied = true;
    target.label = Str{label};
    target.settings_hash = settings_hash;
    target.gpu_ms = std::max(0.0f, gpu_ms);
    return true;
}

bool StudioPreviewCompare::SelectCompareSlots(usize slot_a, usize slot_b) noexcept {
    if (slot_a >= kSnapshotSlotCount || slot_b >= kSnapshotSlotCount) {
        return false;
    }
    m_slot_a = slot_a;
    m_slot_b = slot_b;
    return true;
}

const StudioPreviewCompare::CompareSlot* StudioPreviewCompare::Slot(usize slot) const noexcept {
    if (slot >= kSnapshotSlotCount) {
        return nullptr;
    }
    return &m_slots[slot];
}

void StudioPreviewCompare::SetLiveGpuMs(f32 gpu_ms) noexcept {
    m_live_gpu_ms = std::max(0.0f, gpu_ms);
}

ResolutionSpaces ResolveResolutionSpaces(UVec2 game_res, UVec2 platform_res, f32 platform_dpi_scale,
                                         LayoutDensityStyle density, f32 user_ui_scale) noexcept {
    constexpr f32 kMinDpRatio = 0.5f;
    constexpr f32 kMaxDpRatio = 4.0f;
    constexpr f32 kMinUserScale = 0.75f;
    constexpr f32 kMaxUserScale = 2.0f;
    constexpr u32 kHandheldMaxWidth = 1280u;
    constexpr u32 kHandheldMaxHeight = 800u;
    constexpr f32 kModernBodyDp = 16.0f;
    constexpr f32 kCompactBodyDp = 15.0f;
    constexpr f32 kHandheldMinBodyPx = 18.0f;
    constexpr f32 kHeadingScale = 1.35f;
    constexpr f32 kCaptionScale = 0.85f;
    constexpr f32 kMinCaptionPx = 13.0f;

    const UVec2 safe_game{std::max(1u, game_res.x), std::max(1u, game_res.y)};
    const UVec2 safe_platform{std::max(1u, platform_res.x), std::max(1u, platform_res.y)};
    const f32 safe_dpi = std::clamp(platform_dpi_scale > 0.0f ? platform_dpi_scale : 1.0f, kMinDpRatio, kMaxDpRatio);
    const f32 safe_user = std::clamp(user_ui_scale > 0.0f ? user_ui_scale : 1.0f, kMinUserScale, kMaxUserScale);
    const f32 dp_ratio = std::clamp(safe_dpi * safe_user, kMinDpRatio, kMaxDpRatio);

    const bool handheld_display = density == LayoutDensityStyle::Handheld ||
                                  (safe_platform.x <= kHandheldMaxWidth && safe_platform.y <= kHandheldMaxHeight);
    f32 base_body_dp = kModernBodyDp;
    if (density == LayoutDensityStyle::Compact) {
        base_body_dp = kCompactBodyDp;
    } else if (handheld_display) {
        base_body_dp = kHandheldMinBodyPx;
    }
    const f32 body_px = std::max(base_body_dp * dp_ratio, handheld_display ? kHandheldMinBodyPx : kModernBodyDp);
    return ResolutionSpaces{
        .game_res = safe_game,
        .platform_res = safe_platform,
        .client_res = Vec2{static_cast<f32>(safe_platform.x) / dp_ratio, static_cast<f32>(safe_platform.y) / dp_ratio},
        .dp_ratio = dp_ratio,
        .pixel_aspect = 1.0f,
        .body_font_px = body_px,
        .heading_font_px = body_px * kHeadingScale,
        .caption_font_px = std::max(body_px * kCaptionScale, kMinCaptionPx),
    };
}

} // namespace client::ui
