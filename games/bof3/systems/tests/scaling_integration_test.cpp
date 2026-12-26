#include <bof3/systems/battle/scaling_runtime.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3::battle;
using namespace sim::scaling;

TEST_CASE("bof3_systems scaling_runtime: parses TOML overrides and rejects malformed keys") {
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

TEST_CASE("bof3_systems scaling_runtime: unlocked i64 enemy HP exceeds 32767 while vanilla_caps clamps") {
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

TEST_CASE("bof3_systems scaling_runtime: EvaluateScaledTurnRegen applies boss anti-sponge cap") {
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

TEST_CASE("bof3_systems scaling_runtime: AoeCritPresentationLatch fires once per multi-target crit action") {
    AoeCritPresentationLatch latch{};
    CHECK_FALSE(latch.Consume(false));
    CHECK(latch.Consume(true));
    CHECK_FALSE(latch.Consume(true));
    CHECK_FALSE(latch.Consume(true));

    latch.Reset();
    CHECK(latch.Consume(true));
    CHECK_FALSE(latch.Consume(true));
}

} // namespace
