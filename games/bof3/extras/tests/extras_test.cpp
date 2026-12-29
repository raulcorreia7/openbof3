#include <bof3/extras/achievements.hpp>
#include <bof3/extras/dev_room.hpp>
#include <bof3/extras/enhanced_settings.hpp>
#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/extras/hud_overlays.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/extras/studio_hd_reverb.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3::extras;
using namespace sim::scaling;

TEST_CASE("bof3_extras: StudioHdReverb SIMD, DevRoom, HUD overlays, VanillaCaps, and GameplayFixes") {
    CHECK(StudioHdReverb::SimdTargetName() != nullptr);
    StudioHdReverb ref{};
    StudioHdReverb simd{};
    ref.Reset();
    simd.Reset();
    core::f32 max_err = 0.0f;
    for (core::u32 i = 0u; i < 2048u; ++i) {
        const core::f32 il = (i < 64u) ? std::sin(static_cast<core::f32>(i) * 0.23f) * 0.7f : 0.0f;
        const core::f32 ir = (i < 64u) ? std::cos(static_cast<core::f32>(i) * 0.31f) * 0.7f : 0.0f;
        core::f32 rl = 0.0f;
        core::f32 rr = 0.0f;
        core::f32 sl = 0.0f;
        core::f32 sr = 0.0f;
        ref.StepStereoScalar(il, ir, 0.76f, 0.34f, rl, rr);
        simd.StepStereoSimd(il, ir, 0.76f, 0.34f, sl, sr);
        max_err = std::max({max_err, std::abs(rl - sl), std::abs(rr - sr)});
    }
    CHECK(max_err < 1e-5f);

    bof3::FieldMap map{};
    BuildDevRoomFieldMap(map);
    CHECK((map.width == kDevRoomMapWidth && map.height == kDevRoomMapHeight &&
           map.placements.size() == DevRoomEntities().size() && map.units.empty()));

    const auto plan = BuildOverlayFramePlan(HudVisibilityContext{.phase = ScenePhase::Gameplay});
    EnhancedSettings settings{.show_boss_hp_bar = true};
    ScalingRuntimeState scaling{.dragon_tier = 7};
    HudToastState toast{};
    toast.Show("Saved!");
    const auto layout = BuildExtraHudOverlayLayout(plan, settings, scaling, toast, {true, "Myria", 5000, 10000});
    CHECK((layout.show_dt_badge && layout.dt_text.View() == "DT 7" && layout.show_toast &&
           layout.toast_text == "Saved!" && layout.show_boss_bar && layout.boss_hp_ratio == doctest::Approx(0.5f)));
    settings.vanilla_caps = true;
    const auto vlayout = BuildExtraHudOverlayLayout(plan, settings, scaling, toast, {true, "Myria", 5000, 10000},
                                                    {true, true, 100u, 0.5f});
    CHECK((!vlayout.show_dt_badge && !vlayout.show_encounter_badge && !vlayout.show_boss_bar && vlayout.show_toast));

    CHECK((VanillaCaps::kMaxLevel == 99 && VanillaCaps::kMaxHp == 999 && VanillaCaps::kMaxAp == 999 &&
           VanillaCaps::kMaxStat == 999 && VanillaCaps::kMaxDamage == 9999 && VanillaCaps::kMaxZenny == 9999999 &&
           VanillaCaps::kMaxActiveParty == 3u && VanillaCaps::kMaxBattleEnemies == 8u &&
           VanillaCaps::kMaxFieldActors == 30u && VanillaCaps::kMaxItemStack == 99u &&
           VanillaCaps::kMaxGearSlots == 6u && VanillaCaps::kMaxVillageFood == 99u &&
           VanillaCaps::kMaxVillageFairies == 60u));
    VanillaCaps unlocked{};
    VanillaCaps vanilla{.enabled = true};
    CHECK((!unlocked.enabled && unlocked.ClampLevel(255) == 255 && unlocked.ClampHp(50000) == 50000 &&
           unlocked.ClampAp(2500) == 2500 && unlocked.ClampStat(1500) == 1500 && unlocked.ClampDamage(50000) == 50000 &&
           unlocked.ClampDamage(-50000) == -50000 && unlocked.ClampZenny(50000000) == 50000000 &&
           unlocked.ClampItemStack(999u) == 999u));
    CHECK((vanilla.ClampLevel(255) == 99 && vanilla.ClampLevel(0) == 1 && vanilla.ClampHp(50000) == 999 &&
           vanilla.ClampAp(2500) == 999 && vanilla.ClampStat(1500) == 999 && vanilla.ClampDamage(50000) == 9999 &&
           vanilla.ClampDamage(-50000) == -9999 && vanilla.ClampZenny(50000000) == 9999999 &&
           vanilla.ClampItemStack(999u) == 99u));

    GameplayFixes fixes{};
    CHECK((kGameplayFixCount == 10u && kGameplayFixCatalog.size() == 10u && !fixes.AnyEnabled() &&
           fixes == GameplayFixes::Classic()));
    for (const GameplayFixMeta& m : kGameplayFixCatalog) {
        CHECK((fixes.GetById(m.id).has_value() && !*fixes.GetById(m.id) && fixes.SetById(m.cli_key, true) &&
               *fixes.GetById(m.id)));
    }
    CHECK((fixes == GameplayFixes::AllEnabled() && !fixes.SetById("fixes.nonexistent", true) &&
           !fixes.GetById("fixes.nonexistent").has_value() && fixes.Effective(true) == GameplayFixes::Classic() &&
           fixes.Effective(false) == GameplayFixes::AllEnabled()));
}

TEST_CASE("bof3_extras scaling_runtime: TOML, HP scaling, regen cap, crit latch, dynamic packs, rewards, dragon AP") {
    const auto ok = LoadScalingConfigFromText(SerializeScalingConfigTOML(DefaultScalingConfig()));
    CHECK((ok.has_value() && ok->loaded_from_vfs && !ok->vanilla_caps));
    CHECK_FALSE(LoadScalingConfigFromText("[dragon_tier]\nnonexistent_typo_key = 42\n").has_value());

    const core::i64 uncapped_hp = EvaluateScaledEnemyStat(ScalingRuntimeState{.vanilla_caps = false}, EnemyStatKind::Hp,
                                                          20000, 10, 80, 10, ScaleCurve::Balanced, true);
    const core::i64 clamped_hp = EvaluateScaledEnemyStat(ScalingRuntimeState{.vanilla_caps = true}, EnemyStatKind::Hp,
                                                         20000, 10, 80, 10, ScaleCurve::Balanced, true);
    CHECK((uncapped_hp > kEnemyHpCap && clamped_hp > 0 && clamped_hp <= kEnemyHpCap));

    ScalingRuntimeState st{};
    TurnRegenRequest req{.raw_stat = 400,
                         .battle_regen_percent = 100,
                         .is_party = false,
                         .is_hp = true,
                         .healing = true,
                         .is_boss = false,
                         .curve = ScaleCurve::Balanced};
    const core::i64 n_regen = EvaluateScaledTurnRegen(st, 50000, req);
    req.is_boss = true;
    const core::i64 b_regen = EvaluateScaledTurnRegen(st, 50000, req);
    CHECK((n_regen > 0 && b_regen > 0 && b_regen < n_regen));

    AoeCritPresentationLatch latch{};
    CHECK((!latch.Consume(false) && latch.Consume(true) && !latch.Consume(true)));
    latch.Reset();
    CHECK((latch.Consume(true) && !latch.Consume(true)));

    bof3::FieldMap area{};
    for (core::u32 i = 1u; i <= 4u; ++i)
        area.units.push_back(bof3::Enemy{.name = "Slime", .id = i, .hp = 50, .level = 5u});
    const std::array<bof3::Enemy, 1> base{area.units.front()};
    ScalingRuntimeState dt0{.active_curve = ScaleCurve::Balanced, .dragon_tier = 0};
    ScalingRuntimeState dt15{.active_curve = ScaleCurve::Dynamic, .dragon_tier = 15};
    CHECK(RollDynamicEncounterPack(dt0, area, base, 20, 0x123456ULL).size() == 1u);
    CHECK(RollDynamicEncounterPack(dt15, area, base, 50, 0xCAFEBABEULL).size() ==
          RollDynamicEncounterPack(dt15, area, base, 50, 0xCAFEBABEULL).size());
    bool reinforced = false;
    for (core::u64 seed = 1u; seed <= 64u && !reinforced; ++seed)
        reinforced = RollDynamicEncounterPack(dt15, area, base, 50, seed).size() > 1u;
    CHECK(reinforced);

    ScalingRuntimeState dt12{.active_curve = ScaleCurve::Dynamic, .dragon_tier = 12};
    const core::i32 pcrit = EvaluateUnifiedPhysicalCritPct(dt12, 10, 120, 40, true, 50);
    const core::i32 scrit = EvaluateUnifiedSpellCritPct(dt12, 150, 40, pcrit, true);
    CHECK((pcrit > 0 && scrit > 0 && scrit <= 40 && ApplySpellCritDamageScaled(dt12, 1000) > 1000));
    CHECK(ScaleBattleReward(dt12, RewardKind::EnemyExp, 200, 10, 50, 50, false) >
          ScaleBattleReward(ScalingRuntimeState{.active_curve = ScaleCurve::Off, .dragon_tier = 0},
                            RewardKind::EnemyExp, 200, 10, 10, 10, false));

    DragonApTurnState dts{};
    const auto res = ResolveDragonApUpkeep(dts, 3, 50, 10, 0, 50);
    CHECK((res.upkeep_cost == 5 && !res.clear_regen_acc && dts.phase == DragonApTurnPhase::Handled &&
           !IsDragonFormRevertedThisRound(dts, 3)));
    NotifyDragonFormReverted(dts, 3);
    CHECK((dts.phase == DragonApTurnPhase::FormReverted && IsDragonFormRevertedThisRound(dts, 3)));
    const auto reg = ConsumeDragonApRegenHook(dts, 3, false, 12);
    CHECK((reg.handled && reg.clear_regen_acc && reg.value == 12));
}

} // namespace
