#pragma once

// Curated native UI craft tokens, WCAG contrast validation, non-stretchy 1:1
// square-pixel layout solvers, and 8-slot Studio preview compare state.

#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>

namespace client::ui {

enum class LayoutDensityStyle : u8 {
    Modern = 0u,
    Compact,
    Handheld,
    Classic,
};

enum class UiThemePreset : u8 {
    ClassicRoyalBlue = 0u,
    Neutral,
};

enum class MotionFeelProfile : u8 {
    Instant = 0u,
    Crisp,
    Fluid,
};

enum class StudioDisclosureTier : u8 {
    Beginner = 0u,
    Creator,
    Engineer,
};

enum class StudioCompareMode : u8 {
    Off = 0u,
    Wipe,
    Blink,
    SplitLocked,
};

struct ThemePalette {
    Vec3 bg_surface{0.0f, 0.0f, 0.0f};
    Vec3 bg_elevated{0.0f, 0.0f, 0.0f};
    Vec3 text_primary{1.0f, 1.0f, 1.0f};
    Vec3 text_secondary{1.0f, 1.0f, 1.0f};
    Vec3 accent{1.0f, 1.0f, 1.0f};
    Vec3 hairline_rgb{1.0f, 1.0f, 1.0f};
    f32 hairline_alpha = 0.0f;
    Vec3 focus_pill_rgb{1.0f, 1.0f, 1.0f};
    f32 surface_alpha = 1.0f;
};

struct SurfaceStyleTokens {
    f32 corner_radius_px = 0.0f;
    f32 hairline_px = 1.0f;
    f32 hairline_alpha = 0.0f;
    f32 surface_alpha = 1.0f;
    f32 padding_x_px = 0.0f;
    f32 padding_y_px = 0.0f;
    f32 focus_pill_border_px = 2.0f;
    f32 focus_pill_radius_px = 0.0f;
    f32 spacing_px = 0.0f;
};

struct MotionTimingSpec {
    f32 transition_ms = 0.0f;
    f32 hover_ms = 0.0f;
    f32 focus_ring_ms = 0.0f;
    bool interruptible = true;
};

struct NonStretchyPanelRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
    f32 pixel_aspect = 1.0f;
    f32 uniform_scale = 1.0f;
};

struct StudioViewportMetrics {
    f32 viewport_x = 0.0f;
    f32 viewport_y = 0.0f;
    f32 viewport_w = 0.0f;
    f32 viewport_h = 0.0f;
    f32 area_ratio = 0.0f;
    f32 pixel_aspect = 1.0f;
};

// Strict 3-tier resolution independence:
//   game_res     != platform_res (physical swapchain backbuffer)
//                != client_res   (DPI-aware aspect-independent UI logical space).
// UI layout, HUD, fonts, and overlays depend strictly on platform_res and dp_ratio
// and are 100% invariant to internal game_res changes.
struct ResolutionSpaces {
    UVec2 game_res{1u, 1u};
    UVec2 platform_res{1u, 1u};
    Vec2 client_res{1.0f, 1.0f};
    f32 dp_ratio = 1.0f;
    f32 pixel_aspect = 1.0f;
    f32 body_font_px = 18.0f;
    f32 heading_font_px = 24.0f;
    f32 caption_font_px = 14.0f;
};

[[nodiscard]] bool IsHandheldViewport(UVec2 platform_res, f32 dp_ratio = 1.0f) noexcept;
[[nodiscard]] ResolutionSpaces ResolveResolutionSpaces(UVec2 game_res, UVec2 platform_res, f32 platform_dpi_scale,
                                                       LayoutDensityStyle density, f32 user_ui_scale = 1.0f) noexcept;

[[nodiscard]] f32 ComputeWcagRelativeLuminance(Vec3 srgb) noexcept;
[[nodiscard]] f32 ComputeWcagContrastRatio(Vec3 fg_srgb, Vec3 bg_srgb) noexcept;
[[nodiscard]] ThemePalette ResolveThemePalette(UiThemePreset preset = UiThemePreset::ClassicRoyalBlue) noexcept;
[[nodiscard]] SurfaceStyleTokens ResolveSurfaceStyle(LayoutDensityStyle density,
                                                     UiThemePreset theme = UiThemePreset::ClassicRoyalBlue) noexcept;
[[nodiscard]] MotionTimingSpec ResolveMotionTiming(MotionFeelProfile profile, bool reduced_motion) noexcept;

[[nodiscard]] NonStretchyPanelRect ComputeNonStretchyPanelRect(u32 viewport_w, u32 viewport_h,
                                                               LayoutDensityStyle density, bool is_preview_drawer,
                                                               bool smpte_title_safe = true) noexcept;

[[nodiscard]] StudioViewportMetrics ComputeStudioViewportLayout(u32 window_w, u32 window_h, StudioDisclosureTier tier,
                                                                bool focus_mode) noexcept;

class StudioPreviewCompare {
public:
    static constexpr usize kSnapshotSlotCount = 8u;

    struct CompareSlot {
        bool occupied = false;
        Str label{};
        u64 settings_hash = 0u;
        f32 gpu_ms = 0.0f;
    };

    void SetMode(StudioCompareMode mode) noexcept;
    [[nodiscard]] StudioCompareMode Mode() const noexcept { return m_mode; }

    void SetWipeRatio(f32 ratio) noexcept;
    [[nodiscard]] f32 WipeRatio() const noexcept { return m_wipe_ratio; }

    void ToggleBlink() noexcept;
    [[nodiscard]] bool BlinkShowingB() const noexcept { return m_blink_showing_b; }

    bool CaptureSnapshot(usize slot, StrView label, u64 settings_hash, f32 gpu_ms);
    bool SelectCompareSlots(usize slot_a, usize slot_b) noexcept;

    [[nodiscard]] const CompareSlot* Slot(usize slot) const noexcept;
    [[nodiscard]] usize SelectedSlotA() const noexcept { return m_slot_a; }
    [[nodiscard]] usize SelectedSlotB() const noexcept { return m_slot_b; }

    void SetLiveGpuMs(f32 gpu_ms) noexcept;
    [[nodiscard]] f32 LiveGpuMs() const noexcept { return m_live_gpu_ms; }

private:
    StudioCompareMode m_mode = StudioCompareMode::Off;
    f32 m_wipe_ratio = 0.5f;
    bool m_blink_showing_b = false;
    std::array<CompareSlot, kSnapshotSlotCount> m_slots{};
    usize m_slot_a = 0u;
    usize m_slot_b = 1u;
    f32 m_live_gpu_ms = 0.0f;
};

} // namespace client::ui
