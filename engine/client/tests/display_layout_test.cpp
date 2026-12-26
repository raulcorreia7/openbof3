#include <engine/client/display_layout.hpp>
#include <engine/client/platform.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace {

using namespace client;

struct DeviceCase {
    cstr name;
    i32 draw_w;
    i32 draw_h;
    i32 log_w;
    i32 log_h;
    DisplayRectPx safe_logical;
    f32 scale;
    AspectClass expected_class;
    bool expected_wide;
    bool expected_ultra;
    bool expected_super;
    bool expected_portrait;
};

[[nodiscard]] DisplayInput MakeInput(const DeviceCase& dc) noexcept {
    DisplayInput in{};
    in.drawable_width = dc.draw_w;
    in.drawable_height = dc.draw_h;
    in.logical_width = dc.log_w;
    in.logical_height = dc.log_h;
    in.safe_area_logical = dc.safe_logical;
    in.display_scale = dc.scale;
    return in;
}

TEST_CASE("display_layout: multi-device aspect matrix and deadzone") {
    constexpr std::array<DeviceCase, 18> kDevices = {{
        {"4:3 CRT", 1024, 768, 1024, 768, {}, 1.0f, AspectClass::Standard4x3, false, false, false, false},
        {"5:4 Desktop", 1280, 1024, 1280, 1024, {}, 1.0f, AspectClass::Standard4x3, false, false, false, false},
        {"iPad 4:3", 2048, 1536, 1024, 768, {}, 2.0f, AspectClass::Standard4x3, false, false, false, false},
        {"Samsung Z Fold", 2176, 1812, 837, 697, {}, 2.6f, AspectClass::Standard4x3, false, false, false, false},
        {"Surface 3:2", 2256, 1504, 1504, 1003, {}, 1.5f, AspectClass::Wide16x10, true, false, false, false},
        {"Steam Deck 16:10", 1280, 800, 1280, 800, {}, 1.0f, AspectClass::Wide16x10, true, false, false, false},
        {"MacBook Pro 2x", 3024, 1964, 1512, 982, {}, 2.0f, AspectClass::Wide16x10, true, false, false, false},
        {"Laptop 1366x768", 1366, 768, 1366, 768, {}, 1.0f, AspectClass::Wide16x9, true, false, false, false},
        {"1080p 16:9", 1920, 1080, 1920, 1080, {}, 1.0f, AspectClass::Wide16x9, true, false, false, false},
        {"4K 1.5x", 3840, 2160, 2560, 1440, {}, 1.5f, AspectClass::Wide16x9, true, false, false, false},
        {"4K 2x", 3840, 2160, 1920, 1080, {}, 2.0f, AspectClass::Wide16x9, true, false, false, false},
        {"Android 18:9", 2160, 1080, 1080, 540, {}, 2.0f, AspectClass::MobileWide, true, false, false, false},
        {"Android 20:9", 2400, 1080, 873, 393, {}, 2.75f, AspectClass::MobileWide, true, false, false, false},
        {"iPhone 19.5:9", 2796, 1290, 932, 430, {}, 3.0f, AspectClass::MobileWide, true, false, false, false},
        {"21:9 2560x1080", 2560, 1080, 2560, 1080, {}, 1.0f, AspectClass::Ultrawide21x9, true, true, false, false},
        {"21:9 3440x1440", 3440, 1440, 3440, 1440, {}, 1.0f, AspectClass::Ultrawide21x9, true, true, false, false},
        {"21:9 3840x1600", 3840, 1600, 3840, 1600, {}, 1.0f, AspectClass::Ultrawide21x9, true, true, false, false},
        {"32:10 3840x1200", 3840, 1200, 3840, 1200, {}, 1.0f, AspectClass::SuperUltrawide32x9, true, true, true, false},
    }};

    for (const auto& dc : kDevices) {
        CAPTURE(dc.name);
        const WidescreenLayout layout = DetectWidescreenLayout(MakeInput(dc));
        CHECK(layout.aspect_class == dc.expected_class);
        CHECK(layout.IsWidescreen() == dc.expected_wide);
        CHECK(layout.IsUltrawide() == dc.expected_ultra);
        CHECK(layout.IsSuperUltrawide() == dc.expected_super);
        CHECK(layout.IsPortrait() == dc.expected_portrait);
        CHECK(layout.drawable_rect == DisplayRectPx{0, 0, dc.draw_w, dc.draw_h});
        CHECK(layout.safe_drawable_rect == layout.drawable_rect);
        CHECK(layout.ui_scale == doctest::Approx(dc.scale));
        CHECK(std::isfinite(layout.projection.vertical_fov_rad));
        CHECK(std::isfinite(layout.projection.horizontal_fov_rad));
    }

    // 1:1 square sits cleanly in Square and is not widescreen or portrait.
    DisplayInput sq{};
    sq.drawable_width = 1080;
    sq.drawable_height = 1080;
    sq.logical_width = 1080;
    sq.logical_height = 1080;
    const auto sq_layout = DetectWidescreenLayout(sq);
    CHECK(sq_layout.aspect_class == AspectClass::Square);
    CHECK_FALSE(sq_layout.IsWidescreen());
    CHECK_FALSE(sq_layout.IsPortrait());

    // Deadzone boundary: 4:3 * 1.025 stays non-widescreen, just above switches to widescreen.
    DisplayInput at_dz{};
    at_dz.drawable_width = 4100;
    at_dz.drawable_height = 3000;
    at_dz.logical_width = 4100;
    at_dz.logical_height = 3000;
    CHECK_FALSE(DetectWidescreenLayout(at_dz).IsWidescreen());

    at_dz.drawable_width = 4101;
    CHECK(DetectWidescreenLayout(at_dz).IsWidescreen());
}

TEST_CASE("display_layout: odyssey g9 32:9 centers 21:9 hud safe rect") {
    DisplayInput in{};
    in.drawable_width = 5120;
    in.drawable_height = 1440;
    in.logical_width = 5120;
    in.logical_height = 1440;
    const WidescreenLayout layout = DetectWidescreenLayout(in);

    CHECK(layout.aspect_class == AspectClass::SuperUltrawide32x9);
    CHECK(layout.IsWidescreen());
    CHECK(layout.IsUltrawide());
    CHECK(layout.IsSuperUltrawide());
    CHECK_FALSE(layout.IsPortrait());
    CHECK(layout.drawable_rect == DisplayRectPx{0, 0, 5120, 1440});
    CHECK(layout.safe_drawable_rect == DisplayRectPx{0, 0, 5120, 1440});
    CHECK(layout.hud_safe_rect == DisplayRectPx{880, 0, 3360, 1440});
    CHECK(layout.projection.vertical_fov_rad == doctest::Approx(in.base_vertical_fov_rad));
    CHECK(layout.projection.horizontal_fov_rad > 2.0f);
}

TEST_CASE("display_layout: mobile cutouts, dynamic island, and gesture bars") {
    // Android 20:9 (2400x1080 @ 2.75x) with left punch-hole cutout and bottom gesture bar.
    DisplayInput android{};
    android.drawable_width = 2400;
    android.drawable_height = 1080;
    android.logical_width = 873;
    android.logical_height = 393;
    android.safe_area_logical = DisplayRectPx{36, 0, 837, 377};
    android.display_scale = 2.75f;
    const WidescreenLayout a_layout = DetectWidescreenLayout(android);
    CHECK(a_layout.aspect_class == AspectClass::MobileWide);
    CHECK(a_layout.IsWidescreen());
    CHECK(a_layout.safe_insets_dp == std::array<f32, 4>{0.0f, 0.0f, 16.0f, 36.0f});
    CHECK(a_layout.safe_drawable_rect.x == 99);
    CHECK(a_layout.safe_drawable_rect.y == 0);
    CHECK(a_layout.safe_drawable_rect.w == 2301);
    CHECK(a_layout.safe_drawable_rect.h == 1036);
    CHECK(a_layout.usable_aspect == doctest::Approx(2301.0f / 1036.0f));

    // iPhone 19.5:9 (2796x1290 @ 3x) with Dynamic Island on both sides and home indicator.
    DisplayInput iphone{};
    iphone.drawable_width = 2796;
    iphone.drawable_height = 1290;
    iphone.logical_width = 932;
    iphone.logical_height = 430;
    iphone.safe_area_logical = DisplayRectPx{59, 0, 814, 409};
    iphone.display_scale = 3.0f;
    const WidescreenLayout i_layout = DetectWidescreenLayout(iphone);
    CHECK(i_layout.aspect_class == AspectClass::MobileWide);
    CHECK(i_layout.safe_insets_dp == std::array<f32, 4>{0.0f, 59.0f, 21.0f, 59.0f});
    CHECK(i_layout.safe_drawable_rect == DisplayRectPx{177, 0, 2442, 1227});
    CHECK(i_layout.hud_safe_rect == i_layout.safe_drawable_rect);
    CHECK(i_layout.ui_scale == doctest::Approx(3.0f));
}

TEST_CASE("display_layout: portrait phones and hybrid vert-plus fov protection") {
    const f32 base_vfov = kDefaultDisplayBaseVfovRad;
    const f32 ref_hfov = 2.0f * std::atan(std::tan(0.5f * base_vfov) * kBaseAspectRatio);

    // 4:3 and Steam Deck 16:10 preserve exact horizontal FOV floor via Vert+.
    for (const auto& [w, h] : std::array<std::pair<i32, i32>, 2>{{{1024, 768}, {1280, 800}}}) {
        DisplayInput in{};
        in.drawable_width = w;
        in.drawable_height = h;
        in.logical_width = w;
        in.logical_height = h;
        const auto layout = DetectWidescreenLayout(in);
        CHECK(layout.projection.vertical_fov_rad > base_vfov);
        CHECK(layout.projection.horizontal_fov_rad == doctest::Approx(ref_hfov).epsilon(1e-4f));
    }

    // Portrait phones (1080x1920, 1080x2400) expand vfov up to kMaxVertPlusVfovRad.
    for (const auto& [w, h] : std::array<std::pair<i32, i32>, 2>{{{1080, 1920}, {1080, 2400}}}) {
        DisplayInput in{};
        in.drawable_width = w;
        in.drawable_height = h;
        in.logical_width = w;
        in.logical_height = h;
        const auto layout = DetectWidescreenLayout(in);
        CHECK(layout.aspect_class == AspectClass::Portrait);
        CHECK(layout.IsPortrait());
        CHECK_FALSE(layout.IsWidescreen());
        CHECK(layout.projection.vertical_fov_rad > base_vfov);
        CHECK(layout.projection.vertical_fov_rad <= kMaxVertPlusVfovRad + 1e-5f);
        const f32 naive_hfov = 2.0f * std::atan(std::tan(0.5f * base_vfov) * layout.usable_aspect);
        CHECK(layout.projection.horizontal_fov_rad > naive_hfov * 1.5f);
    }

    // Extreme Hor+ strip stays clamped safely below PI radians.
    DisplayInput strip{};
    strip.drawable_width = 16000;
    strip.drawable_height = 600;
    strip.logical_width = 16000;
    strip.logical_height = 600;
    const auto strip_layout = DetectWidescreenLayout(strip);
    CHECK(strip_layout.projection.vertical_fov_rad == doctest::Approx(base_vfov));
    CHECK(strip_layout.projection.horizontal_fov_rad <= kMaxHorPlusHfovRad + 1e-5f);
}

TEST_CASE("display_layout: non-square pixel aspect ratio and degenerate inputs") {
    // 1440x1080 anamorphic with PAR 4/3 has 16:9 physical aspect.
    DisplayInput anamorphic{};
    anamorphic.drawable_width = 1440;
    anamorphic.drawable_height = 1080;
    anamorphic.logical_width = 1440;
    anamorphic.logical_height = 1080;
    anamorphic.pixel_aspect_ratio = 4.0f / 3.0f;
    const auto ana_layout = DetectWidescreenLayout(anamorphic);
    CHECK(ana_layout.physical_aspect == doctest::Approx(16.0f / 9.0f));
    CHECK(ana_layout.aspect_class == AspectClass::Wide16x9);
    CHECK(ana_layout.IsWidescreen());

    // Zero, negative, and NaN inputs degrade safely without UB or non-finite values.
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    DisplayInput bad{};
    bad.drawable_width = 0;
    bad.drawable_height = -10;
    bad.logical_width = 0;
    bad.logical_height = 0;
    bad.safe_area_logical = DisplayRectPx{5000, 5000, 100, 100};
    bad.display_scale = nan;
    bad.pixel_aspect_ratio = nan;
    bad.reference_aspect = -1.0f;
    bad.max_hud_aspect = 0.0f;
    bad.base_vertical_fov_rad = nan;
    const auto safe = DetectWidescreenLayout(bad);
    CHECK(safe.drawable_rect == DisplayRectPx{0, 0, 1280, 720});
    CHECK(safe.safe_drawable_rect == safe.drawable_rect);
    CHECK(safe.hud_safe_rect == safe.drawable_rect);
    CHECK(std::isfinite(safe.physical_aspect));
    CHECK(std::isfinite(safe.usable_aspect));
    CHECK(std::isfinite(safe.ui_scale));
    CHECK(safe.ui_scale == doctest::Approx(1.0f));
    CHECK(std::isfinite(safe.projection.vertical_fov_rad));
    CHECK(std::isfinite(safe.projection.horizontal_fov_rad));

    // Headless platform exposes matching initial display layout.
    HeadlessPlatform headless;
    WindowDesc desc{};
    desc.width = 2560u;
    desc.height = 1080u;
    REQUIRE(headless.Initialize(desc));
    CHECK(headless.CurrentDisplayLayout().aspect_class == AspectClass::Ultrawide21x9);
    CHECK(headless.CurrentDisplayInput().drawable_width == 2560);

#if defined(ENGINE_HAS_SDL3)
    SDLWindowPlatform sdl;
    desc.title = "Display Layout SDL Test";
    desc.width = 640u;
    desc.height = 360u;
    desc.headless = false;
    REQUIRE(sdl.Initialize(desc));
    CHECK(sdl.CurrentDisplayInput().drawable_width > 0);
    SDL_Event resize{};
    resize.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
    resize.window.data1 = 3440;
    resize.window.data2 = 1440;
    REQUIRE(SDL_PushEvent(&resize));
    sdl.PollEvents();
    CHECK(sdl.CurrentDisplayLayout().aspect_class == AspectClass::Ultrawide21x9);
    CHECK(sdl.CurrentDisplayLayout().IsUltrawide());
    sdl.Shutdown();
#endif
}

constexpr bool CheckAspectClassQueries(AspectClass cls, bool portrait, bool wide, bool ultra, bool super) noexcept {
    WidescreenLayout layout{};
    layout.aspect_class = cls;
    return layout.IsPortrait() == portrait && layout.IsWidescreen() == wide && layout.IsUltrawide() == ultra &&
           layout.IsSuperUltrawide() == super;
}

static_assert(CheckAspectClassQueries(AspectClass::Portrait, true, false, false, false));
static_assert(CheckAspectClassQueries(AspectClass::Square, false, false, false, false));
static_assert(CheckAspectClassQueries(AspectClass::Standard4x3, false, false, false, false));
static_assert(CheckAspectClassQueries(AspectClass::Wide16x10, false, true, false, false));
static_assert(CheckAspectClassQueries(AspectClass::Wide16x9, false, true, false, false));
static_assert(CheckAspectClassQueries(AspectClass::MobileWide, false, true, false, false));
static_assert(CheckAspectClassQueries(AspectClass::Ultrawide21x9, false, true, true, false));
static_assert(CheckAspectClassQueries(AspectClass::SuperUltrawide32x9, false, true, true, true));

static_assert(CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Auto}, PresentTargetKind::Gameplay3D));
static_assert(!CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Auto},
                                 PresentTargetKind::FullscreenMovie));
static_assert(!CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Auto},
                                 PresentTargetKind::Classic2DMenu));
static_assert(!CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Auto}, PresentTargetKind::Credits));
static_assert(!CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Classic4x3},
                                 PresentTargetKind::Gameplay3D));

TEST_CASE("display_layout: viewport plan resolves aspect, internal res, and scaling orthogonally") {
    auto make_display = [](i32 w, i32 h) noexcept {
        DisplayInput in{};
        in.drawable_width = w;
        in.drawable_height = h;
        in.logical_width = w;
        in.logical_height = h;
        return in;
    };

    // Classic 4:3 on 1280x720 pillarboxes cleanly to 960x720 without stretching.
    DisplayConfig classic{};
    classic.aspect_mode = DisplayAspectMode::Classic4x3;
    const ViewportPlan p43 = ResolveViewportPlan(make_display(1280, 720), classic);
    CHECK(p43.render_extent == UVec2{960u, 720u});
    CHECK(p43.present_rect == DisplayRectPx{160, 0, 960, 720});
    CHECK(p43.game_aspect == doctest::Approx(kStandard4x3Aspect));
    CHECK(p43.uses_offscreen_target);

    // Camera disallowing widescreen forces pillarboxed 4:3 even in Auto mode.
    const ViewportPlan p_cam_43 = ResolveViewportPlan(make_display(1280, 720), DisplayConfig{}, false);
    CHECK(p_cam_43.render_extent == UVec2{960u, 720u});
    CHECK(p_cam_43.present_rect == DisplayRectPx{160, 0, 960, 720});
    CHECK(p_cam_43.uses_offscreen_target);

    // Auto mode fills 1280x720 and real-world 21:9 (2560x1080, 3440x1440) edge-to-edge.
    const ViewportPlan p720 = ResolveViewportPlan(make_display(1280, 720), DisplayConfig{});
    CHECK(p720.render_extent == UVec2{1280u, 720u});
    CHECK(p720.present_rect == DisplayRectPx{0, 0, 1280, 720});
    CHECK_FALSE(p720.uses_offscreen_target);

    const ViewportPlan p219 = ResolveViewportPlan(make_display(2560, 1080), DisplayConfig{});
    CHECK(p219.render_extent == UVec2{2560u, 1080u});
    CHECK(p219.present_rect == DisplayRectPx{0, 0, 2560, 1080});
    CHECK_FALSE(p219.uses_offscreen_target);

    // Auto mode caps 32:9 (5120x1440) cleanly to centered 21:9; explicit 32:9 fills edge-to-edge.
    const ViewportPlan p329_auto = ResolveViewportPlan(make_display(5120, 1440), DisplayConfig{});
    CHECK(p329_auto.present_rect == DisplayRectPx{880, 0, 3360, 1440});
    CHECK(p329_auto.render_extent == UVec2{3360u, 1440u});
    CHECK(p329_auto.uses_offscreen_target);

    DisplayConfig explicit_329{};
    explicit_329.aspect_mode = DisplayAspectMode::SuperWide32x9;
    const ViewportPlan p329_full = ResolveViewportPlan(make_display(5120, 1440), explicit_329);
    CHECK(p329_full.present_rect == DisplayRectPx{0, 0, 5120, 1440});
    CHECK_FALSE(p329_full.uses_offscreen_target);

    // Integer scaling snaps to whole multiples of 240p (4x on 1080p, 3x on 720p).
    DisplayConfig int_43{};
    int_43.aspect_mode = DisplayAspectMode::Classic4x3;
    int_43.scale_mode = DisplayScaleMode::Integer;
    const ViewportPlan p_int43 = ResolveViewportPlan(make_display(1920, 1080), int_43);
    CHECK(p_int43.integer_scale == 4u);
    CHECK(p_int43.present_rect == DisplayRectPx{320, 60, 1280, 960});
    CHECK(p_int43.render_extent == UVec2{1280u, 960u});

    DisplayConfig int_169{};
    int_169.scale_mode = DisplayScaleMode::Integer;
    const ViewportPlan p_int720 = ResolveViewportPlan(make_display(1280, 720), int_169);
    CHECK(p_int720.integer_scale == 3u);
    CHECK(p_int720.present_rect == DisplayRectPx{0, 0, 1280, 720});

    // Fixed 1x internal resolution on 1080p with Integer scaling scales 426x240 -> 1704x960 (exact 4x).
    DisplayConfig res_1x_int{};
    res_1x_int.scale_mode = DisplayScaleMode::Integer;
    res_1x_int.internal_res = InternalResolution{1u, 0u, 0u};
    const ViewportPlan p_1x = ResolveViewportPlan(make_display(1920, 1080), res_1x_int);
    CHECK(p_1x.render_extent == UVec2{426u, 240u});
    CHECK(p_1x.integer_scale == 4u);
    CHECK(p_1x.present_rect == DisplayRectPx{108, 60, 1704, 960});

    // Supersampling (4x internal on 720p) fits safely without overflowing the window.
    DisplayConfig ssaa{};
    ssaa.scale_mode = DisplayScaleMode::Integer;
    ssaa.internal_res = InternalResolution{4u, 0u, 0u};
    const ViewportPlan p_ssaa = ResolveViewportPlan(make_display(1280, 720), ssaa);
    CHECK(p_ssaa.render_extent == UVec2{1706u, 960u});
    CHECK(p_ssaa.present_rect == DisplayRectPx{0, 0, 1280, 720});
    CHECK(p_ssaa.uses_offscreen_target);
}

TEST_CASE("display_layout: scene camera focals enforce hor-plus wide and vert-plus narrow") {
    constexpr f32 kReferenceFocal = 2000.0f / 240.0f;

    // 4:3 exact reference focal lengths.
    const Vec2 f43 = ResolveSceneCameraFocals(kReferenceFocal, 4.0f / 3.0f);
    CHECK(f43.y == doctest::Approx(kReferenceFocal));
    CHECK(f43.x == doctest::Approx(6.25f));

    // 16:9 Hor+: vertical focal preserved, horizontal focal reduced proportionally.
    const Vec2 f169 = ResolveSceneCameraFocals(kReferenceFocal, 16.0f / 9.0f);
    CHECK(f169.y == doctest::Approx(kReferenceFocal));
    CHECK(f169.x == doctest::Approx(kReferenceFocal / (16.0f / 9.0f)));

    // 5:4 and 9:16 Portrait Vert+: horizontal FOV preserved (no side cropping), square pixels kept.
    const Vec2 f54 = ResolveSceneCameraFocals(kReferenceFocal, 5.0f / 4.0f);
    CHECK(f54.x == doctest::Approx(6.25f));
    CHECK(f54.y == doctest::Approx(6.25f * 1.25f));

    const Vec2 f_port = ResolveSceneCameraFocals(kReferenceFocal, 9.0f / 16.0f);
    CHECK(f_port.x == doctest::Approx(6.25f));
    CHECK(f_port.y == doctest::Approx(6.25f * (9.0f / 16.0f)));
    CHECK(f_port.y / f_port.x == doctest::Approx(9.0f / 16.0f));
}

} // namespace
