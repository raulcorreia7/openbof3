#include <engine/client/render/display_layout.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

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
constexpr i64 kUnboundedEvenDimCeiling = static_cast<i64>(std::numeric_limits<i32>::max() & ~1);
constexpr u32 kMaxInternalScaleFactor = 8u;
constexpr f32 kDefaultSceneFocal = 1.6f;
constexpr f64 kNtscCrtPixelAspect = 128.0 / 105.0;
constexpr u32 kWidescreenBaseWidth = 320u;
constexpr u32 kWidescreenMaxExtraCols = 368u;
constexpr u32 kWidescreenGuardCols = 48u;
constexpr u32 kEnhanced4x3RingInsetExtra = 2u;
constexpr i32 kWidescreenBaseHeight = 240;

[[nodiscard]] u32 EvenDim(f64 value, u32 max_dim = 0u) noexcept {
    if (!std::isfinite(value) || value <= 2.0) return 2u;
    const i64 ceiling = max_dim > 0u ? static_cast<i64>(max_dim) : kUnboundedEvenDimCeiling;
    const i64 rounded = std::llround(value * 0.5) * 2;
    return static_cast<u32>(std::clamp<i64>(rounded, 2, std::max<i64>(2, ceiling)));
}

[[nodiscard]] UVec2 ClampExtentProportional(UVec2 extent, u32 max_dim) noexcept {
    if (max_dim == 0u || (extent.x <= max_dim && extent.y <= max_dim)) return extent;
    if (extent.x >= extent.y) {
        const u64 scaled_h = (static_cast<u64>(extent.y) * max_dim) / std::max(1u, extent.x);
        return UVec2{max_dim, static_cast<u32>(std::max<u64>(1u, scaled_h))};
    }
    const u64 scaled_w = (static_cast<u64>(extent.x) * max_dim) / std::max(1u, extent.y);
    return UVec2{static_cast<u32>(std::max<u64>(1u, scaled_w)), max_dim};
}

[[nodiscard]] f32 ResolveTargetAspect(DisplayAspectMode mode, f32 safe_aspect, f32 ref_aspect, f32 max_auto) noexcept {
    switch (mode) {
    case DisplayAspectMode::Classic4x3:
        return ref_aspect;
    case DisplayAspectMode::Wide16x10:
        return kWide16x10Aspect;
    case DisplayAspectMode::Wide16x9:
        return kWide16x9Aspect;
    case DisplayAspectMode::Ultrawide21x9:
        return kUltrawide21x9Aspect;
    case DisplayAspectMode::SuperWide32x9:
        return kSuperUltrawide32x9Aspect;
    case DisplayAspectMode::Auto:
        break;
    }
    if (safe_aspect > ref_aspect && safe_aspect <= ref_aspect * kWidescreenDeadzone) {
        return ref_aspect;
    }
    if (safe_aspect > max_auto) {
        return max_auto;
    }
    return safe_aspect;
}

[[nodiscard]] DisplayRectPx ComputeFitRect(DisplayRectPx safe_rect, f64 display_ratio,
                                           DisplayScaleMode scale_mode) noexcept {
    if (scale_mode == DisplayScaleMode::Fill || scale_mode == DisplayScaleMode::Stretch || safe_rect.IsEmpty()) {
        return safe_rect;
    }
    const f64 effective_ratio =
        (scale_mode == DisplayScaleMode::FitCrt) ? (display_ratio * kNtscCrtPixelAspect) : display_ratio;
    const f64 safe_ratio = static_cast<f64>(safe_rect.w) / static_cast<f64>(safe_rect.h);
    i32 fit_w = safe_rect.w;
    i32 fit_h = safe_rect.h;
    if (safe_ratio >= effective_ratio) {
        fit_w = std::clamp(static_cast<i32>(std::llround(static_cast<f64>(fit_h) * effective_ratio)), 1, safe_rect.w);
    } else {
        fit_h = std::clamp(static_cast<i32>(std::llround(static_cast<f64>(fit_w) / effective_ratio)), 1, safe_rect.h);
    }
    return DisplayRectPx{safe_rect.x + (safe_rect.w - fit_w) / 2, safe_rect.y + (safe_rect.h - fit_h) / 2, fit_w,
                         fit_h};
}

[[nodiscard]] DisplayRectPx CenterRectIn(DisplayRectPx outer, i32 w, i32 h) noexcept {
    const i32 cw = std::clamp(w, 1, std::max(1, outer.w));
    const i32 ch = std::clamp(h, 1, std::max(1, outer.h));
    return DisplayRectPx{outer.x + (outer.w - cw) / 2, outer.y + (outer.h - ch) / 2, cw, ch};
}

[[nodiscard]] UVec2 ResolveExplicitInternalExtent(const InternalResolution& res, f32 target_aspect, u32 base_h,
                                                  u32 max_texture_dim) noexcept {
    if (res.IsCustom()) {
        const UVec2 raw{std::max<u32>(res.custom_width, 1u), std::max<u32>(res.custom_height, 1u)};
        return ClampExtentProportional(raw, max_texture_dim);
    }
    const u32 factor = std::clamp(res.scale_factor, 1u, kMaxInternalScaleFactor);
    const u32 rh = std::max<u32>(factor * base_h, 1u);
    const u32 rw = EvenDim(static_cast<f64>(rh) * static_cast<f64>(target_aspect));
    return ClampExtentProportional(UVec2{rw, rh}, max_texture_dim);
}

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
    out.projection = ComputeHybridProjection(usable_aspect, ref_aspect, input.base_vertical_fov_rad);
    return out;
}

ViewportPlan ResolveViewportPlan(const DisplayInput& display, const DisplayConfig& config, bool camera_allow_widescreen,
                                 u32 max_texture_dim) noexcept {
    const i32 draw_w = display.drawable_width > 0 ? display.drawable_width : static_cast<i32>(kDefaultViewportWidth);
    const i32 draw_h = display.drawable_height > 0 ? display.drawable_height : static_cast<i32>(kDefaultViewportHeight);
    const i32 logical_w = display.logical_width > 0 ? display.logical_width : draw_w;
    const i32 logical_h = display.logical_height > 0 ? display.logical_height : draw_h;
    const f32 par = SanitizePositive(display.pixel_aspect_ratio, 1.0f);
    const f32 ref_aspect = SanitizePositive(config.reference_aspect, kStandard4x3Aspect);
    const f32 max_auto = std::max(ref_aspect, SanitizePositive(config.max_auto_aspect, kMaxAutoWidescreenAspect));
    const u32 base_h = config.base_logical_height > 0u ? config.base_logical_height : kBaseLogicalHeightPx;

    const DisplayRectPx swapchain_rect{0, 0, draw_w, draw_h};
    const DisplayRectPx safe_rect = MapSafeArea(display.safe_area_logical, logical_w, logical_h, draw_w, draw_h).pixels;
    const f32 safe_aspect =
        SanitizePositive((static_cast<f32>(safe_rect.w) / static_cast<f32>(safe_rect.h)) * par, ref_aspect);

    const DisplayAspectMode eff_mode = camera_allow_widescreen ? config.aspect_mode : DisplayAspectMode::Classic4x3;
    f32 target_aspect = ResolveTargetAspect(eff_mode, safe_aspect, ref_aspect, max_auto);
    if (eff_mode == DisplayAspectMode::Auto && config.internal_res.IsCustom()) {
        target_aspect = SanitizePositive(static_cast<f32>(config.internal_res.custom_width) /
                                             static_cast<f32>(config.internal_res.custom_height),
                                         target_aspect);
    }

    const f64 display_ratio = static_cast<f64>(target_aspect) / static_cast<f64>(par);
    const DisplayRectPx fit_rect = ComputeFitRect(safe_rect, display_ratio, config.scale_mode);

    ViewportPlan plan{};
    plan.swapchain_rect = swapchain_rect;
    plan.reference_aspect = ref_aspect;

    if (config.internal_res.IsNative()) {
        if (config.scale_mode == DisplayScaleMode::Integer) {
            const u32 base_w = EvenDim(static_cast<f64>(base_h) * display_ratio);
            const i32 kx = safe_rect.w / std::max<i32>(1, static_cast<i32>(base_w));
            const i32 ky = safe_rect.h / std::max<i32>(1, static_cast<i32>(base_h));
            const i32 k = std::max<i32>(1, std::min(kx, ky));
            const i32 int_h = std::min(safe_rect.h, k * static_cast<i32>(base_h));
            const i32 int_w = std::min(safe_rect.w, static_cast<i32>(EvenDim(static_cast<f64>(int_h) * display_ratio)));
            plan.integer_scale = static_cast<u32>(k);
            plan.present_rect = CenterRectIn(safe_rect, int_w, int_h);
            plan.render_extent = ClampExtentProportional(
                {static_cast<u32>(plan.present_rect.w), static_cast<u32>(plan.present_rect.h)}, max_texture_dim);
        } else {
            plan.present_rect = fit_rect;
            plan.render_extent =
                ClampExtentProportional({static_cast<u32>(fit_rect.w), static_cast<u32>(fit_rect.h)}, max_texture_dim);
        }
    } else {
        plan.render_extent = ResolveExplicitInternalExtent(config.internal_res, target_aspect, base_h, max_texture_dim);
        if (config.scale_mode == DisplayScaleMode::Integer && std::cmp_less_equal(plan.render_extent.x, safe_rect.w) &&
            std::cmp_less_equal(plan.render_extent.y, safe_rect.h)) {
            const i32 kx = safe_rect.w / static_cast<i32>(plan.render_extent.x);
            const i32 ky = safe_rect.h / static_cast<i32>(plan.render_extent.y);
            const i32 k = std::max<i32>(1, std::min(kx, ky));
            plan.integer_scale = static_cast<u32>(k);
            plan.present_rect = CenterRectIn(safe_rect, k * static_cast<i32>(plan.render_extent.x),
                                             k * static_cast<i32>(plan.render_extent.y));
        } else {
            plan.present_rect = fit_rect;
        }
    }

    plan.game_aspect = SanitizePositive(
        static_cast<f32>(plan.render_extent.x) / static_cast<f32>(std::max(1u, plan.render_extent.y)), target_aspect);
    plan.hud_safe_rect = ComputeHudSafeRect(plan.present_rect, plan.game_aspect, kUltrawide21x9Aspect, par);
    plan.ui_4x3_rect = ComputeFitRect(plan.present_rect, static_cast<f64>(kStandard4x3Aspect) / static_cast<f64>(par),
                                      DisplayScaleMode::Fit);
    plan.uses_offscreen_target = (plan.present_rect != swapchain_rect) ||
                                 std::cmp_not_equal(plan.render_extent.x, draw_w) ||
                                 std::cmp_not_equal(plan.render_extent.y, draw_h);
    return plan;
}

UiIsolationPlan ResolveUiIsolationPlan(const ViewportPlan& plan, UiIsolationMode mode,
                                       u32 base_logical_height) noexcept {
    const u32 logical_h = base_logical_height > 0u ? base_logical_height : kBaseLogicalHeightPx;
    if (mode == UiIsolationMode::Classic4x3ZeroOverscan) {
        const DisplayRectPx rect =
            !plan.ui_4x3_rect.IsEmpty()
                ? plan.ui_4x3_rect
                : ComputeFitRect(plan.present_rect, static_cast<f64>(kStandard4x3Aspect), DisplayScaleMode::Fit);
        const u32 native_4x3_w = EvenDim(static_cast<f64>(logical_h) * static_cast<f64>(kStandard4x3Aspect));
        return UiIsolationPlan{
            .active_rect = rect,
            .logical_size = UVec2{native_4x3_w, logical_h},
            .mode = mode,
            .zero_overscan = true,
        };
    }
    const DisplayRectPx rect = !plan.hud_safe_rect.IsEmpty() ? plan.hud_safe_rect : plan.present_rect;
    const f32 aspect = !rect.IsEmpty() ? (static_cast<f32>(rect.w) / static_cast<f32>(rect.h)) : kStandard4x3Aspect;
    const u32 logical_w = EvenDim(static_cast<f64>(logical_h) * static_cast<f64>(std::max(aspect, kStandard4x3Aspect)));
    return UiIsolationPlan{
        .active_rect = rect,
        .logical_size = UVec2{logical_w, logical_h},
        .mode = mode,
        .zero_overscan = false,
    };
}

LogicalHitCoord ScreenToLogical(Vec2 screen_px, const DisplayRectPx& active_rect, Vec2 logical_size) noexcept {
    if (active_rect.IsEmpty() || logical_size.x <= 0.0f || logical_size.y <= 0.0f || !std::isfinite(screen_px.x) ||
        !std::isfinite(screen_px.y)) {
        return {};
    }
    const f32 nx = (screen_px.x - static_cast<f32>(active_rect.x)) / static_cast<f32>(active_rect.w);
    const f32 ny = (screen_px.y - static_cast<f32>(active_rect.y)) / static_cast<f32>(active_rect.h);
    const bool inside = (nx >= 0.0f && nx <= 1.0f && ny >= 0.0f && ny <= 1.0f);
    return LogicalHitCoord{
        .logical = Vec2{nx * logical_size.x, ny * logical_size.y},
        .norm = Vec2{nx, ny},
        .inside = inside,
    };
}

OverlayPointer MapOverlayPointer(Vec2 screen_px, const DisplayRectPx& rect, Vec2 widget_size) noexcept {
    // Documents occupy physical presentation pixels. Mod widgets draw normalized
    // coordinates from their own DPI-aware layout, including drags outside the frame.
    const auto hit = ScreenToLogical(screen_px, rect, widget_size);
    const bool inside = hit.inside && hit.norm.x < 1.0f && hit.norm.y < 1.0f;
    return {inside ? screen_px - Vec2{rect.x, rect.y} : Vec2{-1.0f}, hit.logical, inside};
}

LogicalHitCoord ScreenToLogical(Vec2 screen_px, const ViewportPlan& plan, UiIsolationMode mode,
                                u32 base_logical_height) noexcept {
    const UiIsolationPlan iso = ResolveUiIsolationPlan(plan, mode, base_logical_height);
    return ScreenToLogical(screen_px, iso.active_rect,
                           Vec2{static_cast<f32>(iso.logical_size.x), static_cast<f32>(iso.logical_size.y)});
}

Vec2 LogicalToScreen(Vec2 logical_pos, const DisplayRectPx& active_rect, Vec2 logical_size) noexcept {
    if (active_rect.IsEmpty() || logical_size.x <= 0.0f || logical_size.y <= 0.0f) {
        return Vec2{0.0f, 0.0f};
    }
    const f32 nx = logical_pos.x / logical_size.x;
    const f32 ny = logical_pos.y / logical_size.y;
    return Vec2{static_cast<f32>(active_rect.x) + nx * static_cast<f32>(active_rect.w),
                static_cast<f32>(active_rect.y) + ny * static_cast<f32>(active_rect.h)};
}

Vec2 ResolveSceneCameraFocals(f32 base_focal, f32 render_aspect, f32 reference_aspect) noexcept {
    const f32 focal = SanitizePositive(base_focal, kDefaultSceneFocal);
    const f32 aspect = SanitizePositive(render_aspect, kStandard4x3Aspect);
    const f32 ref = SanitizePositive(reference_aspect, kStandard4x3Aspect);
    if (aspect >= ref) {
        return Vec2{focal / aspect, focal};
    }
    const f32 min_focal_y = 1.0f / std::tan(0.5f * kMaxVertPlusVfovRad);
    const f32 focal_x = focal / ref;
    const f32 focal_y = std::max(focal_x * aspect, min_focal_y);
    return Vec2{focal_y / aspect, focal_y};
}

WidescreenColumns ComputeWidescreenColumns(f32 effective_aspect, f32 base_aspect, bool integer_mode, bool enhanced_4x3,
                                           i32 safe_w, i32 safe_h) noexcept {
    const f32 base = SanitizePositive(base_aspect, kStandard4x3Aspect);
    const f32 eff = SanitizePositive(effective_aspect, base);

    WidescreenColumns out{};
    out.base_width = kWidescreenBaseWidth;

    constexpr u32 kRingInsetBaseCols = 128u;
    constexpr u32 kRingInsetCellCols = 20u;
    const auto compute_wide_ring_inset = [](u32 extra_cols) noexcept -> u32 {
        return (extra_cols + kRingInsetBaseCols + (kRingInsetCellCols - 1u)) / kRingInsetCellCols;
    };

    if (integer_mode && safe_w > 0 && safe_h >= kWidescreenBaseHeight) {
        const i32 k = std::max<i32>(1, safe_h / kWidescreenBaseHeight);
        const i32 residual = std::max<i32>(0, (safe_w / k) - static_cast<i32>(kWidescreenBaseWidth));
        const u32 extra = std::clamp<u32>(static_cast<u32>(residual / 2), 0u, kWidescreenMaxExtraCols);
        out.extra_per_side = extra;
        out.total_width = kWidescreenBaseWidth + 2u * extra;
        out.guard_per_side = extra > 0u ? kWidescreenGuardCols : 0u;
        if (extra > 0u) {
            out.ring_inset_extra = compute_wide_ring_inset(extra);
        } else {
            out.ring_inset_extra = enhanced_4x3 ? kEnhanced4x3RingInsetExtra : 0u;
        }
        return out;
    }

    if (eff <= base * kWidescreenDeadzone) {
        out.extra_per_side = 0u;
        out.total_width = kWidescreenBaseWidth;
        out.guard_per_side = 0u;
        out.ring_inset_extra = enhanced_4x3 ? kEnhanced4x3RingInsetExtra : 0u;
        return out;
    }

    const f64 raw_extra = std::round(160.0 * (static_cast<f64>(eff) / static_cast<f64>(base) - 1.0));
    const i64 extra_i64 = std::isfinite(raw_extra) ? static_cast<i64>(raw_extra) : 0;
    const u32 extra = static_cast<u32>(std::clamp<i64>(extra_i64, 0, static_cast<i64>(kWidescreenMaxExtraCols)));
    out.extra_per_side = extra;
    out.total_width = kWidescreenBaseWidth + 2u * extra;
    out.guard_per_side = extra > 0u ? kWidescreenGuardCols : 0u;
    out.ring_inset_extra = compute_wide_ring_inset(extra);
    return out;
}

} // namespace client
