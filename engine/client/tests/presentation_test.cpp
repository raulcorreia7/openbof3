#include <engine/client/editor/platform.hpp>
#include <engine/client/render/display_layout.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/core/clock.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/runtime.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <numbers>
#include <vector>

namespace {

using namespace client;
using namespace core;
using namespace sim;

constexpr bool CheckAspectQueries(AspectClass cls, bool port, bool wide, bool ultra, bool super) noexcept {
    WidescreenLayout l{};
    l.aspect_class = cls;
    return l.IsPortrait() == port && l.IsWidescreen() == wide && l.IsUltrawide() == ultra &&
           l.IsSuperUltrawide() == super;
}

static_assert(CheckAspectQueries(AspectClass::Portrait, true, false, false, false));
static_assert(CheckAspectQueries(AspectClass::Square, false, false, false, false));
static_assert(CheckAspectQueries(AspectClass::Standard4x3, false, false, false, false));
static_assert(CheckAspectQueries(AspectClass::Wide16x10, false, true, false, false));
static_assert(CheckAspectQueries(AspectClass::Wide16x9, false, true, false, false));
static_assert(CheckAspectQueries(AspectClass::MobileWide, false, true, false, false));
static_assert(CheckAspectQueries(AspectClass::Ultrawide21x9, false, true, true, false));
static_assert(CheckAspectQueries(AspectClass::SuperUltrawide32x9, false, true, true, true));

static_assert(CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Auto}, PresentTargetKind::Gameplay3D));
static_assert(!CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Auto},
                                 PresentTargetKind::FullscreenMovie));
static_assert(!CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Auto},
                                 PresentTargetKind::Classic2DMenu));
static_assert(!CanUseWideDisplay(DisplayConfig{.aspect_mode = DisplayAspectMode::Auto}, PresentTargetKind::Credits));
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

TEST_CASE("display_layout: multi-device aspect matrix, deadzone, 32:9, cutouts, and FOV protection") {
    struct DeviceCase {
        cstr name;
        i32 dw, dh, lw, lh;
        f32 scale;
        AspectClass cls;
        bool wide, ultra, super;
    };
    constexpr std::array<DeviceCase, 18> kDevices = {{
        {"4:3 CRT", 1024, 768, 1024, 768, 1.0f, AspectClass::Standard4x3, false, false, false},
        {"5:4 Desktop", 1280, 1024, 1280, 1024, 1.0f, AspectClass::Standard4x3, false, false, false},
        {"iPad 4:3", 2048, 1536, 1024, 768, 2.0f, AspectClass::Standard4x3, false, false, false},
        {"Z Fold", 2176, 1812, 837, 697, 2.6f, AspectClass::Standard4x3, false, false, false},
        {"Surface 3:2", 2256, 1504, 1504, 1003, 1.5f, AspectClass::Wide16x10, true, false, false},
        {"Steam Deck", 1280, 800, 1280, 800, 1.0f, AspectClass::Wide16x10, true, false, false},
        {"MacBook Pro", 3024, 1964, 1512, 982, 2.0f, AspectClass::Wide16x10, true, false, false},
        {"Laptop 1366", 1366, 768, 1366, 768, 1.0f, AspectClass::Wide16x9, true, false, false},
        {"1080p", 1920, 1080, 1920, 1080, 1.0f, AspectClass::Wide16x9, true, false, false},
        {"4K 1.5x", 3840, 2160, 2560, 1440, 1.5f, AspectClass::Wide16x9, true, false, false},
        {"4K 2x", 3840, 2160, 1920, 1080, 2.0f, AspectClass::Wide16x9, true, false, false},
        {"Android 18:9", 2160, 1080, 1080, 540, 2.0f, AspectClass::MobileWide, true, false, false},
        {"Android 20:9", 2400, 1080, 873, 393, 2.75f, AspectClass::MobileWide, true, false, false},
        {"iPhone 19.5:9", 2796, 1290, 932, 430, 3.0f, AspectClass::MobileWide, true, false, false},
        {"21:9 2560", 2560, 1080, 2560, 1080, 1.0f, AspectClass::Ultrawide21x9, true, true, false},
        {"21:9 3440", 3440, 1440, 3440, 1440, 1.0f, AspectClass::Ultrawide21x9, true, true, false},
        {"21:9 3840", 3840, 1600, 3840, 1600, 1.0f, AspectClass::Ultrawide21x9, true, true, false},
        {"32:10 3840", 3840, 1200, 3840, 1200, 1.0f, AspectClass::SuperUltrawide32x9, true, true, true},
    }};
    for (const auto& dc : kDevices) {
        CAPTURE(dc.name);
        const auto l = DetectWidescreenLayout(MakeDisplay(dc.dw, dc.dh, dc.lw, dc.lh, {}, dc.scale));
        CHECK((l.aspect_class == dc.cls && l.IsWidescreen() == dc.wide && l.IsUltrawide() == dc.ultra &&
               l.IsSuperUltrawide() == dc.super && !l.IsPortrait() &&
               l.drawable_rect == DisplayRectPx{0, 0, dc.dw, dc.dh} && l.safe_drawable_rect == l.drawable_rect &&
               l.ui_scale == doctest::Approx(dc.scale) && std::isfinite(l.projection.vertical_fov_rad) &&
               std::isfinite(l.projection.horizontal_fov_rad)));
    }

    // Square + deadzone boundary + Odyssey G9 32:9 centered 21:9 HUD.
    const auto sq = DetectWidescreenLayout(MakeDisplay(1080, 1080));
    CHECK((sq.aspect_class == AspectClass::Square && !sq.IsWidescreen() && !sq.IsPortrait()));
    CHECK_FALSE(DetectWidescreenLayout(MakeDisplay(4100, 3000)).IsWidescreen());
    CHECK(DetectWidescreenLayout(MakeDisplay(4101, 3000)).IsWidescreen());

    const auto g9 = DetectWidescreenLayout(MakeDisplay(5120, 1440));
    CHECK((g9.aspect_class == AspectClass::SuperUltrawide32x9 && g9.IsSuperUltrawide() &&
           g9.hud_safe_rect == DisplayRectPx{880, 0, 3360, 1440} && g9.projection.horizontal_fov_rad > 2.0f));

    // Mobile cutouts (Android punch-hole + iPhone Dynamic Island).
    const auto andr = DetectWidescreenLayout(MakeDisplay(2400, 1080, 873, 393, {36, 0, 837, 377}, 2.75f));
    CHECK((andr.aspect_class == AspectClass::MobileWide && andr.safe_insets_dp == std::array<f32, 4>{0, 0, 16, 36} &&
           andr.safe_drawable_rect == DisplayRectPx{99, 0, 2301, 1036} &&
           andr.usable_aspect == doctest::Approx(2301.0f / 1036.0f)));
    const auto iph = DetectWidescreenLayout(MakeDisplay(2796, 1290, 932, 430, {59, 0, 814, 409}, 3.0f));
    CHECK((iph.safe_insets_dp == std::array<f32, 4>{0, 59, 21, 59} &&
           iph.safe_drawable_rect == DisplayRectPx{177, 0, 2442, 1227} && iph.hud_safe_rect == iph.safe_drawable_rect));

    // Vert+ FOV floor for narrow & portrait, Hor+ clamp for extreme strip.
    const f32 base_vfov = kDefaultDisplayBaseVfovRad;
    const f32 ref_hfov = 2.0f * std::atan(std::tan(0.5f * base_vfov) * kBaseAspectRatio);
    for (const auto& [w, h] : std::array<std::pair<i32, i32>, 2>{{{1024, 768}, {1280, 800}}}) {
        const auto l = DetectWidescreenLayout(MakeDisplay(w, h));
        CHECK((l.projection.vertical_fov_rad > base_vfov &&
               l.projection.horizontal_fov_rad == doctest::Approx(ref_hfov).epsilon(1e-4f)));
    }
    for (const auto& [w, h] : std::array<std::pair<i32, i32>, 2>{{{1080, 1920}, {1080, 2400}}}) {
        const auto l = DetectWidescreenLayout(MakeDisplay(w, h));
        const f32 naive = 2.0f * std::atan(std::tan(0.5f * base_vfov) * l.usable_aspect);
        CHECK((l.aspect_class == AspectClass::Portrait && l.IsPortrait() && !l.IsWidescreen() &&
               l.projection.vertical_fov_rad > base_vfov &&
               l.projection.vertical_fov_rad <= kMaxVertPlusVfovRad + 1e-5f &&
               l.projection.horizontal_fov_rad > naive * 1.5f));
    }
    const auto strip = DetectWidescreenLayout(MakeDisplay(16000, 600));
    CHECK((strip.projection.vertical_fov_rad == doctest::Approx(base_vfov) &&
           strip.projection.horizontal_fov_rad <= kMaxHorPlusHfovRad + 1e-5f));

    // Non-square PAR, degenerate NaN inputs, and HeadlessPlatform initial layout.
    DisplayInput ana = MakeDisplay(1440, 1080);
    ana.pixel_aspect_ratio = 4.0f / 3.0f;
    const auto ana_l = DetectWidescreenLayout(ana);
    CHECK((ana_l.physical_aspect == doctest::Approx(16.0f / 9.0f) && ana_l.aspect_class == AspectClass::Wide16x9));

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    DisplayInput bad = MakeDisplay(0, -10, 0, 0, {5000, 5000, 100, 100}, nan);
    bad.pixel_aspect_ratio = nan;
    bad.reference_aspect = -1.0f;
    bad.max_hud_aspect = 0.0f;
    bad.base_vertical_fov_rad = nan;
    const auto safe = DetectWidescreenLayout(bad);
    CHECK((safe.drawable_rect == DisplayRectPx{0, 0, 1280, 720} && safe.safe_drawable_rect == safe.drawable_rect &&
           safe.hud_safe_rect == safe.drawable_rect && safe.ui_scale == doctest::Approx(1.0f) &&
           std::isfinite(safe.physical_aspect) && std::isfinite(safe.usable_aspect) &&
           std::isfinite(safe.projection.vertical_fov_rad) && std::isfinite(safe.projection.horizontal_fov_rad)));

    HeadlessPlatform hl;
    REQUIRE(hl.Initialize(WindowDesc{"", 2560u, 1080u}));
    CHECK((hl.CurrentDisplayLayout().aspect_class == AspectClass::Ultrawide21x9 &&
           hl.CurrentDisplayInput().drawable_width == 2560));
}

TEST_CASE("display_layout: viewport plan and scene camera focals") {
    DisplayConfig classic{.aspect_mode = DisplayAspectMode::Classic4x3};
    const auto p43 = ResolveViewportPlan(MakeDisplay(1280, 720), classic);
    CHECK((p43.render_extent == UVec2{960u, 720u} && p43.present_rect == DisplayRectPx{160, 0, 960, 720} &&
           p43.game_aspect == doctest::Approx(kStandard4x3Aspect) && p43.uses_offscreen_target));

    const auto p_cam43 = ResolveViewportPlan(MakeDisplay(1280, 720), DisplayConfig{}, false);
    CHECK((p_cam43.render_extent == UVec2{960u, 720u} && p_cam43.present_rect == DisplayRectPx{160, 0, 960, 720} &&
           p_cam43.uses_offscreen_target));

    const auto p720 = ResolveViewportPlan(MakeDisplay(1280, 720), DisplayConfig{});
    const auto p219 = ResolveViewportPlan(MakeDisplay(2560, 1080), DisplayConfig{});
    CHECK((p720.render_extent == UVec2{1280u, 720u} && !p720.uses_offscreen_target &&
           p219.render_extent == UVec2{2560u, 1080u} && !p219.uses_offscreen_target));

    const auto p329_a = ResolveViewportPlan(MakeDisplay(5120, 1440), DisplayConfig{});
    CHECK((p329_a.present_rect == DisplayRectPx{0, 0, 5120, 1440} && !p329_a.uses_offscreen_target));
    const auto p4x1_a = ResolveViewportPlan(MakeDisplay(3840, 960), DisplayConfig{});
    CHECK((p4x1_a.present_rect == DisplayRectPx{0, 0, 3840, 960} && !p4x1_a.uses_offscreen_target));
    const auto p5x1_a = ResolveViewportPlan(MakeDisplay(5000, 1000), DisplayConfig{});
    CHECK((p5x1_a.present_rect == DisplayRectPx{500, 0, 4000, 1000} && p5x1_a.uses_offscreen_target));
    const auto p329_f = ResolveViewportPlan(MakeDisplay(5120, 1440), {.aspect_mode = DisplayAspectMode::SuperWide32x9});
    CHECK((p329_f.present_rect == DisplayRectPx{0, 0, 5120, 1440} && !p329_f.uses_offscreen_target));

    const auto p_crt = ResolveViewportPlan(MakeDisplay(1920, 1080), {.aspect_mode = DisplayAspectMode::Classic4x3,
                                                                     .scale_mode = DisplayScaleMode::FitCrt});
    const i32 expected_crt_w = static_cast<i32>(std::llround(1080.0 * (4.0 / 3.0) * (128.0 / 105.0)));
    CHECK((p_crt.present_rect.w == expected_crt_w && p_crt.present_rect.h == 1080 &&
           p_crt.present_rect.x == (1920 - expected_crt_w) / 2 && p_crt.uses_offscreen_target));
    const auto p_stretch = ResolveViewportPlan(MakeDisplay(1920, 1080), {.aspect_mode = DisplayAspectMode::Classic4x3,
                                                                         .scale_mode = DisplayScaleMode::Stretch});
    CHECK((p_stretch.present_rect == DisplayRectPx{0, 0, 1920, 1080} && !p_stretch.uses_offscreen_target));

    const auto p_int43 = ResolveViewportPlan(MakeDisplay(1920, 1080), {.aspect_mode = DisplayAspectMode::Classic4x3,
                                                                       .scale_mode = DisplayScaleMode::Integer});
    CHECK((p_int43.integer_scale == 4u && p_int43.present_rect == DisplayRectPx{320, 60, 1280, 960} &&
           p_int43.render_extent == UVec2{1280u, 960u}));
    const auto p_int720 = ResolveViewportPlan(MakeDisplay(1280, 720), {.scale_mode = DisplayScaleMode::Integer});
    CHECK((p_int720.integer_scale == 3u && p_int720.present_rect == DisplayRectPx{0, 0, 1280, 720}));

    const auto p_1x = ResolveViewportPlan(MakeDisplay(1920, 1080),
                                          {.scale_mode = DisplayScaleMode::Integer, .internal_res = {1u, 0u, 0u}});
    CHECK((p_1x.render_extent == UVec2{426u, 240u} && p_1x.integer_scale == 4u &&
           p_1x.present_rect == DisplayRectPx{108, 60, 1704, 960}));
    const auto p_ssaa = ResolveViewportPlan(MakeDisplay(1280, 720),
                                            {.scale_mode = DisplayScaleMode::Integer, .internal_res = {4u, 0u, 0u}});
    CHECK((p_ssaa.render_extent == UVec2{1706u, 960u} && p_ssaa.present_rect == DisplayRectPx{0, 0, 1280, 720} &&
           p_ssaa.uses_offscreen_target));

    constexpr f32 kRef = 2000.0f / 240.0f;
    const Vec2 f43 = ResolveSceneCameraFocals(kRef, 4.0f / 3.0f);
    const Vec2 f169 = ResolveSceneCameraFocals(kRef, 16.0f / 9.0f);
    const Vec2 f54 = ResolveSceneCameraFocals(kRef, 5.0f / 4.0f);
    const Vec2 fp = ResolveSceneCameraFocals(kRef, 9.0f / 16.0f);
    CHECK((f43.y == doctest::Approx(kRef) && f43.x == doctest::Approx(6.25f) && f169.y == doctest::Approx(kRef) &&
           f169.x == doctest::Approx(kRef / (16.0f / 9.0f)) && f54.x == doctest::Approx(6.25f) &&
           f54.y == doctest::Approx(6.25f * 1.25f) && fp.x == doctest::Approx(6.25f) &&
           fp.y == doctest::Approx(6.25f * 9.0f / 16.0f)));
}

TEST_CASE("display_layout: widescreen column math, deadzone, guardband, and integer mode") {
    const auto dz_off = ComputeWidescreenColumns(kStandard4x3Aspect * 1.025f, kStandard4x3Aspect, false, false);
    CHECK((dz_off.base_width == 320u && dz_off.extra_per_side == 0u && dz_off.total_width == 320u &&
           dz_off.guard_per_side == 0u && dz_off.ring_inset_extra == 0u));
    const auto dz_enh = ComputeWidescreenColumns(kStandard4x3Aspect * 1.02f, kStandard4x3Aspect, false, true);
    CHECK((dz_enh.extra_per_side == 0u && dz_enh.total_width == 320u && dz_enh.guard_per_side == 0u &&
           dz_enh.ring_inset_extra == 2u));

    const auto c3210 = ComputeWidescreenColumns(32.0f / 10.0f);
    CHECK((c3210.extra_per_side == 224u && c3210.total_width == 768u && c3210.guard_per_side == 48u &&
           c3210.ring_inset_extra == (224u + 128u + 19u) / 20u));

    const auto c329 = ComputeWidescreenColumns(32.0f / 9.0f);
    CHECK((c329.extra_per_side == 267u && c329.total_width == 854u && c329.guard_per_side == 48u &&
           c329.ring_inset_extra == (267u + 128u + 19u) / 20u));

    const auto c4x1 = ComputeWidescreenColumns(4.0f);
    CHECK((c4x1.extra_per_side == 320u && c4x1.total_width == 960u && c4x1.guard_per_side == 48u &&
           c4x1.ring_inset_extra == (320u + 128u + 19u) / 20u));

    const auto c_clamp = ComputeWidescreenColumns(6.0f);
    CHECK((c_clamp.extra_per_side == 368u && c_clamp.total_width == 1056u && c_clamp.guard_per_side == 48u));

    const auto c_int_wide = ComputeWidescreenColumns(16.0f / 9.0f, kStandard4x3Aspect, true, false, 1920, 1080);
    CHECK((c_int_wide.extra_per_side == 80u && c_int_wide.total_width == 480u && c_int_wide.guard_per_side == 48u &&
           c_int_wide.ring_inset_extra == (80u + 128u + 19u) / 20u));

    const auto c_int_43 = ComputeWidescreenColumns(4.0f / 3.0f, kStandard4x3Aspect, true, true, 1280, 960);
    CHECK((c_int_43.extra_per_side == 0u && c_int_43.total_width == 320u && c_int_43.guard_per_side == 0u &&
           c_int_43.ring_inset_extra == 2u));
}

void RunInterpolationProfile(u32 sim_hz, u32 present_hz) {
    std::array<PoseTrack, 1> tracks{PoseTrack{.id = 1u}};
    CapturePrevPoses(tracks);
    FixedStepClock clock{std::chrono::nanoseconds(1'000'000'000LL / sim_hz)};
    const auto pstep = std::chrono::nanoseconds(1'000'000'000LL / present_hz);
    FrameArena arena{usize{256} * 1024u, usize{64} * 1024u};
    f32 last_x = -1.0f;
    const u32 frames = std::max(12u, (present_hz / std::max(1u, sim_hz)) * 2u + 2u);
    for (u32 f = 0; f < frames; ++f) {
        arena.swap(false);
        for (u64 s = 0, n = clock.Advance(pstep); s < n; ++s) {
            CapturePrevPoses(tracks);
            tracks[0].curr.position.x += 10.0f;
        }
        const f64 alpha = static_cast<f64>(clock.Remainder().count()) / static_cast<f64>(clock.StepDuration().count());
        const auto p = PresentInterpolated(tracks, alpha, arena.Current());
        REQUIRE((p.size() == 1u && p[0].pose.position.x >= last_x - 1e-4f));
        last_x = p[0].pose.position.x;
    }
    REQUIRE(last_x > 0.0f);

    CapturePrevPoses(tracks);
    tracks[0].curr.position.x = 1000.0f;
    tracks[0].teleported = true;
    arena.swap(false);
    const auto snap = PresentInterpolated(tracks, 0.25, arena.Current(), true);
    REQUIRE((std::abs(snap[0].pose.position.x - 1000.0f) < 1e-4f && !tracks[0].teleported));

    CapturePrevPoses(tracks);
    tracks[0].curr.position.x = 1020.0f;
    arena.swap(false);
    REQUIRE(std::abs(PresentInterpolated(tracks, 0.5, arena.Current(), true)[0].pose.position.x - 1010.0f) < 1e-4f);
}

TEST_CASE("interpolation_test: profiles_camera_clock_latch_arena_ui_and_rhi_dedup") {
    for (const auto& [sim_hz, pres_hz] : std::array<std::pair<u32, u32>, 3>{{{30u, 120u}, {60u, 240u}, {30u, 360u}}})
        RunInterpolationProfile(sim_hz, pres_hz);

    const CameraState prev{Vec3{0, 0, 0}, 3.0f, 0.5f, 10.0f};
    const CameraState curr{Vec3{10, 2, 4}, -3.0f, 0.7f, 14.0f};
    const CameraState mid = InterpolateCamera(prev, curr, false, 0.5f);
    const CameraState snap = InterpolateCamera(prev, curr, true, 0.25f);
    CHECK((std::abs(mid.position.x - 5.0f) < 1e-4f && std::abs(mid.distance - 12.0f) < 1e-4f &&
           std::abs(snap.position.x - 10.0f) < 1e-4f));

    FixedTimestepClock clock{1.0 / 60.0, 4u};
    const auto r1 = clock.Advance(1.0 / 120.0);
    const auto r2 = clock.Advance(1.0 / 120.0);
    CHECK((r1.sim_ticks == 0u && std::abs(r1.alpha - 0.5) < 1e-3 && r2.sim_ticks == 1u && r2.alpha < 1e-3));

    LateLatchInput latch;
    latch.Publish(HostInputRight, HostInputConfirm);
    const auto det = latch.Latch(false, {HostInputLeft, 0u});
    const auto fluid = latch.Latch(true, {HostInputLeft, 0u});
    CHECK((det.held_mask == HostInputLeft && det.pressed_mask == 0u && fluid.held_mask == HostInputRight &&
           fluid.pressed_mask == HostInputConfirm));

    FrameArena arena{usize{1024} * 1024, usize{64} * 1024};
    ArenaUIDrawList ui{arena.Current(), 512u};
    for (u32 i = 0; i < 64u; ++i) CHECK(ui.PushQuad({{static_cast<f32>(i), 0, 10, 10}, {1, 1, 1, 1}, 1u, 0u}));
    CHECK(ui.Count() == 64u);

    rhi::Device dev;
    const auto tex = dev.CreateTexture({16u, 16u, 1u, rhi::TextureFormat::RGBA8Unorm, "dedup", false, true});
    const auto vb = dev.CreateBuffer({256u, 16u, "vb", rhi::BufferUsage::Vertex});
    const std::vector<byte> px(16u * 16u * 4u, byte{0xAB});
    const std::vector<byte> verts(256u, byte{0x12});
    dev.ResetUploadStats();
    dev.BeginUploadBatch();
    CHECK((dev.UploadTextureRgba8(tex, px) && dev.UploadBuffer(vb, verts) && dev.EndUploadBatch()));
    const auto st1 = dev.GetUploadStats();
    CHECK((st1.staging_submits == 1u && st1.texture_uploads == 1u && st1.buffer_uploads == 1u));
    dev.BeginUploadBatch();
    CHECK((dev.UploadTextureRgba8(tex, px) && dev.UploadBuffer(vb, verts) && dev.EndUploadBatch()));
    const auto st2 = dev.GetUploadStats();
    CHECK((st2.staging_submits == 1u && st2.uploads_skipped_dedup == 2u));
    dev.DestroyBuffer(vb);
    dev.DestroyTexture(tex);
}

TEST_CASE("interpolation_test: vsync_jitter_hfr_monotonic_nonfinite_yaw_orbit_and_projection") {
    // 1. Vsync jitter snap at 60Hz.
    FixedTimestepClock jitter_clk{1.0 / 60.0, 4u};
    for (f64 j : {0.00020, -0.00020, 0.00018, -0.00019, 0.00024, -0.00024, 0.00010, -0.00015, 0.00021, -0.00012,
                  0.00005, -0.00022}) {
        const auto res = jitter_clk.Advance(1.0 / 60.0 + j);
        CHECK((res.sim_ticks == 1u && res.alpha == doctest::Approx(0.0).epsilon(1e-9) &&
               jitter_clk.Alpha() == doctest::Approx(0.0).epsilon(1e-9)));
    }

    // 2. HFR monotonic presentation 120-240Hz + exact 180Hz boundary.
    for (u32 hz : {120u, 144u, 165u, 180u, 240u}) {
        FixedTimestepClock clk{1.0 / 60.0, 6u};
        TransformPose prev{{0, 0, 0}, {1, 0, 0, 0}, {1, 1, 1}};
        TransformPose curr{{6, 0, 0}, {1, 0, 0, 0}, {1, 1, 1}};
        f64 last_a = -1.0;
        f32 last_x = -1.0f;
        u32 ticks = 0u;
        for (u32 f = 0; f < hz; ++f) {
            const auto r = clk.Advance(1.0 / static_cast<f64>(hz));
            CHECK((std::isfinite(r.alpha) && r.alpha >= 0.0 && r.alpha <= 1.0));
            if (r.sim_ticks == 0u)
                CHECK(r.alpha > last_a);
            else {
                for (u32 t = 0; t < r.sim_ticks; ++t) {
                    prev.position = curr.position;
                    curr.position.x += 6.0f;
                }
                ticks += r.sim_ticks;
            }
            const auto pose = InterpolateTransform(prev, curr, false, static_cast<f32>(r.alpha));
            CHECK((std::isfinite(pose.position.x) && pose.position.x >= last_x));
            last_x = pose.position.x;
            last_a = r.alpha;
        }
        CHECK((ticks >= 59u && ticks <= 61u));
    }
    FixedTimestepClock c180{1.0 / 60.0, 4u};
    CHECK((c180.Advance(1.0 / 180.0).sim_ticks == 0u && c180.Advance(1.0 / 180.0).sim_ticks == 0u));
    const auto t3 = c180.Advance(1.0 / 180.0);
    CHECK((t3.sim_ticks == 1u && t3.alpha == doctest::Approx(0.0).epsilon(1e-9)));

    // 3. Non-finite alpha + antipodal quaternions.
    const TransformPose tp{{2, 3, 4}, {1, 0, 0, 0}, {1, 1, 1}};
    const TransformPose tc{{10, 11, 12}, {0, 1, 0, 0}, {2, 2, 2}};
    const CameraState cp{{1, 2, 3}, 0.5f, 0.2f, 5.0f, {0.5f, -0.5f, 0.25f}};
    const CameraState cc{{9, 6, 7}, 1.5f, 0.4f, 9.0f, {2.5f, 1.5f, -0.75f}};
    for (f32 bad : {std::numeric_limits<f32>::quiet_NaN(), std::numeric_limits<f32>::infinity(),
                    -std::numeric_limits<f32>::infinity()}) {
        const auto p = InterpolateTransform(tp, tc, false, bad);
        const auto ps = InterpolateTransform(tp, tc, true, bad);
        const auto c = InterpolateCamera(cp, cc, false, bad);
        const auto cs = InterpolateCamera(cp, cc, true, bad);
        CHECK((p.position.x == doctest::Approx(2.0f) && ps.position.x == doctest::Approx(10.0f) &&
               c.position.x == doctest::Approx(1.0f) && c.pan_offset.x == doctest::Approx(0.5f) &&
               cs.position.x == doctest::Approx(9.0f) && cs.pan_offset.x == doctest::Approx(2.5f)));
    }
    const Quat q = math::Normalize(Quat{0.8f, 0.2f, 0.4f, -0.1f});
    const auto mid_a = InterpolateTransform({Vec3{0.0f}, q, Vec3{1.0f}}, {Vec3{0.0f}, -q, Vec3{1.0f}}, false, 0.5f);
    CHECK((std::isfinite(mid_a.rotation.w) && std::abs(math::Dot(q, mid_a.rotation)) > 0.9999f));

    // 4. Multi-turn yaw, pan_offset, SE(3) orbit, cut_epoch, and discrete sprite cel.
    constexpr f32 kPi = std::numbers::pi_v<f32>;
    constexpr f32 kDeg = kPi / 180.0f;
    const auto md = InterpolateCamera({Vec3{0.0f}, 350.0f * kDeg, 0.1f, 8.0f, {0, 1, 2}},
                                      {Vec3{4.0f}, 10.0f * kDeg, 0.5f, 12.0f, {2, 5, -2}}, false, 0.5f);
    CHECK((std::remainder(md.yaw_rad, 2.0f * kPi) == doctest::Approx(0.0f).epsilon(1e-4f) &&
           md.pan_offset.x == doctest::Approx(1.0f) && md.pan_offset.y == doctest::Approx(3.0f) &&
           md.pan_offset.z == doctest::Approx(0.0f)));
    const CameraState mt_p{Vec3{0.0f}, 3.0f * kPi + 0.1f, 0, 5, {-1, 0, 0}};
    const CameraState mt_c{Vec3{0.0f}, -kPi - 0.1f, 0, 5, {3, 0, 0}};
    const auto mt_m = InterpolateCamera(mt_p, mt_c, false, 0.5f);
    const auto mt_s = InterpolateCamera(mt_p, mt_c, true, 0.25f);
    CHECK((mt_m.yaw_rad == doctest::Approx(3.0f * kPi).epsilon(1e-4f) && mt_m.pan_offset.x == doctest::Approx(1.0f) &&
           mt_s.yaw_rad == doctest::Approx(mt_c.yaw_rad) && mt_s.pan_offset.x == doctest::Approx(3.0f)));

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
    for (f32 a : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
        CHECK(math::Length(InterpolateCamera(op, oc, false, a).position - pivot) ==
              doctest::Approx(10.0f).epsilon(1e-4f));

    CameraState cut = oc;
    cut.target = {50, 0, 50};
    cut.position = {60, 0, 50};
    cut.cut_epoch = 2u;
    const auto cs = InterpolateCamera(op, cut, false, 0.25f);
    CHECK((cs.position.x == doctest::Approx(60.0f) && cs.target.x == doctest::Approx(50.0f) && cs.cut_epoch == 2u));

    const SpriteCelState sp{{0, 0, 0}, {1, 1}, 3u, false, false, 7u};
    const SpriteCelState sc{{10, 0, 0}, {2, 2}, 4u, true, false, 7u};
    const auto sm = InterpolateSpriteCel(sp, sc, false, 0.5f);
    const auto se = InterpolateSpriteCel(sp, sc, false, 1.0f);
    SpriteCelState s_cut = sc;
    s_cut.cut_epoch = 8u;
    const auto ss = InterpolateSpriteCel(sp, s_cut, false, 0.1f);
    CHECK((sm.position.x == doctest::Approx(5.0f) && sm.cel_index == 3u && !sm.flip_x &&
           se.position.x == doctest::Approx(10.0f) && se.cel_index == 4u && se.flip_x &&
           ss.position.x == doctest::Approx(10.0f) && ss.cel_index == 4u && ss.flip_x));

    // 5. Hor+ viewport projection & visibility guard band.
    constexpr f32 kBaseVfov = kPi / 3.0f;
    constexpr f32 kDepth = 10.0f;
    f32 prev_hfov = 0.0f;
    f32 prev_margin = 0.0f;
    for (const auto& [w, h] : std::array<std::pair<u32, u32>, 8>{{{1080u, 1920u},
                                                                  {1080u, 1080u},
                                                                  {1280u, 960u},
                                                                  {1280u, 800u},
                                                                  {1920u, 1080u},
                                                                  {2520u, 1080u},
                                                                  {3840u, 1080u},
                                                                  {5760u, 1080u}}}) {
        const auto pr = ComputeViewportProjection(w, h, kBaseVfov);
        const f32 bw = kDepth * std::tan(0.5f * pr.horizontal_fov_rad);
        const f32 mg = bw * pr.guard_band_margin_x;
        auto no_g = pr;
        no_g.guard_band_margin_x = no_g.guard_band_margin_y = 0.0f;
        CHECK((pr.aspect_ratio == doctest::Approx(static_cast<f32>(w) / static_cast<f32>(h)) &&
               pr.vertical_fov_rad == doctest::Approx(kBaseVfov) && pr.horizontal_fov_rad > prev_hfov &&
               mg > prev_margin && !IsSphereVisible(no_g, {bw * 1.05f, 0, -kDepth}, 0.01f) &&
               IsSphereVisible(pr, {bw * 1.05f, 0, -kDepth}, 0.01f) &&
               !IsSphereVisible(pr, {bw * 2.0f, 0, -kDepth}, 0.2f) && !IsSphereVisible(pr, {0, 0, 5}, 0.5f) &&
               !IsSphereVisible(pr, {0, 0, -2000}, 1.0f)));
        prev_hfov = pr.horizontal_fov_rad;
        prev_margin = mg;
    }
    const auto pz = ComputeViewportProjection(0u, 0u, kBaseVfov);
    CHECK((std::isfinite(pz.aspect_ratio) && pz.aspect_ratio == doctest::Approx(kBaseAspectRatio) &&
           std::isfinite(pz.horizontal_fov_rad)));
}

} // namespace
