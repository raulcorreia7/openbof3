#include <engine/sim/scaling/config.hpp>
#include <engine/sim/scaling/constants.hpp>
#include <engine/sim/scaling/director.hpp>
#include <engine/sim/scaling/formulas.hpp>
#include <engine/sim/scaling/plan.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <atomic>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <thread>
#include <vector>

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
    constexpr core::i64 kUncapped = std::numeric_limits<core::i64>::max() / 4;
    const core::i64 big_stat = ComposeScaleMultipliers(50000, 200, 150, kUncapped);
    CHECK(big_stat == 150000);

    const core::i64 huge_stat = ComposeScaleMultipliers(1'000'000, 250, 200, kUncapped);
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

    const core::u64 normal_bp = EvalTurnRegenRateBp(normal_req);
    const core::u64 boss_bp = EvalTurnRegenRateBp(boss_req);
    CHECK(normal_bp > 0u);
    CHECK(boss_bp <= normal_bp);

    const core::i64 boss_regen = EvalTurnRegenPerRound(10000, boss_req);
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

TEST_CASE("sim::scaling: Physical stays above Magic and INT spell crit catches up within <=3% (<=40% cap)") {
    const ScalingConfig cfg = DefaultScalingConfig();
    CHECK(cfg.combat.max_non_guaranteed_crit_pct == 40);

    for (const ScaleCurve curve :
         {ScaleCurve::Off, ScaleCurve::Balanced, ScaleCurve::Dynamic, ScaleCurve::Challenge, ScaleCurve::Overdrive}) {
        const ScaleCurveProfile& profile = cfg.Curve(curve);
        CHECK(profile.skill_cap_pct > profile.magic_cap_pct);

        PhysicalCritRequest phys_req{};
        phys_req.raw_chance = 10;
        phys_req.atk_agi = 350;
        phys_req.def_agi = 120;
        phys_req.crit_agi_scaling = 100;
        phys_req.is_party = true;
        phys_req.curve = curve;
        phys_req.config = &cfg;

        SpellCritRequest spell_req{};
        spell_req.base_pct = 10;
        spell_req.caster_int = 350;
        spell_req.target_int = 120;
        spell_req.caster_phys_crit = 10;
        spell_req.is_party = true;
        spell_req.curve = curve;
        spell_req.config = &cfg;

        const core::i32 phys_crit = EvalPhysicalCritChancePct(phys_req);
        const core::i32 spell_crit = EvalSpellCritChancePct(spell_req);
        CHECK(phys_crit <= 40);
        CHECK(spell_crit <= 40);
        CHECK(std::abs(phys_crit - spell_crit) <= 3);
    }
}

TEST_CASE(
    "sim::scaling: Adaptive pack spawn chances taper smoothly and RollDynamicReinforcementCount is deterministic") {
    const ScalingConfig cfg = DefaultScalingConfig();
    CHECK(cfg.dragon_tier.enemy_crit_cap == 10);
    CHECK(cfg.Curve(ScaleCurve::Balanced).skill_cap_pct == doctest::Approx(36.0));
    CHECK(cfg.Curve(ScaleCurve::Balanced).magic_cap_pct == doctest::Approx(23.0));
    CHECK(cfg.Curve(ScaleCurve::Dynamic).skill_cap_pct == doctest::Approx(48.0));
    CHECK(cfg.Curve(ScaleCurve::Dynamic).magic_cap_pct == doctest::Approx(30.0));
    CHECK(cfg.Curve(ScaleCurve::Challenge).skill_cap_pct == doctest::Approx(52.0));
    CHECK(cfg.Curve(ScaleCurve::Challenge).magic_cap_pct == doctest::Approx(32.0));
    CHECK(cfg.Curve(ScaleCurve::Overdrive).skill_cap_pct == doctest::Approx(78.0));
    CHECK(cfg.Curve(ScaleCurve::Overdrive).magic_cap_pct == doctest::Approx(50.0));
    CHECK(cfg.Curve(ScaleCurve::Balanced).spell_crit_dmg_pct == 145);
    CHECK(cfg.Curve(ScaleCurve::Overdrive).spell_crit_dmg_pct == 165);

    const auto dt0 = ComputeEncounterSpawnChances(0, 0, 0, 10, 0, kEnemyPackAdaptive);
    CHECK(dt0 == kClassicEncounterSpawnChances);

    const auto dt7 = ComputeEncounterSpawnChances(0, 0, 0, 10, 7, kEnemyPackAdaptive);
    CHECK(dt7[7] < 16u);
    CHECK(dt7[3] <= 14u);

    const auto dt20 = ComputeEncounterSpawnChances(0, 0, 0, 10, 20, kEnemyPackAdaptive);
    CHECK(dt20[3] == 14u);
    CHECK(dt20[4] == 13u);
    CHECK(dt20[5] == 11u);
    CHECK(dt20[6] == 9u);
    CHECK(dt20[7] == 7u);

    // Determinism & bracket constraints.
    CHECK(RollDynamicReinforcementCount(0, kEnemyPackAdaptive, 42u) == 0);
    CHECK(RollDynamicReinforcementCount(10, kEnemyPackOff, 42u) == 0);
    const int r1 = RollDynamicReinforcementCount(12, kEnemyPackAdaptive, 0x12345678ULL);
    const int r2 = RollDynamicReinforcementCount(12, kEnemyPackAdaptive, 0x12345678ULL);
    CHECK(r1 == r2);

    int max_dt1_4 = 0;
    int sum_dt1_4 = 0;
    int sum_dt15_20 = 0;
    for (core::u64 seed = 1u; seed <= 1000u; ++seed) {
        const int c_low = RollDynamicReinforcementCount(2, kEnemyPackAdaptive, seed);
        const int c_high = RollDynamicReinforcementCount(18, kEnemyPackAdaptive, seed);
        CHECK(c_low >= 0);
        CHECK(c_low <= 2);
        CHECK(c_high >= 0);
        CHECK(c_high <= 3);
        max_dt1_4 = std::max(max_dt1_4, c_low);
        sum_dt1_4 += c_low;
        sum_dt15_20 += c_high;
    }
    CHECK(max_dt1_4 == 2);
    CHECK(sum_dt15_20 > sum_dt1_4);
}

TEST_CASE("sim::scaling: DragonApTurnState round idempotency and non-early revert") {
    DragonApTurnState ap_state{};
    CHECK_FALSE(ap_state.HasResolvedRound(1));

    // Positive ap_delta clamps to post_ap without reverting early when cur_ap >= base_upkeep.
    const DragonApResolution res1 = ap_state.ResolveUpkeep(1, 15, 10, 12);
    CHECK(ap_state.HasResolvedRound(1));
    CHECK(ap_state.phase == DragonApTurnPhase::Handled);
    CHECK(res1.upkeep_cost == 15);
    CHECK_FALSE(res1.clear_regen_acc);

    // Second call for the same round is idempotent.
    const DragonApResolution dup = ap_state.ResolveUpkeep(1, 0, 10, 99);
    CHECK(dup.upkeep_cost == 15);
    CHECK_FALSE(dup.clear_regen_acc);

    // Next round with cur_ap < base_upkeep reverts cleanly.
    const DragonApResolution rev = ap_state.ResolveUpkeep(2, 5, 10, 0);
    CHECK(ap_state.phase == DragonApTurnPhase::Reverted);
    CHECK(rev.upkeep_cost == 10);
    CHECK(rev.clear_regen_acc);

    // Explicit form reversion marks FormReverted (unresolved for re-transform, suppresses stale regen).
    ap_state.OnReverted(3);
    CHECK(ap_state.phase == DragonApTurnPhase::FormReverted);
    CHECK_FALSE(ap_state.HasResolvedRound(3));
    const DragonApRegenConsumeResult regen = ap_state.ConsumeRegenHook(3, false, 25);
    CHECK(regen.handled);
    CHECK(regen.clear_regen_acc);
    CHECK(regen.value == 25);

    // Negative cur_ap triggers revert safely without underflow.
    const DragonApResolution neg = ap_state.ResolveUpkeep(4, -5, 10, 4);
    CHECK(ap_state.phase == DragonApTurnPhase::Reverted);
    CHECK(neg.upkeep_cost == 10);
    CHECK(neg.clear_regen_acc);

    // Uncapped 64-bit AP values (> 32767) are preserved without 16-bit clamping.
    const DragonApResolution huge = ap_state.ResolveUpkeep(5, 100000, 40000, 10000);
    CHECK(ap_state.phase == DragonApTurnPhase::Handled);
    CHECK(huge.upkeep_cost == 50000);
    CHECK_FALSE(huge.clear_regen_acc);
}

TEST_CASE("sim::scaling: JRPG-adapted Dragon Trial Director wipe bypass, chain, rest, and chapter") {
    const ScalingConfig cfg = DefaultScalingConfig();
    DragonTrialDirectorState state{};
    state.baseline_tier = 4;
    state.active_tier = 4;

    // Clean boss win adds boss_clean_delta (Standard: 45) and escalates at >= 60.
    DirectorBattleSample clean_boss{};
    clean_boss.turns = 4;
    clean_boss.avg_party_hp_pct = 85;
    clean_boss.is_boss = true;
    StepDragonTrialDirector(state, kDirectorStandard, clean_boss, &cfg);
    CHECK(state.active_tier == 5);
    CHECK(state.phase == DirectorPhase::Escalating);
    CHECK(state.cooldown_battles == kDirectorCooldownBattles);

    // Party wipe bypasses active cooldown immediately and resets dungeon_chain.
    DirectorBattleSample wipe{};
    wipe.party_wiped = true;
    StepDragonTrialDirector(state, kDirectorStandard, wipe, &cfg);
    CHECK(state.active_tier == 4);
    CHECK(state.phase == DirectorPhase::Relief);
    CHECK(state.dungeon_chain == 0);

    // Resting relaxes active_tier toward baseline and resets chain/tension.
    state.active_tier = 6;
    state.dungeon_chain = 4;
    state.tension = 30;
    OnDirectorPartyRest(state, kDirectorStandard, &cfg);
    CHECK(state.active_tier == 5);
    CHECK(state.dungeon_chain == 0);
    CHECK(state.tension == 0);
    CHECK(state.phase == DirectorPhase::Relief);

    // Chapter change moves one step toward baseline and resets counters.
    OnDirectorChapterChange(state, kDirectorStandard, &cfg);
    CHECK(state.active_tier == 4);
    CHECK(state.phase == DirectorPhase::Calibrating);
    CHECK(state.cooldown_battles == 0);
}

TEST_CASE("sim::scaling: concurrent active config and enemy override reads/writes are race-free") {
    struct CleanupGuard {
        ~CleanupGuard() {
            ResetActiveScalingConfig();
            ResetEnemyScalingOverrides();
        }
    } cleanup{};

    std::atomic<bool> stop{false};
    std::atomic<core::u64> reads_completed{0u};

    std::thread writer([&] {
        for (int i = 0; i < 400; ++i) {
            ScalingConfig cfg = DefaultScalingConfig();
            cfg.combat.max_non_guaranteed_crit_pct = (i % 2 == 0) ? 40 : 45;
            SetActiveScalingConfig(cfg);

            EnemyScalingOverride ovr{};
            ovr.hp_mult = (i % 2 == 0) ? 1.25 : 1.5;
            ovr.power_mult = 1.1;
            SetGlobalEnemyScalingOverride(ovr);
            SetEnemyTypeScalingOverride(static_cast<core::u8>(i % 8), ovr);
            SetEncounterScalingOverride(i % 16, ovr);
            SetFamilyScalingOverride(EnemyFamily::Dragon, ovr);
            if (i % 10 == 0) {
                ResetEnemyScalingOverrides();
                ResetActiveScalingConfig();
            }
        }
        stop.store(true, std::memory_order_release);
    });

    std::vector<std::thread> readers;
    readers.reserve(4u);
    for (int t = 0; t < 4; ++t) {
        readers.emplace_back([&, t] {
            do {
                const ScalingConfig& active = ActiveScalingConfig();
                const core::i32 cap = active.combat.max_non_guaranteed_crit_pct;
                CHECK((cap == 40 || cap == 45));

                const EnemyScalingOverride resolved = ResolveEnemyScalingOverride(t, t, EnemyFamily::Dragon);
                CHECK(resolved.hp_mult >= 1.0);

                EnemyStatScaleRequest req{};
                req.value = 200;
                req.kind = EnemyStatKind::Hp;
                req.base_level = 10;
                req.effective_level = 20;
                req.curve = ScaleCurve::Dynamic;
                req.enemy_type = t;
                req.encounter_id = t;
                req.family = EnemyFamily::Dragon;
                CHECK(ScaleEnemyStat(req) >= 200);
                reads_completed.fetch_add(1u, std::memory_order_relaxed);
            } while (!stop.load(std::memory_order_acquire));
        });
    }

    writer.join();
    for (auto& r : readers) r.join();
    CHECK(reads_completed.load(std::memory_order_relaxed) > 0u);
}

} // namespace
