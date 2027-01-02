#include <engine/client/editor/platform.hpp>
#include <engine/client/render/display_layout.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/core/clock.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/sim/runtime.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <numbers>

namespace {

using namespace client;
using namespace core;
using namespace sim;

static_assert(CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Auto}, PresentTargetKind::Gameplay3D));
static_assert(!CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Auto},
                                 PresentTargetKind::FullscreenMovie));
static_assert(!CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Classic4x3},
                                 PresentTargetKind::Gameplay3D));

DisplayInput MakeDisplay(i32 dw, i32 dh, i32 lw = 0, i32 lh = 0, DisplayRectPx safe = {}, f32 scale = 1.0f) noexcept {
    DisplayInput in{};
    in.drawable_width = dw;
    in.drawable_height = dh;
    in.logical_width = lw ? lw : dw;
    in.logical_height = lh ? lh : dh;
    in.safe_area_logical = safe;
    in.display_scale = scale;
    return in;
}

TEST_CASE("display_layout: aspect classes, 32:9 HUD clamp, cutouts, FOV protection, and NaN safety") {
    for (const auto& [dw, dh, cls, wide] : std::array<std::tuple<i32, i32, AspectClass, bool>, 6>{{
             {1024, 768, AspectClass::Standard4x3, false},
             {1080, 1080, AspectClass::Square, false},
             {1280, 800, AspectClass::Wide16x10, true},
             {1920, 1080, AspectClass::Wide16x9, true},
             {3440, 1440, AspectClass::Ultrawide21x9, true},
             {5120, 1440, AspectClass::SuperUltrawide32x9, true},
         }}) {
        const auto l = DetectWidescreenLayout(MakeDisplay(dw, dh));
        CHECK((l.aspect_class == cls && l.IsWidescreen() == wide && std::isfinite(l.projection.horizontal_fov_rad)));
    }
    CHECK((!DetectWidescreenLayout(MakeDisplay(4100, 3000)).IsWidescreen() &&
           DetectWidescreenLayout(MakeDisplay(4101, 3000)).IsWidescreen()));

    // 32:9 centered 21:9 HUD + mobile cutout safe area.
    const auto uw = DetectWidescreenLayout(MakeDisplay(3440, 1440));
    const auto g9 = DetectWidescreenLayout(MakeDisplay(5120, 1440));
    CHECK((uw.IsUltrawide() && !uw.IsSuperUltrawide() && g9.IsSuperUltrawide() &&
           g9.hud_safe_rect == DisplayRectPx{880, 0, 3360, 1440}));
    const auto iph = DetectWidescreenLayout(MakeDisplay(2796, 1290, 932, 430, {59, 0, 814, 409}, 3.0f));
    CHECK((iph.safe_drawable_rect == DisplayRectPx{177, 0, 2442, 1227} && iph.hud_safe_rect == iph.safe_drawable_rect));

    // Vert+ portrait floor, Hor+ extreme strip clamp, and NaN/negative input fallback.
    const auto port = DetectWidescreenLayout(MakeDisplay(1080, 2400));
    CHECK((port.IsPortrait() && port.projection.vertical_fov_rad <= kMaxVertPlusVfovRad + 1e-5f));
    const auto strip = DetectWidescreenLayout(MakeDisplay(16000, 600));
    CHECK(strip.projection.horizontal_fov_rad <= kMaxHorPlusHfovRad + 1e-5f);

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    DisplayInput bad = MakeDisplay(0, -10, 0, 0, {5000, 5000, 100, 100}, nan);
    bad.pixel_aspect_ratio = bad.base_vertical_fov_rad = nan;
    const auto safe = DetectWidescreenLayout(bad);
    CHECK((safe.drawable_rect == DisplayRectPx{0, 0, 1280, 720} && std::isfinite(safe.projection.horizontal_fov_rad)));
}

TEST_CASE("display_layout: viewport plan, integer scaling, camera focals, and widescreen columns") {
    const auto p43 = ResolveViewportPlan(MakeDisplay(1280, 720), {.aspect_mode = DisplayAspectMode::Classic4x3});
    CHECK((p43.render_extent == UVec2{960u, 720u} && p43.present_rect == DisplayRectPx{160, 0, 960, 720} &&
           p43.uses_offscreen_target));
    const auto p5x1 = ResolveViewportPlan(MakeDisplay(5000, 1000), DisplayConfig{});
    CHECK((p5x1.present_rect == DisplayRectPx{500, 0, 4000, 1000} && p5x1.uses_offscreen_target));
    const auto p_int = ResolveViewportPlan(MakeDisplay(1920, 1080), {.aspect_mode = DisplayAspectMode::Classic4x3,
                                                                     .scale_mode = DisplayScaleMode::Integer});
    CHECK((p_int.integer_scale == 4u && p_int.present_rect == DisplayRectPx{320, 60, 1280, 960}));

    // Physical document pixels follow the active picture. Widget coordinates follow their logical layout.
    const auto middle = MapOverlayPointer({640, 360}, p43.present_rect, {640, 360});
    CHECK((middle.inside && middle.pixels == Vec2{480, 360} && middle.logical == Vec2{320, 180}));
    const auto resized = MapOverlayPointer({960, 540}, p_int.present_rect, {640, 360});
    CHECK((resized.inside && resized.pixels == Vec2{640, 480} && resized.logical == middle.logical));
    for (const Vec2 point : {Vec2{319, 60}, Vec2{320, 59}, Vec2{1600, 60}, Vec2{320, 1020}}) {
        const auto bar = MapOverlayPointer(point, p_int.present_rect, {640, 360});
        CHECK((!bar.inside && bar.pixels == Vec2{-1.0f}));
    }

    constexpr f32 kRef = 2000.0f / 240.0f;
    const Vec2 f169 = ResolveSceneCameraFocals(kRef, 16.0f / 9.0f);
    CHECK((f169.y == doctest::Approx(kRef) && f169.x == doctest::Approx(kRef / (16.0f / 9.0f))));

    const auto dz = ComputeWidescreenColumns(kStandard4x3Aspect * 1.02f, kStandard4x3Aspect, false, true);
    CHECK((dz.total_width == 320u && dz.ring_inset_extra == 2u));
    const auto c329 = ComputeWidescreenColumns(32.0f / 9.0f);
    CHECK((c329.extra_per_side == 267u && c329.total_width == 854u && c329.guard_per_side == 48u));
}

TEST_CASE("interpolation_test: HFR monotonic, vsync jitter, nonfinite, yaw/orbit SE(3), cel, and guard band") {
    // 1. Vsync jitter snap at 60 Hz & 180 Hz exact boundary.
    FixedTimestepClock jclk{1.0 / 60.0, 4u};
    for (f64 j : {0.00020, -0.00020, 0.00018, -0.00019}) {
        const auto res = jclk.Advance(1.0 / 60.0 + j);
        CHECK((res.sim_ticks == 1u && res.alpha == doctest::Approx(0.0).epsilon(1e-9)));
    }
    FixedTimestepClock c180{1.0 / 60.0, 4u};
    CHECK((c180.Advance(1.0 / 180.0).sim_ticks == 0u && c180.Advance(1.0 / 180.0).sim_ticks == 0u &&
           c180.Advance(1.0 / 180.0).sim_ticks == 1u));

    // 2. Teleport snap + LateLatchInput + ArenaUIDrawList.
    std::array<PoseTrack, 1> tracks{PoseTrack{.id = 1u}};
    CapturePrevPoses(tracks);
    tracks[0].curr.position.x = 1000.0f;
    tracks[0].teleported = true;
    FrameArena arena{usize{256} * 1024u, usize{64} * 1024u};
    const auto snap = PresentInterpolated(tracks, 0.25, arena.Current(), true);
    CHECK((std::abs(snap[0].pose.position.x - 1000.0f) < 1e-4f && !tracks[0].teleported));
    LateLatchInput latch;
    latch.Publish(HostInputRight, HostInputConfirm);
    CHECK((latch.Latch(false, {HostInputLeft, 0u}).held_mask == HostInputLeft &&
           latch.Latch(true, {HostInputLeft, 0u}).held_mask == HostInputRight));
    ArenaUIDrawList ui{arena.Current(), 64u};
    CHECK((ui.PushQuad({{0, 0, 10, 10}, {1, 1, 1, 1}, 1u, 0u}) && ui.Count() == 1u));

    // 3. Non-finite alpha, antipodal quats, SE(3) orbit, cut_epoch, and discrete sprite cel.
    const TransformPose tp{{2, 3, 4}, {1, 0, 0, 0}, {1, 1, 1}};
    const TransformPose tc{{10, 11, 12}, {0, 1, 0, 0}, {2, 2, 2}};
    CHECK(InterpolateTransform(tp, tc, false, std::numeric_limits<f32>::quiet_NaN()).position.x ==
          doctest::Approx(2.0f));
    const Quat q = math::Normalize(Quat{0.8f, 0.2f, 0.4f, -0.1f});
    CHECK(
        std::abs(math::Dot(
            q, InterpolateTransform({Vec3{0.0f}, q, Vec3{1.0f}}, {Vec3{0.0f}, -q, Vec3{1.0f}}, false, 0.5f).rotation)) >
        0.9999f);

    constexpr f32 kPi = std::numbers::pi_v<f32>;
    const Vec3 pivot{2, 1, -3};
    CameraState op{};
    op.target = pivot;
    op.position = pivot + Vec3{10, 0, 0};
    op.distance = 10.0f;
    op.orientation = {1, 0, 0, 0};
    op.cut_epoch = 1u;
    op.use_orbit_se3 = true;
    CameraState oc = op;
    oc.position = pivot + Vec3{0, 0, 10};
    oc.orientation = {std::cos(kPi * 0.25f), 0.0f, std::sin(kPi * 0.25f), 0.0f};
    CHECK(math::Length(InterpolateCamera(op, oc, false, 0.5f).position - pivot) ==
          doctest::Approx(10.0f).epsilon(1e-4f));
    oc.cut_epoch = 2u;
    CHECK(InterpolateCamera(op, oc, false, 0.25f).position.z == doctest::Approx(pivot.z + 10.0f));

    const SpriteCelState sp{{0, 0, 0}, {1, 1}, 3u, false, false, 7u};
    const SpriteCelState sc{{10, 0, 0}, {2, 2}, 4u, true, false, 7u};
    const auto sm = InterpolateSpriteCel(sp, sc, false, 0.5f);
    CHECK((sm.position.x == doctest::Approx(5.0f) && sm.cel_index == 3u && !sm.flip_x));

    // 4. Hor+ guard band visibility.
    const auto pr = ComputeViewportProjection(2520u, 1080u, kPi / 3.0f);
    const f32 bw = 10.0f * std::tan(0.5f * pr.horizontal_fov_rad);
    auto no_g = pr;
    no_g.guard_band_margin_x = no_g.guard_band_margin_y = 0.0f;
    CHECK((!IsSphereVisible(no_g, {bw * 1.05f, 0, -10.0f}, 0.01f) &&
           IsSphereVisible(pr, {bw * 1.05f, 0, -10.0f}, 0.01f) && !IsSphereVisible(pr, {0, 0, 5}, 0.5f)));
}

} // namespace
