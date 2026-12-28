#include <engine/client/display_layout.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/client/platform.hpp>
#include <engine/client/ui.hpp>
#include <engine/core/clock.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/runtime.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <doctest/doctest.h>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <vector>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace display_layout_test_section {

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

} // namespace display_layout_test_section

namespace interpolation_test_section {

namespace {

using namespace client;
using namespace core;
using namespace sim;

void RunInterpolationProfile(u32 sim_hz, u32 present_hz) {
    std::array<PoseTrack, 1> tracks{PoseTrack{.id = 1u}};
    CapturePrevPoses(tracks);

    const auto sim_step = std::chrono::nanoseconds(1'000'000'000LL / sim_hz);
    const auto present_step = std::chrono::nanoseconds(1'000'000'000LL / present_hz);
    FixedStepClock clock{sim_step};

    core::FrameArena arena{usize{256} * 1024u, usize{64} * 1024u};
    f32 last_x = -1.0f;

    // 1. Continuous smooth motion over multiple sim ticks: position.x must advance monotonically!
    const u32 total_frames = std::max(12u, (present_hz / std::max(1u, sim_hz)) * 2u + 2u);
    for (u32 frame = 0; frame < total_frames; ++frame) {
        arena.swap(false);
        const u64 steps = clock.Advance(present_step);
        for (u64 s = 0; s < steps; ++s) {
            CapturePrevPoses(tracks);
            tracks[0].curr.position.x += 10.0f;
        }
        const f64 alpha = static_cast<f64>(clock.Remainder().count()) / static_cast<f64>(clock.StepDuration().count());
        const auto presented = PresentInterpolated(tracks, alpha, arena.Current());
        REQUIRE_MESSAGE(presented.size() == 1u, "expected 1 presented pose");
        const f32 x = presented[0].pose.position.x;
        REQUIRE_MESSAGE(x >= last_x - 1e-4f, "interpolated x moved backwards during continuous motion");
        last_x = x;
    }
    REQUIRE_MESSAGE(last_x > 0.0f, "pose did not advance during interpolated simulation");

    // 2. Teleported camera/actor cut: instant snap to x = 1000.0 with ZERO intermediate warp-smear!
    CapturePrevPoses(tracks);
    tracks[0].curr.position.x = 1000.0f;
    tracks[0].teleported = true;

    // Sample at mid-step alpha = 0.25 -> must snap directly to 1000.0 (not 0.25 * 1000)!
    arena.swap(false);
    const auto snapped = PresentInterpolated(tracks, 0.25, arena.Current(), true);
    REQUIRE_MESSAGE(std::abs(snapped[0].pose.position.x - 1000.0f) < 1e-4f,
                    "Teleported pose exhibited warp-smear instead of instant snap");
    REQUIRE_MESSAGE(!tracks[0].teleported, "teleported flag was not cleared after presentation snapshot");

    // 3. Subsequent movement after teleport resumes smooth interpolation cleanly!
    CapturePrevPoses(tracks);
    tracks[0].curr.position.x = 1020.0f;
    arena.swap(false);
    const auto resumed = PresentInterpolated(tracks, 0.5, arena.Current(), true);
    REQUIRE_MESSAGE(std::abs(resumed[0].pose.position.x - 1010.0f) < 1e-4f,
                    "post-teleport interpolation did not resume smoothly");
}

} // namespace

TEST_CASE("interpolation_test: 30Hz_to_120Hz") {
    RunInterpolationProfile(30u, 120u);
}

TEST_CASE("interpolation_test: 60Hz_to_240Hz") {
    RunInterpolationProfile(60u, 240u);
}

TEST_CASE("interpolation_test: camera_fixed_clock_late_latch_and_arena_ui") {
    using namespace client;
    using namespace sim;

    // 1. Camera shortest-arc yaw interpolation & teleport snap
    const CameraState prev{Vec3{0.0f, 0.0f, 0.0f}, 3.0f, 0.5f, 10.0f};
    const CameraState curr{Vec3{10.0f, 2.0f, 4.0f}, -3.0f, 0.7f, 14.0f};
    const CameraState mid = InterpolateCamera(prev, curr, false, 0.5f);
    CHECK(std::abs(mid.position.x - 5.0f) < 1e-4f);
    CHECK(std::abs(mid.distance - 12.0f) < 1e-4f);
    const CameraState snapped = InterpolateCamera(prev, curr, true, 0.25f);
    CHECK(std::abs(snapped.position.x - 10.0f) < 1e-4f);

    // 2. Decoupled high-Hz FixedTimestepClock (120Hz presentation of 60Hz sim)
    FixedTimestepClock clock{1.0 / 60.0, 4u};
    const auto r1 = clock.Advance(1.0 / 120.0);
    CHECK(r1.sim_ticks == 0u);
    CHECK(std::abs(r1.alpha - 0.5) < 1e-3);
    const auto r2 = clock.Advance(1.0 / 120.0);
    CHECK(r2.sim_ticks == 1u);
    CHECK(r2.alpha < 1e-3);

    // 3. LateLatchInput (bypassed in deterministic mode, latches freshest in fluid mode)
    LateLatchInput latch;
    latch.Publish(HostInputRight, HostInputConfirm);
    const InputSnapshot det = latch.Latch(false, InputSnapshot{HostInputLeft, 0u});
    CHECK(det.held_mask == HostInputLeft);
    CHECK(det.pressed_mask == 0u);
    const InputSnapshot fluid = latch.Latch(true, InputSnapshot{HostInputLeft, 0u});
    CHECK(fluid.held_mask == HostInputRight);
    CHECK(fluid.pressed_mask == HostInputConfirm);

    // 4. ArenaUIDrawList backed by FrameArena
    core::FrameArena arena{usize{1024} * 1024, usize{64} * 1024};
    ArenaUIDrawList ui{arena.Current(), 512u};
    for (u32 i = 0; i < 64u; ++i) {
        CHECK(ui.PushQuad(UIDrawQuad{{static_cast<f32>(i), 0.0f, 10.0f, 10.0f}, {1, 1, 1, 1}, 1u, 0u}));
    }
    CHECK(ui.Count() == 64u);

    // 5. RHI coalesced upload batching + content-hash deduplication
    rhi::Device dev;
    const auto tex = dev.CreateTexture({16u, 16u, 1u, rhi::TextureFormat::RGBA8Unorm, "dedup", false, true});
    const auto vb = dev.CreateBuffer({256u, 16u, "vb", rhi::BufferUsage::Vertex});
    std::vector<byte> pixels(16u * 16u * 4u, byte{0xAB});
    std::vector<byte> verts(256u, byte{0x12});

    dev.ResetUploadStats();
    dev.BeginUploadBatch();
    CHECK(dev.UploadTextureRgba8(tex, pixels));
    CHECK(dev.UploadBuffer(vb, verts));
    CHECK(dev.EndUploadBatch());
    const auto st1 = dev.GetUploadStats();
    CHECK(st1.staging_submits == 1u);
    CHECK(st1.texture_uploads == 1u);
    CHECK(st1.buffer_uploads == 1u);

    // Identical re-uploads are deduplicated (0 staging submits)
    dev.BeginUploadBatch();
    CHECK(dev.UploadTextureRgba8(tex, pixels));
    CHECK(dev.UploadBuffer(vb, verts));
    CHECK(dev.EndUploadBatch());
    const auto st2 = dev.GetUploadStats();
    CHECK(st2.staging_submits == 1u);
    CHECK(st2.uploads_skipped_dedup == 2u);

    dev.DestroyBuffer(vb);
    dev.DestroyTexture(tex);
}

TEST_CASE("interpolation_test: vsync_jitter_snap_60Hz") {
    FixedTimestepClock clock{1.0 / 60.0, 4u};
    constexpr std::array<f64, 12> kJitterSec = {
        0.00020, -0.00020, 0.00018, -0.00019, 0.00024, -0.00024,
        0.00010, -0.00015, 0.00021, -0.00012, 0.00005, -0.00022,
    };

    for (const f64 jitter : kJitterSec) {
        const auto res = clock.Advance((1.0 / 60.0) + jitter);
        CHECK(res.sim_ticks == 1u);
        CHECK(std::isfinite(res.alpha));
        CHECK(res.alpha == doctest::Approx(0.0).epsilon(1e-9));
        CHECK(clock.Alpha() == doctest::Approx(0.0).epsilon(1e-9));
    }
}

TEST_CASE("interpolation_test: hfr_monotonic_presentation_120_to_240Hz") {
    constexpr std::array<u32, 5> kPresentRates = {120u, 144u, 165u, 180u, 240u};
    constexpr f64 kSimDt = 1.0 / 60.0;
    constexpr f32 kStepX = 6.0f;

    for (const u32 present_hz : kPresentRates) {
        CAPTURE(present_hz);
        FixedTimestepClock clock{kSimDt, 6u};
        const f64 present_dt = 1.0 / static_cast<f64>(present_hz);

        TransformPose prev{Vec3{0.0f, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};
        TransformPose curr{Vec3{kStepX, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};

        f64 last_alpha = -1.0;
        f32 last_x = -1.0f;
        u32 total_ticks = 0u;

        for (u32 frame = 0u; frame < present_hz; ++frame) {
            const auto res = clock.Advance(present_dt);
            CHECK(std::isfinite(res.alpha));
            CHECK(res.alpha >= 0.0);
            CHECK(res.alpha <= 1.0);
            if (res.sim_ticks == 0u) {
                CHECK(res.alpha > last_alpha);
            } else {
                for (u32 t = 0u; t < res.sim_ticks; ++t) {
                    prev.position = curr.position;
                    curr.position.x += kStepX;
                }
                total_ticks += res.sim_ticks;
            }
            const auto pose = InterpolateTransform(prev, curr, false, static_cast<f32>(res.alpha));
            CHECK(std::isfinite(pose.position.x));
            CHECK(pose.position.x >= last_x);
            last_x = pose.position.x;
            last_alpha = res.alpha;
        }
        CHECK(total_ticks >= 59u);
        CHECK(total_ticks <= 61u);
    }

    // Exact 3 * (1 / 180) boundary must produce 1 tick with zero residual drift.
    FixedTimestepClock clock180{kSimDt, 4u};
    CHECK(clock180.Advance(1.0 / 180.0).sim_ticks == 0u);
    CHECK(clock180.Advance(1.0 / 180.0).sim_ticks == 0u);
    const auto tick3 = clock180.Advance(1.0 / 180.0);
    CHECK(tick3.sim_ticks == 1u);
    CHECK(tick3.alpha == doctest::Approx(0.0).epsilon(1e-9));
}

TEST_CASE("interpolation_test: non_finite_alpha_and_antipodal_quat") {
    const TransformPose prev{Vec3{2.0f, 3.0f, 4.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f, 1.0f, 1.0f}};
    const TransformPose curr{Vec3{10.0f, 11.0f, 12.0f}, Quat{0.0f, 1.0f, 0.0f, 0.0f}, Vec3{2.0f, 2.0f, 2.0f}};
    const CameraState cam_prev{Vec3{1.0f, 2.0f, 3.0f}, 0.5f, 0.2f, 5.0f, Vec3{0.5f, -0.5f, 0.25f}};
    const CameraState cam_curr{Vec3{9.0f, 6.0f, 7.0f}, 1.5f, 0.4f, 9.0f, Vec3{2.5f, 1.5f, -0.75f}};

    constexpr std::array<f32, 3> kBadAlphas = {
        std::numeric_limits<f32>::quiet_NaN(),
        std::numeric_limits<f32>::infinity(),
        -std::numeric_limits<f32>::infinity(),
    };

    for (const f32 bad : kBadAlphas) {
        const auto pose = InterpolateTransform(prev, curr, false, bad);
        CHECK(std::isfinite(pose.position.x));
        CHECK(std::isfinite(pose.rotation.w));
        CHECK(std::isfinite(pose.scale.x));
        CHECK(pose.position.x == doctest::Approx(prev.position.x));

        const auto snapped_pose = InterpolateTransform(prev, curr, true, bad);
        CHECK(snapped_pose.position.x == doctest::Approx(curr.position.x));

        const auto cam = InterpolateCamera(cam_prev, cam_curr, false, bad);
        CHECK(std::isfinite(cam.position.x));
        CHECK(std::isfinite(cam.yaw_rad));
        CHECK(std::isfinite(cam.pan_offset.x));
        CHECK(cam.position.x == doctest::Approx(cam_prev.position.x));
        CHECK(cam.pan_offset.x == doctest::Approx(cam_prev.pan_offset.x));

        const auto snapped_cam = InterpolateCamera(cam_prev, cam_curr, true, bad);
        CHECK(snapped_cam.position.x == doctest::Approx(cam_curr.position.x));
        CHECK(snapped_cam.pan_offset.x == doctest::Approx(cam_curr.pan_offset.x));
    }

    // Antipodal quaternions q and -q represent the same orientation: mid-slerp must not flip 360 degrees.
    const Quat q = math::Normalize(Quat{0.8f, 0.2f, 0.4f, -0.1f});
    const TransformPose p_anti{Vec3{0.0f}, q, Vec3{1.0f}};
    const TransformPose c_anti{Vec3{0.0f}, -q, Vec3{1.0f}};
    const auto mid_anti = InterpolateTransform(p_anti, c_anti, false, 0.5f);
    CHECK(std::isfinite(mid_anti.rotation.w));
    CHECK(std::abs(math::Dot(q, mid_anti.rotation)) > 0.9999f);
}

TEST_CASE("interpolation_test: camera_multiturn_yaw_and_pan_offset") {
    constexpr f32 kPi = std::numbers::pi_v<f32>;
    constexpr f32 kDegToRad = kPi / 180.0f;

    // 350 deg -> 10 deg takes +20 deg shortest arc across 0/360 seam.
    const CameraState prev_deg{Vec3{0.0f}, 350.0f * kDegToRad, 0.1f, 8.0f, Vec3{0.0f, 1.0f, 2.0f}};
    const CameraState curr_deg{Vec3{4.0f}, 10.0f * kDegToRad, 0.5f, 12.0f, Vec3{2.0f, 5.0f, -2.0f}};
    const CameraState mid_deg = InterpolateCamera(prev_deg, curr_deg, false, 0.5f);
    CHECK(std::remainder(mid_deg.yaw_rad, 2.0f * kPi) == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(mid_deg.pan_offset.x == doctest::Approx(1.0f));
    CHECK(mid_deg.pan_offset.y == doctest::Approx(3.0f));
    CHECK(mid_deg.pan_offset.z == doctest::Approx(0.0f));

    // Multi-turn wraparound: 3*pi + 0.1 -> -pi - 0.1 has shortest delta -0.2 rad.
    const CameraState prev_mt{Vec3{0.0f}, 3.0f * kPi + 0.1f, 0.0f, 5.0f, Vec3{-1.0f, 0.0f, 0.0f}};
    const CameraState curr_mt{Vec3{0.0f}, -kPi - 0.1f, 0.0f, 5.0f, Vec3{3.0f, 0.0f, 0.0f}};
    const CameraState mid_mt = InterpolateCamera(prev_mt, curr_mt, false, 0.5f);
    CHECK(mid_mt.yaw_rad == doctest::Approx(3.0f * kPi).epsilon(1e-4f));
    CHECK(mid_mt.pan_offset.x == doctest::Approx(1.0f));

    // Teleport snaps pan_offset and yaw immediately.
    const CameraState snap = InterpolateCamera(prev_mt, curr_mt, true, 0.25f);
    CHECK(snap.yaw_rad == doctest::Approx(curr_mt.yaw_rad));
    CHECK(snap.pan_offset.x == doctest::Approx(curr_mt.pan_offset.x));
}

TEST_CASE("interpolation_test: 30Hz_to_360Hz_se3_orbit_cut_epoch_and_discrete_sprite_cel") {
    RunInterpolationProfile(30u, 360u);

    // 1. True SE(3) spherical orbit-arc quaternion SLERP around target:
    //    90 deg orbit at radius R = 10 around target (2, 1, -3) maintains EXACT radius 10 at every alpha (no chord
    //    shrinkage / 1/w breathing).
    const Vec3 pivot{2.0f, 1.0f, -3.0f};
    constexpr f32 kRadius = 10.0f;
    constexpr f32 kHalfPi = std::numbers::pi_v<f32> * 0.5f;
    CameraState orbit_prev{};
    orbit_prev.target = pivot;
    orbit_prev.position = pivot + Vec3{kRadius, 0.0f, 0.0f};
    orbit_prev.distance = kRadius;
    orbit_prev.orientation = Quat{1.0f, 0.0f, 0.0f, 0.0f};
    orbit_prev.cut_epoch = 1u;
    orbit_prev.use_orbit_se3 = true;

    CameraState orbit_curr = orbit_prev;
    orbit_curr.position = pivot + Vec3{0.0f, 0.0f, kRadius};
    orbit_curr.orientation = Quat{std::cos(kHalfPi * 0.5f), 0.0f, std::sin(kHalfPi * 0.5f), 0.0f};

    for (const f32 alpha : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        const CameraState cam = InterpolateCamera(orbit_prev, orbit_curr, false, alpha);
        const f32 actual_radius = math::Length(cam.position - cam.target);
        CHECK(actual_radius == doctest::Approx(kRadius).epsilon(1e-4f));
    }

    // 2. cut_epoch increment forces instant snap even when teleported == false.
    CameraState cut_curr = orbit_curr;
    cut_curr.target = Vec3{50.0f, 0.0f, 50.0f};
    cut_curr.position = Vec3{60.0f, 0.0f, 50.0f};
    cut_curr.cut_epoch = 2u;
    const CameraState snapped = InterpolateCamera(orbit_prev, cut_curr, false, 0.25f);
    CHECK(snapped.position.x == doctest::Approx(60.0f));
    CHECK(snapped.target.x == doctest::Approx(50.0f));
    CHECK(snapped.cut_epoch == 2u);

    // 3. Discrete sprite cel flips: smooth position, discrete cel_index/flip_x.
    const SpriteCelState cel_prev{Vec3{0.0f, 0.0f, 0.0f}, Vec2{1.0f, 1.0f}, 3u, false, false, 7u};
    const SpriteCelState cel_curr{Vec3{10.0f, 0.0f, 0.0f}, Vec2{2.0f, 2.0f}, 4u, true, false, 7u};
    const SpriteCelState cel_mid = InterpolateSpriteCel(cel_prev, cel_curr, false, 0.5f);
    CHECK(cel_mid.position.x == doctest::Approx(5.0f));
    CHECK(cel_mid.cel_index == 3u);
    CHECK_FALSE(cel_mid.flip_x);

    const SpriteCelState cel_end = InterpolateSpriteCel(cel_prev, cel_curr, false, 1.0f);
    CHECK(cel_end.position.x == doctest::Approx(10.0f));
    CHECK(cel_end.cel_index == 4u);
    CHECK(cel_end.flip_x);

    SpriteCelState cel_cut = cel_curr;
    cel_cut.cut_epoch = 8u;
    const SpriteCelState cel_snapped = InterpolateSpriteCel(cel_prev, cel_cut, false, 0.1f);
    CHECK(cel_snapped.position.x == doctest::Approx(10.0f));
    CHECK(cel_snapped.cel_index == 4u);
    CHECK(cel_snapped.flip_x);
}

TEST_CASE("interpolation_test: hor_plus_viewport_projection_and_visibility") {
    constexpr f32 kBaseVfov = std::numbers::pi_v<f32> / 3.0f; // 60 deg
    constexpr std::array<std::pair<u32, u32>, 8> kAspects = {{
        {1080u, 1920u}, // 9:16 portrait
        {1080u, 1080u}, // 1:1 square
        {1280u, 960u},  // 4:3
        {1280u, 800u},  // 16:10
        {1920u, 1080u}, // 16:9
        {2520u, 1080u}, // 21:9
        {3840u, 1080u}, // 32:9
        {5760u, 1080u}, // 48:9
    }};

    f32 prev_hfov = 0.0f;
    f32 prev_world_margin_x = 0.0f;
    constexpr f32 kDepth = 10.0f;

    for (const auto& [w, h] : kAspects) {
        CAPTURE(w);
        CAPTURE(h);
        const auto proj = ComputeViewportProjection(w, h, kBaseVfov);
        const f32 expected_aspect = static_cast<f32>(w) / static_cast<f32>(h);
        CHECK(proj.aspect_ratio == doctest::Approx(expected_aspect));
        CHECK(proj.vertical_fov_rad == doctest::Approx(kBaseVfov));
        CHECK(proj.horizontal_fov_rad > prev_hfov);
        CHECK(proj.guard_band_margin_x == doctest::Approx(0.1f));
        CHECK(proj.guard_band_margin_y == doctest::Approx(0.1f));

        const f32 bare_half_width = kDepth * std::tan(0.5f * proj.horizontal_fov_rad);
        const f32 world_margin_x = bare_half_width * proj.guard_band_margin_x;
        CHECK(world_margin_x > prev_world_margin_x);

        // Sphere just inside the fractional guard band stays visible across every aspect.
        const Vec3 edge_pos{bare_half_width * 1.05f, 0.0f, -kDepth};
        ViewportProjection no_guard = proj;
        no_guard.guard_band_margin_x = 0.0f;
        no_guard.guard_band_margin_y = 0.0f;
        CHECK(!IsSphereVisible(no_guard, edge_pos, 0.01f));
        CHECK(IsSphereVisible(proj, edge_pos, 0.01f));

        // Far off-screen sphere, sphere behind camera, and sphere beyond far plane are culled.
        CHECK(!IsSphereVisible(proj, Vec3{bare_half_width * 2.0f, 0.0f, -kDepth}, 0.2f));
        CHECK(!IsSphereVisible(proj, Vec3{0.0f, 0.0f, 5.0f}, 0.5f));
        CHECK(!IsSphereVisible(proj, Vec3{0.0f, 0.0f, -2000.0f}, 1.0f));

        prev_hfov = proj.horizontal_fov_rad;
        prev_world_margin_x = world_margin_x;
    }

    // Zero viewport dimensions fall back safely to kBaseAspectRatio without NaN or division by zero.
    const auto p_zero = ComputeViewportProjection(0u, 0u, kBaseVfov);
    CHECK(std::isfinite(p_zero.aspect_ratio));
    CHECK(p_zero.aspect_ratio == doctest::Approx(kBaseAspectRatio));
    CHECK(std::isfinite(p_zero.horizontal_fov_rad));
}

} // namespace interpolation_test_section
