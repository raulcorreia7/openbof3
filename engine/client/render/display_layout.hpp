#pragma once

#include <engine/client/render/interpolation.hpp>
#include <engine/client/render/presentation.hpp>
#include <engine/core/constants.hpp>
#include <engine/core/scalars.hpp>

#include <array>
#include <numbers>

namespace client {

using core::f32;
using core::i32;
using core::kDefaultViewportHeight;
using core::kDefaultViewportWidth;
using core::u32;
using core::u8;
using core::usize;
using core::UVec2;
using core::Vec2;

inline constexpr f32 kStandard4x3Aspect = 4.0f / 3.0f;
inline constexpr f32 kWide16x10Aspect = 16.0f / 10.0f;
inline constexpr f32 kWide16x9Aspect = 16.0f / 9.0f;
inline constexpr f32 kMobileWideAspect = 18.0f / 9.0f;
inline constexpr f32 kUltrawide21x9Aspect = 21.0f / 9.0f;
inline constexpr f32 kMaxAutoWidescreenAspect = 4.0f;
inline constexpr f32 kSuperUltrawide32x9Aspect = 32.0f / 9.0f;
inline constexpr u32 kBaseLogicalHeightPx = 240u;
inline constexpr f32 kWidescreenDeadzone = 1.025f;
inline constexpr f32 kDefaultDisplayBaseVfovRad = std::numbers::pi_v<f32> / 3.0f;
inline constexpr f32 kMaxVertPlusVfovRad = 2.0f * std::numbers::pi_v<f32> / 3.0f;
inline constexpr f32 kMaxHorPlusHfovRad = 5.0f * std::numbers::pi_v<f32> / 6.0f;
inline constexpr usize kSafeInsetCount = 4u;

enum class AspectClass : u8 {
    Portrait,
    Square,
    Standard4x3,
    Wide16x10,
    Wide16x9,
    MobileWide,
    Ultrawide21x9,
    SuperUltrawide32x9,
};

struct DisplayRectPx {
    i32 x = 0;
    i32 y = 0;
    i32 w = 0;
    i32 h = 0;

    [[nodiscard]] constexpr bool operator==(const DisplayRectPx&) const noexcept = default;
    [[nodiscard]] constexpr bool IsEmpty() const noexcept { return w <= 0 || h <= 0; }
};

struct DisplayInput {
    i32 drawable_width = static_cast<i32>(kDefaultViewportWidth);
    i32 drawable_height = static_cast<i32>(kDefaultViewportHeight);
    i32 logical_width = static_cast<i32>(kDefaultViewportWidth);
    i32 logical_height = static_cast<i32>(kDefaultViewportHeight);
    DisplayRectPx safe_area_logical{};
    f32 display_scale = 1.0f;
    f32 pixel_aspect_ratio = 1.0f;
    f32 reference_aspect = kBaseAspectRatio;
    f32 max_hud_aspect = kUltrawide21x9Aspect;
    f32 base_vertical_fov_rad = kDefaultDisplayBaseVfovRad;

    [[nodiscard]] constexpr bool operator==(const DisplayInput&) const noexcept = default;
};

struct WidescreenLayout {
    DisplayRectPx drawable_rect{};
    DisplayRectPx safe_drawable_rect{};
    DisplayRectPx hud_safe_rect{};
    f32 physical_aspect = kBaseAspectRatio;
    f32 usable_aspect = kBaseAspectRatio;
    f32 ui_scale = 1.0f;
    // Density-independent safe-area insets ordered [top, right, bottom, left].
    std::array<f32, kSafeInsetCount> safe_insets_dp{};
    AspectClass aspect_class = AspectClass::Wide16x9;
    ViewportProjection projection{};

    [[nodiscard]] constexpr bool IsPortrait() const noexcept { return aspect_class == AspectClass::Portrait; }
    [[nodiscard]] constexpr bool IsWidescreen() const noexcept {
        switch (aspect_class) {
        case AspectClass::Wide16x10:
        case AspectClass::Wide16x9:
        case AspectClass::MobileWide:
        case AspectClass::Ultrawide21x9:
        case AspectClass::SuperUltrawide32x9:
            return true;
        case AspectClass::Portrait:
        case AspectClass::Square:
        case AspectClass::Standard4x3:
            return false;
        }
        return false;
    }
    [[nodiscard]] constexpr bool IsUltrawide() const noexcept {
        return aspect_class == AspectClass::Ultrawide21x9 || aspect_class == AspectClass::SuperUltrawide32x9;
    }
    [[nodiscard]] constexpr bool IsSuperUltrawide() const noexcept {
        return aspect_class == AspectClass::SuperUltrawide32x9;
    }
};

[[nodiscard]] WidescreenLayout DetectWidescreenLayout(const DisplayInput& input) noexcept;

struct ViewportPlan {
    DisplayRectPx swapchain_rect{};
    DisplayRectPx present_rect{};
    DisplayRectPx hud_safe_rect{};
    DisplayRectPx ui_4x3_rect{};
    UVec2 render_extent{};
    f32 game_aspect = kStandard4x3Aspect;
    f32 reference_aspect = kStandard4x3Aspect;
    u32 integer_scale = 1u;
    bool uses_offscreen_target = false;
};

enum class UiIsolationMode : u8 {
    NativeSafe = 0,
    Classic4x3ZeroOverscan = 1,
};

struct UiIsolationPlan {
    DisplayRectPx active_rect{};
    UVec2 logical_size{320u, kBaseLogicalHeightPx};
    UiIsolationMode mode = UiIsolationMode::NativeSafe;
    bool zero_overscan = false;
};

struct LogicalHitCoord {
    Vec2 logical{0.0f, 0.0f};
    Vec2 norm{0.0f, 0.0f};
    bool inside = false;
};

struct OverlayPointer {
    Vec2 pixels{};
    Vec2 logical{};
    bool inside = false;
};

[[nodiscard]] OverlayPointer MapOverlayPointer(Vec2 screen_px, const DisplayRectPx& rect, Vec2 widget_size) noexcept;

enum class PresentTargetKind : u8 {
    Gameplay3D = 0,
    FullscreenMovie,
    Classic2DMenu,
    Credits,
};

[[nodiscard]] constexpr bool CanUseWideDisplay(const DisplayConfig& config, PresentTargetKind target,
                                               bool camera_allow_widescreen = true) noexcept {
    if (config.aspect_mode == DisplayAspectMode::Classic4x3) return false;
    if (!camera_allow_widescreen) return false;
    return target == PresentTargetKind::Gameplay3D;
}

[[nodiscard]] ViewportPlan ResolveViewportPlan(const DisplayInput& display, const DisplayConfig& config,
                                               bool camera_allow_widescreen = true, u32 max_texture_dim = 0u) noexcept;

[[nodiscard]] inline ViewportPlan ResolveViewportPlan(const DisplayInput& display, const DisplayConfig& config,
                                                      PresentTargetKind target, bool camera_allow_widescreen = true,
                                                      u32 max_texture_dim = 0u) noexcept {
    return ResolveViewportPlan(display, config, CanUseWideDisplay(config, target, camera_allow_widescreen),
                               max_texture_dim);
}

struct ViewportPlanCache {
    DisplayInput input{};
    DisplayConfig config{};
    bool camera_allow_widescreen = true;
    u32 max_texture_dim = 0u;
    bool valid = false;
    ViewportPlan plan{};

    [[nodiscard]] const ViewportPlan& Resolve(const DisplayInput& display, const DisplayConfig& cfg,
                                              bool allow_widescreen = true, u32 max_dim = 0u) noexcept {
        if (valid && camera_allow_widescreen == allow_widescreen && max_texture_dim == max_dim && config == cfg &&
            input == display) {
            return plan;
        }
        input = display;
        config = cfg;
        camera_allow_widescreen = allow_widescreen;
        max_texture_dim = max_dim;
        plan = ResolveViewportPlan(display, cfg, allow_widescreen, max_dim);
        valid = true;
        return plan;
    }

    void Invalidate() noexcept { valid = false; }
};

[[nodiscard]] UiIsolationPlan ResolveUiIsolationPlan(const ViewportPlan& plan, UiIsolationMode mode,
                                                     u32 base_logical_height = kBaseLogicalHeightPx) noexcept;

[[nodiscard]] LogicalHitCoord ScreenToLogical(Vec2 screen_px, const DisplayRectPx& active_rect,
                                              Vec2 logical_size) noexcept;
[[nodiscard]] LogicalHitCoord ScreenToLogical(Vec2 screen_px, const ViewportPlan& plan,
                                              UiIsolationMode mode = UiIsolationMode::NativeSafe,
                                              u32 base_logical_height = kBaseLogicalHeightPx) noexcept;
[[nodiscard]] Vec2 LogicalToScreen(Vec2 logical_pos, const DisplayRectPx& active_rect, Vec2 logical_size) noexcept;

[[nodiscard]] Vec2 ResolveSceneCameraFocals(f32 base_focal, f32 render_aspect,
                                            f32 reference_aspect = kStandard4x3Aspect) noexcept;

struct WidescreenColumns {
    u32 base_width = 320u;
    u32 extra_per_side = 0u;
    u32 total_width = 320u;
    u32 guard_per_side = 0u;
    u32 ring_inset_extra = 0u;

    [[nodiscard]] constexpr bool operator==(const WidescreenColumns&) const noexcept = default;
};

[[nodiscard]] WidescreenColumns ComputeWidescreenColumns(f32 effective_aspect, f32 base_aspect = kStandard4x3Aspect,
                                                         bool integer_mode = false, bool enhanced_4x3 = false,
                                                         i32 safe_w = 0, i32 safe_h = 0) noexcept;

} // namespace client
