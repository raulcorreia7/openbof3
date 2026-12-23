#include <engine/client/display_layout.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace client {

namespace {

constexpr f32 kPortraitMaxAspect = 0.95f;
constexpr f32 kSquareMaxAspect = 1.15f;
constexpr f32 kWide16x10MaxAspect = 1.68f;
constexpr f32 kWide16x9MaxAspect = 1.90f;
constexpr f32 kMobileWideMaxAspect = 2.28f;
constexpr f32 kUltrawideMaxAspect = 3.00f;
constexpr f32 kMinUiScale = 0.25f;
constexpr f32 kMaxUiScale = 8.0f;
constexpr f32 kMinFovRad = 0.01f;
constexpr f32 kMaxFovRad = std::numbers::pi_v<f32> - 0.01f;
constexpr f32 kWidescreenMinAspect = kStandard4x3Aspect * kWidescreenDeadzone;

[[nodiscard]] constexpr i32 ScaleRationalRounded(i64 value, i64 num, i64 den) noexcept {
    if (den <= 0) return 0;
    const i64 prod = value * num;
    return static_cast<i32>((prod + (den / 2)) / den);
}

[[nodiscard]] f32 SanitizePositive(f32 value, f32 fallback) noexcept {
    return (std::isfinite(value) && value > 0.0f) ? value : fallback;
}

[[nodiscard]] AspectClass ClassifyAspect(f32 aspect) noexcept {
    if (aspect < kPortraitMaxAspect) return AspectClass::Portrait;
    if (aspect < kSquareMaxAspect) return AspectClass::Square;
    if (aspect <= kWidescreenMinAspect) return AspectClass::Standard4x3;
    if (aspect < kWide16x10MaxAspect) return AspectClass::Wide16x10;
    if (aspect < kWide16x9MaxAspect) return AspectClass::Wide16x9;
    if (aspect < kMobileWideMaxAspect) return AspectClass::MobileWide;
    if (aspect < kUltrawideMaxAspect) return AspectClass::Ultrawide21x9;
    return AspectClass::SuperUltrawide32x9;
}

struct MappedSafeArea {
    DisplayRectPx pixels{};
    std::array<f32, kSafeInsetCount> insets_dp{};
};

[[nodiscard]] MappedSafeArea MapSafeArea(DisplayRectPx safe_logical, i32 logical_w, i32 logical_h, i32 drawable_w,
                                         i32 drawable_h) noexcept {
    i64 sx0 = 0;
    i64 sy0 = 0;
    i64 sx1 = logical_w;
    i64 sy1 = logical_h;

    if (!safe_logical.IsEmpty()) {
        const i64 raw_x0 = safe_logical.x;
        const i64 raw_y0 = safe_logical.y;
        const i64 raw_x1 = raw_x0 + safe_logical.w;
        const i64 raw_y1 = raw_y0 + safe_logical.h;
        const i64 clamped_x0 = std::clamp<i64>(raw_x0, 0, logical_w);
        const i64 clamped_y0 = std::clamp<i64>(raw_y0, 0, logical_h);
        const i64 clamped_x1 = std::clamp<i64>(raw_x1, clamped_x0, logical_w);
        const i64 clamped_y1 = std::clamp<i64>(raw_y1, clamped_y0, logical_h);
        if (clamped_x1 > clamped_x0 && clamped_y1 > clamped_y0) {
            sx0 = clamped_x0;
            sy0 = clamped_y0;
            sx1 = clamped_x1;
            sy1 = clamped_y1;
        }
    }

    const i32 px0 = std::clamp(ScaleRationalRounded(sx0, drawable_w, logical_w), 0, drawable_w);
    const i32 py0 = std::clamp(ScaleRationalRounded(sy0, drawable_h, logical_h), 0, drawable_h);
    const i32 px1 = std::clamp(ScaleRationalRounded(sx1, drawable_w, logical_w), px0, drawable_w);
    const i32 py1 = std::clamp(ScaleRationalRounded(sy1, drawable_h, logical_h), py0, drawable_h);

    if (px1 <= px0 || py1 <= py0) {
        return MappedSafeArea{DisplayRectPx{0, 0, drawable_w, drawable_h}, {0.0f, 0.0f, 0.0f, 0.0f}};
    }

    // Insets ordered [top, right, bottom, left] in logical density-independent points.
    const std::array<f32, kSafeInsetCount> insets{
        static_cast<f32>(sy0),
        static_cast<f32>(logical_w - sx1),
        static_cast<f32>(logical_h - sy1),
        static_cast<f32>(sx0),
    };
    return MappedSafeArea{DisplayRectPx{px0, py0, px1 - px0, py1 - py0}, insets};
}

[[nodiscard]] DisplayRectPx ComputeHudSafeRect(DisplayRectPx safe_px, f32 usable_aspect, f32 max_hud_aspect,
                                               f32 par) noexcept {
    if (usable_aspect <= max_hud_aspect) {
        return safe_px;
    }
    const f64 max_width_f = static_cast<f64>(safe_px.h) * (static_cast<f64>(max_hud_aspect) / static_cast<f64>(par));
    const i32 max_w = std::clamp(static_cast<i32>(std::llround(max_width_f)), 1, safe_px.w);
    const i32 offset_x = (safe_px.w - max_w) / 2;
    return DisplayRectPx{safe_px.x + offset_x, safe_px.y, max_w, safe_px.h};
}

[[nodiscard]] ViewportProjection ComputeHybridProjection(f32 usable_aspect, f32 ref_aspect,
                                                         f32 base_vfov_rad) noexcept {
    const f32 base_vfov =
        std::isfinite(base_vfov_rad) ? std::clamp(base_vfov_rad, kMinFovRad, kMaxFovRad) : kDefaultDisplayBaseVfovRad;
    const f32 tan_half_base_v = std::tan(0.5f * base_vfov);

    if (usable_aspect >= ref_aspect) {
        const f32 hfov = std::clamp(2.0f * std::atan(tan_half_base_v * usable_aspect), kMinFovRad, kMaxHorPlusHfovRad);
        return ViewportProjection{usable_aspect, base_vfov, hfov, kDefaultGuardBandMargin, kDefaultGuardBandMargin};
    }

    const f32 tan_half_ref_h = tan_half_base_v * ref_aspect;
    const f32 needed_vfov = 2.0f * std::atan(tan_half_ref_h / usable_aspect);
    const f32 vfov_ceiling = std::max(base_vfov, kMaxVertPlusVfovRad);
    const f32 vfov = std::clamp(needed_vfov, base_vfov, vfov_ceiling);
    const f32 hfov =
        std::clamp(2.0f * std::atan(std::tan(0.5f * vfov) * usable_aspect), kMinFovRad, kMaxHorPlusHfovRad);
    return ViewportProjection{usable_aspect, vfov, hfov, kDefaultGuardBandMargin, kDefaultGuardBandMargin};
}

} // namespace

WidescreenLayout DetectWidescreenLayout(const DisplayInput& input) noexcept {
    const i32 drawable_w = input.drawable_width > 0 ? input.drawable_width : static_cast<i32>(kDefaultViewportWidth);
    const i32 drawable_h = input.drawable_height > 0 ? input.drawable_height : static_cast<i32>(kDefaultViewportHeight);
    const i32 logical_w = input.logical_width > 0 ? input.logical_width : drawable_w;
    const i32 logical_h = input.logical_height > 0 ? input.logical_height : drawable_h;
    const f32 par = SanitizePositive(input.pixel_aspect_ratio, 1.0f);
    const f32 ref_aspect = SanitizePositive(input.reference_aspect, kBaseAspectRatio);
    const f32 max_hud_aspect = SanitizePositive(input.max_hud_aspect, kUltrawide21x9Aspect);

    const f32 raw_scale = (std::isfinite(input.display_scale) && input.display_scale > 0.0f)
                              ? input.display_scale
                              : (static_cast<f32>(drawable_w) / static_cast<f32>(logical_w));
    const f32 ui_scale = std::clamp(SanitizePositive(raw_scale, 1.0f), kMinUiScale, kMaxUiScale);

    const MappedSafeArea safe = MapSafeArea(input.safe_area_logical, logical_w, logical_h, drawable_w, drawable_h);
    const f32 physical_aspect =
        SanitizePositive((static_cast<f32>(drawable_w) / static_cast<f32>(drawable_h)) * par, kBaseAspectRatio);
    const f32 usable_aspect =
        SanitizePositive((static_cast<f32>(safe.pixels.w) / static_cast<f32>(safe.pixels.h)) * par, physical_aspect);

    const AspectClass aspect_class = ClassifyAspect(physical_aspect);
    WidescreenLayout out{};
    out.drawable_rect = DisplayRectPx{0, 0, drawable_w, drawable_h};
    out.safe_drawable_rect = safe.pixels;
    out.hud_safe_rect = ComputeHudSafeRect(safe.pixels, usable_aspect, max_hud_aspect, par);
    out.physical_aspect = physical_aspect;
    out.usable_aspect = usable_aspect;
    out.ui_scale = ui_scale;
    out.safe_insets_dp = safe.insets_dp;
    out.aspect_class = aspect_class;
    out.is_widescreen = physical_aspect > kWidescreenMinAspect;
    out.is_ultrawide = aspect_class == AspectClass::Ultrawide21x9 || aspect_class == AspectClass::SuperUltrawide32x9;
    out.is_super_ultrawide = aspect_class == AspectClass::SuperUltrawide32x9;
    out.is_portrait = aspect_class == AspectClass::Portrait;
    out.projection = ComputeHybridProjection(usable_aspect, ref_aspect, input.base_vertical_fov_rad);
    return out;
}

} // namespace client
