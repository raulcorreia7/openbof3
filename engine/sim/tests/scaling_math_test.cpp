#include <engine/sim/rng_modes.hpp>
#include <engine/sim/scaling_math.hpp>

#include <cmath>
#include <doctest/doctest.h>

namespace {

using namespace sim;

TEST_CASE("scaling_math: 3-stage curve is C1-continuous and monotonic") {
    for (const ScaleCurve curve : {ScaleCurve::Revamped, ScaleCurve::Surge}) {
        const StageCurveSpec spec = StatCurveSpec(200.0, curve);
        constexpr f64 kEps = 1e-4;

        for (const f64 knee : {spec.knee_early, spec.knee_late}) {
            const f64 left = EvalStageCurve(knee - kEps, spec);
            const f64 at = EvalStageCurve(knee, spec);
            const f64 right = EvalStageCurve(knee + kEps, spec);
            const f64 slope_l = (at - left) / kEps;
            const f64 slope_r = (right - at) / kEps;
            CHECK(std::fabs(slope_l - slope_r) < 0.05);
        }

        f64 prev = -1.0;
        for (i32 x = 0; x <= 600; x += 20) {
            const f64 cur = EvalStageCurve(static_cast<f64>(x), spec);
            CHECK(cur >= prev);
            prev = cur;
        }
        CHECK(EvalStageCurve(-5.0, spec) == 0.0);
        CHECK(EvalStageCurve(std::numeric_limits<f64>::quiet_NaN(), spec) == 0.0);
    }
}

TEST_CASE("scaling_math: advantage edge, comeback bonus, and relative level") {
    CHECK(EvalAdvantageEdgePct(0) == 0);
    CHECK(EvalAdvantageEdgePct(100) == 10);
    CHECK(EvalAdvantageEdgePct(-100) == 10);
    CHECK(EvalAdvantageEdgePct(500) == 10);

    CHECK(ApplyAdvantageEdge(100, false, 100) == 100);
    CHECK(ApplyAdvantageEdge(100, true, 100) == 110);

    CHECK(EvalComebackBonusPct(50, 100, true, ScaleCurve::Revamped) == 0);
    CHECK(EvalComebackBonusPct(10, 100, false, ScaleCurve::Revamped) == 0);
    CHECK(EvalComebackBonusPct(10, 100, true, ScaleCurve::Classic) == 0);
    const i32 low_rev = EvalComebackBonusPct(1, 100, true, ScaleCurve::Revamped);
    const i32 low_surge = EvalComebackBonusPct(1, 100, true, ScaleCurve::Surge);
    CHECK(low_rev > 0);
    CHECK(low_surge > low_rev);

    const i64 up_scale = ScaleRelativeLevel(100, 60, 30, 1.0, ScaleCurve::Revamped, 1, 10000);
    const i64 down_scale = ScaleRelativeLevel(100, 15, 30, 1.0, ScaleCurve::Revamped, 1, 10000);
    CHECK(up_scale > 100);
    CHECK(down_scale < 100);
    CHECK(ScaleCombatPercent(120, 200, 20, 50, true, ScaleCurve::Revamped) > 100);
}

TEST_CASE("scaling_math: 2RN true hit and rational mitigation") {
    CHECK(EvalTrueHit2rn(0) == 0);
    CHECK(EvalTrueHit2rn(10) == 2);
    CHECK(EvalTrueHit2rn(50) == 50);
    CHECK(EvalTrueHit2rn(90) == 98);
    CHECK(EvalTrueHit2rn(100) == 100);
    CHECK(EvalTrueHit2rn(-20) == 0);
    CHECK(EvalTrueHit2rn(140) == 100);

    CHECK(EvalRationalMitigation(0.0, 100.0) == 0.0);
    CHECK(EvalRationalMitigation(100.0, 100.0) == doctest::Approx(0.5));
    CHECK(EvalRationalMitigation(300.0, 100.0) == doctest::Approx(0.75));
    CHECK(EvalRationalMitigation(10000.0, 100.0) < 1.0);
}

TEST_CASE("scaling_math: PRD/BLP pity accumulator guarantees hit and resets") {
    PityAccumulator pity{.base_chance = 10, .ceiling = 100, .step = 15, .max_misses = 5u};
    CHECK(pity.Threshold() == 10);
    CHECK_FALSE(pity.RecordRoll(90));
    CHECK(pity.consecutive_misses == 1u);
    CHECK(pity.Threshold() == 25);

    for (u32 i = 0; i < 4u; ++i) {
        CHECK_FALSE(pity.RecordRoll(99));
    }
    CHECK(pity.Threshold() == 100);
    CHECK(pity.RecordRoll(99));
    CHECK(pity.consecutive_misses == 0u);
    CHECK(pity.Threshold() == 10);
}

TEST_CASE("rng_modes: determinism, snapshot restore, and mode curves") {
    constexpr u64 kSeed = 0xC0FFEE123456789BULL;
    for (const RngMode mode : {RngMode::Original, RngMode::Modern, RngMode::Lucky, RngMode::RawModern}) {
        DeterministicRng a(kSeed, mode);
        DeterministicRng b(kSeed, mode);
        for (u32 i = 0; i < 16u; ++i) {
            CHECK(a.NextU32() == b.NextU32());
        }
        const RngSnapshot snap = a.SaveState();
        const u64 expected = a.Range(0u, 9999u);
        const f64 expected_u = a.NextUnit();
        a.RestoreState(snap);
        CHECK(a.Range(0u, 9999u) == expected);
        CHECK(a.NextUnit() == expected_u);
    }

    constexpr u32 kTrials = 4000u;
    DeterministicRng raw(42u, RngMode::RawModern);
    DeterministicRng modern(42u, RngMode::Modern);
    DeterministicRng lucky(42u, RngMode::Lucky);
    u32 raw_hits = 0u;
    u32 mod_hits = 0u;
    u32 lucky_hits = 0u;
    for (u32 i = 0; i < kTrials; ++i) {
        if (raw.RollPercent(85, true)) ++raw_hits;
        if (modern.RollPercent(85, true)) ++mod_hits;
        if (lucky.RollPercent(85, true)) ++lucky_hits;
    }
    CHECK(mod_hits > raw_hits);
    CHECK(lucky_hits >= mod_hits);
}

TEST_CASE("rng_modes: roll_with_pity eventually succeeds deterministically") {
    DeterministicRng rng(99u, RngMode::Modern);
    PityAccumulator pity{.base_chance = 1, .ceiling = 100, .step = 25, .max_misses = 4u};
    bool hit = false;
    for (u32 i = 0; i < 5u; ++i) {
        if (rng.RollWithPity(pity, false)) {
            hit = true;
            break;
        }
    }
    CHECK(hit);
    CHECK(pity.consecutive_misses == 0u);
}

} // namespace
