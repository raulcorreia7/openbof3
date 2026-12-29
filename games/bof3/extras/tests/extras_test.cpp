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
#include <limits>
#include <vector>

namespace extras_test_section {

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

    // Vanilla mode hides enhanced HUD badges while still allowing active gameplay notices.
    settings.vanilla_caps = true;
    const auto vanilla_layout =
        BuildExtraHudOverlayLayout(plan, settings, scaling, toast, ExtraHudBossInfo{true, "Myria", 5000, 10000},
                                   ExtraHudEncounterInfo{true, true, 100u, 0.5f});
    CHECK_FALSE(vanilla_layout.show_dt_badge);
    CHECK_FALSE(vanilla_layout.show_encounter_badge);
    CHECK_FALSE(vanilla_layout.show_boss_bar);
    CHECK(vanilla_layout.show_toast);
}

TEST_CASE("bof3_extras VanillaCaps exposes opt-in PS1 ceilings without constraining unlocked mode") {
    CHECK(VanillaCaps::kMaxLevel == 99);
    CHECK(VanillaCaps::kMaxHp == 999);
    CHECK(VanillaCaps::kMaxAp == 999);
    CHECK(VanillaCaps::kMaxStat == 999);
    CHECK(VanillaCaps::kMaxDamage == 9999);
    CHECK(VanillaCaps::kMaxZenny == 9999999);
    CHECK(VanillaCaps::kMaxActiveParty == 3u);
    CHECK(VanillaCaps::kMaxBattleEnemies == 8u);
    CHECK(VanillaCaps::kMaxFieldActors == 30u);
    CHECK(VanillaCaps::kMaxItemStack == 99u);
    CHECK(VanillaCaps::kMaxGearSlots == 6u);
    CHECK(VanillaCaps::kMaxVillageFood == 99u);
    CHECK(VanillaCaps::kMaxVillageFairies == 60u);

    VanillaCaps unlocked{};
    CHECK_FALSE(unlocked.enabled);
    CHECK(unlocked.ClampLevel(255) == 255);
    CHECK(unlocked.ClampHp(50000) == 50000);
    CHECK(unlocked.ClampAp(2500) == 2500);
    CHECK(unlocked.ClampStat(1500) == 1500);
    CHECK(unlocked.ClampDamage(50000) == 50000);
    CHECK(unlocked.ClampDamage(-50000) == -50000);
    CHECK(unlocked.ClampZenny(50000000) == 50000000);
    CHECK(unlocked.ClampItemStack(999u) == 999u);

    VanillaCaps vanilla{.enabled = true};
    CHECK(vanilla.ClampLevel(255) == 99);
    CHECK(vanilla.ClampLevel(0) == 1);
    CHECK(vanilla.ClampHp(50000) == 999);
    CHECK(vanilla.ClampAp(2500) == 999);
    CHECK(vanilla.ClampStat(1500) == 999);
    CHECK(vanilla.ClampDamage(50000) == 9999);
    CHECK(vanilla.ClampDamage(-50000) == -9999);
    CHECK(vanilla.ClampZenny(50000000) == 9999999);
    CHECK(vanilla.ClampItemStack(999u) == 99u);
}

TEST_CASE("bof3_extras GameplayFixes defaults to classic parity and toggles all 10 retail fixes") {
    GameplayFixes fixes{};
    CHECK(kGameplayFixCount == 10u);
    CHECK(kGameplayFixCatalog.size() == 10u);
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
}

} // namespace

} // namespace extras_test_section

namespace scaling_integration_test_section {

namespace {

using namespace bof3::extras;
using namespace sim::scaling;

TEST_CASE("bof3_extras scaling_runtime: parses TOML overrides and rejects malformed keys") {
    const std::string canonical = SerializeScalingConfigTOML(DefaultScalingConfig());
    const auto ok = LoadScalingConfigFromText(canonical);
    REQUIRE(ok.has_value());
    CHECK(ok->loaded_from_vfs);
    CHECK_FALSE(ok->vanilla_caps);

    const auto bad = LoadScalingConfigFromText(R"toml(
[dragon_tier]
nonexistent_typo_key = 42
)toml");
    CHECK_FALSE(bad.has_value());
}

TEST_CASE("bof3_extras scaling_runtime: unlocked i64 enemy HP exceeds 32767 while vanilla_caps clamps") {
    ScalingRuntimeState unlocked{};
    unlocked.vanilla_caps = false;
    ScalingRuntimeState vanilla{};
    vanilla.vanilla_caps = true;

    const core::i64 uncapped_hp =
        EvaluateScaledEnemyStat(unlocked, EnemyStatKind::Hp, 20000, 10, 80, 10, ScaleCurve::Balanced, true);
    const core::i64 clamped_hp =
        EvaluateScaledEnemyStat(vanilla, EnemyStatKind::Hp, 20000, 10, 80, 10, ScaleCurve::Balanced, true);

    CHECK(uncapped_hp > kEnemyHpCap);
    CHECK(clamped_hp <= kEnemyHpCap);
    CHECK(clamped_hp > 0);
}

TEST_CASE("bof3_extras scaling_runtime: EvaluateScaledTurnRegen applies boss anti-sponge cap") {
    ScalingRuntimeState state{};
    TurnRegenRequest normal_req{};
    normal_req.raw_stat = 400;
    normal_req.battle_regen_percent = 100;
    normal_req.is_party = false;
    normal_req.is_hp = true;
    normal_req.healing = true;
    normal_req.is_boss = false;
    normal_req.curve = ScaleCurve::Balanced;

    TurnRegenRequest boss_req = normal_req;
    boss_req.is_boss = true;

    const core::i64 normal_regen = EvaluateScaledTurnRegen(state, 50000, normal_req);
    const core::i64 boss_regen = EvaluateScaledTurnRegen(state, 50000, boss_req);
    CHECK(normal_regen > 0);
    CHECK(boss_regen > 0);
    CHECK(boss_regen < normal_regen);
}

TEST_CASE("bof3_extras scaling_runtime: AoeCritPresentationLatch fires once per multi-target crit action") {
    AoeCritPresentationLatch latch{};
    CHECK_FALSE(latch.Consume(false));
    CHECK(latch.Consume(true));
    CHECK_FALSE(latch.Consume(true));
    CHECK_FALSE(latch.Consume(true));

    latch.Reset();
    CHECK(latch.Consume(true));
    CHECK_FALSE(latch.Consume(true));
}

TEST_CASE("bof3_extras scaling_runtime: dynamic encounter pack is deterministic and scales with Dragon Tier") {
    ScalingRuntimeState dt0{};
    dt0.dragon_tier = 0;
    dt0.active_curve = ScaleCurve::Balanced;

    ScalingRuntimeState dt15{};
    dt15.dragon_tier = 15;
    dt15.active_curve = ScaleCurve::Dynamic;

    bof3::FieldMap area{};
    for (core::u32 i = 1u; i <= 4u; ++i) {
        bof3::Enemy e{};
        e.id = i;
        e.name = "Slime";
        e.hp = 50;
        e.level = 5u;
        area.units.push_back(e);
    }
    const std::array<bof3::Enemy, 1> base{area.units.front()};

    const auto pack_dt0 = RollDynamicEncounterPack(dt0, area, base, 20, 0x123456ULL);
    CHECK(pack_dt0.size() == 1u);

    const auto pack_a = RollDynamicEncounterPack(dt15, area, base, 50, 0xCAFEBABEULL);
    const auto pack_b = RollDynamicEncounterPack(dt15, area, base, 50, 0xCAFEBABEULL);
    CHECK(pack_a.size() == pack_b.size());

    bool saw_reinforcement = false;
    for (core::u64 seed = 1u; seed <= 64u; ++seed) {
        if (RollDynamicEncounterPack(dt15, area, base, 50, seed).size() > 1u) {
            saw_reinforcement = true;
            break;
        }
    }
    CHECK(saw_reinforcement);
}

TEST_CASE("bof3_extras scaling_runtime: unified physical/spell crit catch-up and victory rewards scale with DT") {
    ScalingRuntimeState state{};
    state.active_curve = ScaleCurve::Dynamic;
    state.dragon_tier = 12;

    const core::i32 phys_crit = EvaluateUnifiedPhysicalCritPct(state, 10, 120, 40, true, 50);
    const core::i32 spell_crit = EvaluateUnifiedSpellCritPct(state, 150, 40, phys_crit, true);
    CHECK(phys_crit > 0);
    CHECK(spell_crit > 0);
    CHECK(spell_crit <= 40);
    CHECK(ApplySpellCritDamageScaled(state, 1000) > 1000);

    const core::i64 exp_dt0 = ScaleBattleReward(ScalingRuntimeState{.active_curve = ScaleCurve::Off, .dragon_tier = 0},
                                                RewardKind::EnemyExp, 200, 10, 10, 10, false);
    const core::i64 exp_dt12 = ScaleBattleReward(state, RewardKind::EnemyExp, 200, 10, 50, 50, false);
    CHECK(exp_dt12 > exp_dt0);
}

TEST_CASE("bof3_extras scaling_runtime: DragonApTurnPhase::FormReverted bridges upkeep and regen suppression") {
    DragonApTurnState turn_state{};
    const auto resolved = ResolveDragonApUpkeep(turn_state, 3, 50, 10, 0, 50);
    CHECK(resolved.upkeep_cost == 5);
    CHECK_FALSE(resolved.clear_regen_acc);
    CHECK(turn_state.phase == DragonApTurnPhase::Handled);
    CHECK_FALSE(IsDragonFormRevertedThisRound(turn_state, 3));

    NotifyDragonFormReverted(turn_state, 3);
    CHECK(turn_state.phase == DragonApTurnPhase::FormReverted);
    CHECK(IsDragonFormRevertedThisRound(turn_state, 3));

    const auto regen = ConsumeDragonApRegenHook(turn_state, 3, false, 12);
    CHECK(regen.handled);
    CHECK(regen.clear_regen_acc);
    CHECK(regen.value == 12);
}

} // namespace

} // namespace scaling_integration_test_section
