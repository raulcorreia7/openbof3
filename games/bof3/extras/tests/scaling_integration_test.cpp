#include <bof3/extras/scaling_runtime.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <doctest/doctest.h>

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
