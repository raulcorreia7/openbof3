#include <bof3/extras/achievements.hpp>
#include <bof3/extras/dev_room.hpp>
#include <bof3/extras/enhanced_settings.hpp>
#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/extras/hud_overlays.hpp>
#include <bof3/extras/studio_hd_reverb.hpp>
#include <bof3/story/adult/area_adult.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/turn_scheduler.hpp>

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

TEST_CASE("bof3_extras GameplayFixes defaults to classic parity and toggles all 6 retail fixes") {
    GameplayFixes fixes{};
    CHECK_FALSE(fixes.AnyEnabled());
    CHECK(fixes == GameplayFixes::Classic());

    for (const GameplayFixMeta& meta : kGameplayFixCatalog) {
        REQUIRE(fixes.GetById(meta.id).has_value());
        CHECK_FALSE(*fixes.GetById(meta.id));
        CHECK(fixes.SetById(meta.cli_key, true));
        CHECK(*fixes.GetById(meta.id));
    }
    CHECK(fixes == GameplayFixes::AllEnabled());
    CHECK_FALSE(fixes.SetById("fixes.nonexistent", true));
    CHECK_FALSE(fixes.GetById("fixes.nonexistent").has_value());
    CHECK(fixes.Effective(true) == GameplayFixes::Classic());
    CHECK(fixes.Effective(false) == GameplayFixes::AllEnabled());

    // 1. Desert notes fix (classic US east/east error vs corrected north/west).
    CHECK(bof3::story::DesertDirectionsNote(false).find("East") != core::StrView::npos);
    CHECK(bof3::story::DesertDirectionsNote(true).find("West") != core::StrView::npos);

    // 2. Battle item cancel rollback fix (classic reverts mid-turn equip vs fix preserves gear).
    const bof3::battle::PendingTurnItemRollback pending{
        .reserved_count = 1u,
        .swapped_equip_mid_turn = true,
        .pre_swap_equip_id = 10u,
        .post_swap_equip_id = 25u,
    };
    const auto classic_cancel = bof3::battle::CancelQueuedTurnItem(pending, false);
    const auto fixed_cancel = bof3::battle::CancelQueuedTurnItem(pending, true);
    CHECK_FALSE(classic_cancel.equip_preserved);
    CHECK(classic_cancel.active_equip_id == 10u);
    CHECK(fixed_cancel.equip_preserved);
    CHECK(fixed_cancel.active_equip_id == 25u);

    // 3. Magic defense / absorption clamp fix.
    bof3::ElementalAffinity absorb{};
    absorb.resistance.fill(bof3::kDefaultElementRank);
    absorb.resistance[0] = 7u; // Fire absorb (-100%)
    sim::DeterministicRng rng_a{0x1234u, sim::RngMode::Original};
    sim::DeterministicRng rng_b{0x1234u, sim::RngMode::Original};
    bof3::battle::CombatOptions opts_classic{};
    bof3::battle::CombatOptions opts_fixed{};
    opts_fixed.fixes = &fixes;
    const core::i64 magic_classic = bof3::battle::CombatResolver::RollMagicDamage(
        1, 0, 500, 1u, &absorb, bof3::battle::FormationId::Normal, false, false, false, opts_classic, rng_a);
    const core::i64 magic_fixed = bof3::battle::CombatResolver::RollMagicDamage(
        1, 0, 500, 1u, &absorb, bof3::battle::FormationId::Normal, false, false, false, opts_fixed, rng_b);
    CHECK(magic_classic == 0);
    CHECK(magic_fixed == -1);

    // 4. EX-turn exact agility sum vs truncated integer average (enemies 10 and 11 -> sum 21, trunc avg 10).
    // Actor agility 20 satisfies classic 2*10 <= 20, but fails exact 2*21 <= 20*2 (42 <= 40 is false).
    CHECK(bof3::battle::TurnScheduler::QualifiesForExTurn(20, 21 / 2, 11));
    CHECK_FALSE(bof3::battle::TurnScheduler::QualifiesForExTurnExact(20, 21, 2, 11));
    CHECK(bof3::battle::TurnScheduler::QualifiesForExTurnExact(21, 21, 2, 11));
}

} // namespace
