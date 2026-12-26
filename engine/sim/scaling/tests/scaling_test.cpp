#include <engine/sim/scaling/config.hpp>
#include <engine/sim/scaling/constants.hpp>
#include <engine/sim/scaling/director.hpp>
#include <engine/sim/scaling/formulas.hpp>
#include <engine/sim/scaling/plan.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <doctest/doctest.h>
#include <limits>
#include <string>

namespace {

using namespace sim::scaling;

TEST_CASE("sim::scaling: DT 0..20 boss stat multipliers are monotonic and increase at high tiers") {
    const ScalingConfig cfg = DefaultScalingConfig();
    double prev_hp = 0.0;
    for (int dt = 0; dt <= 20; ++dt) {
        const double hp_mult = cfg.BossDtStatMult(dt, true, EnemyStatKind::Hp, kBossScalingTiered);
        CHECK(hp_mult >= prev_hp);
        CHECK(hp_mult >= 1.0);
        prev_hp = hp_mult;
    }
    CHECK(prev_hp > 1.0);
}

TEST_CASE("sim::scaling: ComposeScaleMultipliers supports uncapped 64-bit stats beyond 32767") {
    constexpr std::int64_t kUncapped = std::numeric_limits<std::int64_t>::max() / 4;
    const std::int64_t big_stat = ComposeScaleMultipliers(50000, 200, 150, kUncapped);
    CHECK(big_stat == 150000);

    const std::int64_t huge_stat = ComposeScaleMultipliers(1'000'000, 250, 200, kUncapped);
    CHECK(huge_stat == 5'000'000);
}

TEST_CASE("sim::scaling: EvalTurnRegen anti-sponge caps boss regen below non-boss regen") {
    const ScalingConfig cfg = DefaultScalingConfig();
    const TurnRegenRequest normal_req{
        .raw_stat = 100,
        .battle_regen_percent = 50,
        .is_party = false,
        .is_hp = true,
        .healing = true,
        .is_boss = false,
        .curve = ScaleCurve::Dynamic,
        .world_tier = 10,
        .config = &cfg,
    };
    TurnRegenRequest boss_req = normal_req;
    boss_req.is_boss = true;

    const std::uint64_t normal_bp = EvalTurnRegenRateBp(normal_req);
    const std::uint64_t boss_bp = EvalTurnRegenRateBp(boss_req);
    CHECK(normal_bp > 0u);
    CHECK(boss_bp <= normal_bp);

    const std::int64_t boss_regen = EvalTurnRegenPerRound(10000, boss_req);
    CHECK(boss_regen >= 0);
    CHECK(boss_regen <= 10000);
}

TEST_CASE("sim::scaling: declarative FieldSpec TOML codec round-trip, validation, and apply") {
    const ScalingConfig base = DefaultScalingConfig();
    const std::string dumped = SerializeScalingConfigTOML(base);
    REQUIRE(!dumped.empty());

    ParsedScalingBundle parsed{};
    std::string err{};
    if (!ParseScalingConfigTOML(dumped, base, parsed, &err)) {
        FAIL(err);
    }
    CHECK(parsed.config == base);
    ApplyParsedScalingBundle(parsed, true);

    ParsedScalingBundle bad{};
    std::string bad_err{};
    CHECK_FALSE(ParseScalingConfigTOML("[dragon_tier]\nnot_a_real_key = 42\n", base, bad, &bad_err));
    CHECK(!bad_err.empty());
}

} // namespace
