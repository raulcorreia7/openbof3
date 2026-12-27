#include <bof3/extras/achievements.hpp>
#include <bof3/extras/dev_room.hpp>
#include <bof3/extras/enhanced_settings.hpp>
#include <bof3/extras/hud_overlays.hpp>
#include <bof3/extras/studio_hd_reverb.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3::extras;

TEST_CASE("bof3_extras StudioHdReverb SIMD matches scalar reference across impulse and stereo blocks") {
    CHECK(StudioHdReverb::SimdTargetName() != nullptr);

    StudioHdReverb ref{};
    StudioHdReverb simd{};
    ref.Reset();
    simd.Reset();

    constexpr core::u32 kFrames = 2048u;
    core::f32 max_err = 0.0f;
    for (core::u32 i = 0u; i < kFrames; ++i) {
        const core::f32 in_l = (i < 64u) ? std::sin(static_cast<core::f32>(i) * 0.23f) * 0.7f : 0.0f;
        const core::f32 in_r = (i < 64u) ? std::cos(static_cast<core::f32>(i) * 0.31f) * 0.7f : 0.0f;
        core::f32 rl = 0.0f;
        core::f32 rr = 0.0f;
        core::f32 sl = 0.0f;
        core::f32 sr = 0.0f;
        ref.StepStereoScalar(in_l, in_r, 0.76f, 0.34f, rl, rr);
        simd.StepStereoSimd(in_l, in_r, 0.76f, 0.34f, sl, sr);
        max_err = std::max(max_err, std::abs(rl - sl));
        max_err = std::max(max_err, std::abs(rr - sr));
    }
    CHECK(max_err < 1e-5f);
}

TEST_CASE("bof3_extras DevRoom map, roster, and HUD overlay planner are self-contained") {
    bof3::FieldMap map{};
    BuildDevRoomFieldMap(map);
    CHECK(map.width == kDevRoomMapWidth);
    CHECK(map.height == kDevRoomMapHeight);
    CHECK(map.placements.size() == DevRoomEntities().size());
    CHECK(map.units.empty());

    const auto plan = BuildOverlayFramePlan(HudVisibilityContext{.phase = ScenePhase::Gameplay});
    EnhancedSettings settings{};
    settings.show_boss_hp_bar = true;
    ScalingRuntimeState scaling{};
    scaling.dragon_tier = 7;
    HudToastState toast{};
    toast.Show("Saved!");
    const auto layout =
        BuildExtraHudOverlayLayout(plan, settings, scaling, toast, ExtraHudBossInfo{true, "Myria", 5000, 10000});
    CHECK(layout.show_dt_badge);
    CHECK(layout.dt_text.View() == "DT 7");
    CHECK(layout.show_toast);
    CHECK(layout.toast_text == "Saved!");
    CHECK(layout.show_boss_bar);
    CHECK(layout.boss_hp_ratio == doctest::Approx(0.5f));
}

} // namespace
