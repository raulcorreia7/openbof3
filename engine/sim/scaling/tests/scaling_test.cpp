#include <engine/sim/scaling/config.hpp>
#include <engine/sim/scaling/constants.hpp>
#include <engine/sim/scaling/director.hpp>
#include <engine/sim/scaling/formulas.hpp>
#include <engine/sim/scaling/plan.hpp>
#include <engine/sim/scaling/toml_codec.hpp>

#include <array>
#include <atomic>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace sim::scaling;

TEST_CASE("sim::scaling: DT multipliers, 64-bit compose, anti-sponge regen, and TOML codec") {
    const ScalingConfig cfg = DefaultScalingConfig();
    core::f64 prev_hp = 0.0;
    for (int dt = 0; dt <= 20; ++dt) {
        const core::f64 m = cfg.BossDtStatMult(dt, true, EnemyStatKind::Hp, kBossScalingTiered);
        CHECK((m >= prev_hp && m >= 1.0));
        prev_hp = m;
    }
    CHECK(prev_hp > 1.0);

    constexpr core::i64 kUncapped = std::numeric_limits<core::i64>::max() / 4;
    CHECK(ComposeScaleMultipliers(50000, 200, 150, kUncapped) == 150000);
    CHECK(ComposeScaleMultipliers(1'000'000, 250, 200, kUncapped) == 5'000'000);

    TurnRegenRequest req{.raw_stat = 100,
                         .battle_regen_percent = 50,
                         .is_party = false,
                         .is_hp = true,
                         .healing = true,
                         .is_boss = false,
                         .curve = ScaleCurve::Dynamic,
                         .world_tier = 10,
                         .config = &cfg};
    const core::u64 normal_bp = EvalTurnRegenRateBp(req);
    req.is_boss = true;
    const core::u64 boss_bp = EvalTurnRegenRateBp(req);
    const core::i64 boss_regen = EvalTurnRegenPerRound(10000, req);
    CHECK((normal_bp > 0u && boss_bp <= normal_bp && boss_regen >= 0 && boss_regen <= 10000));

    const std::string dumped = SerializeScalingConfigTOML(cfg);
    REQUIRE(!dumped.empty());
    ParsedScalingBundle parsed{};
    ParsedScalingBundle bad{};
    std::string err{};
    std::string bad_err{};
    REQUIRE_MESSAGE(ParseScalingConfigTOML(dumped, cfg, parsed, &err), err);
    CHECK(parsed.config == cfg);
    ApplyParsedScalingBundle(parsed, true);
    CHECK_FALSE(ParseScalingConfigTOML("[dragon_tier]\nnot_a_real_key = 42\n", cfg, bad, &bad_err));
    CHECK(!bad_err.empty());
}

TEST_CASE("sim::scaling: crit parity, adaptive pack spawns, and reinforcement determinism") {
    const ScalingConfig cfg = DefaultScalingConfig();
    CHECK((cfg.combat.max_non_guaranteed_crit_pct == 40 && cfg.dragon_tier.enemy_crit_cap == 10));

    for (const ScaleCurve curve :
         {ScaleCurve::Off, ScaleCurve::Balanced, ScaleCurve::Dynamic, ScaleCurve::Challenge, ScaleCurve::Overdrive}) {
        CHECK(cfg.Curve(curve).skill_cap_pct > cfg.Curve(curve).magic_cap_pct);
        PhysicalCritRequest pr{};
        pr.raw_chance = 10;
        pr.atk_agi = 350;
        pr.def_agi = 120;
        pr.crit_agi_scaling = 100;
        pr.is_party = true;
        pr.curve = curve;
        pr.config = &cfg;
        SpellCritRequest sr{};
        sr.base_pct = 10;
        sr.caster_int = 350;
        sr.target_int = 120;
        sr.caster_phys_crit = 10;
        sr.is_party = true;
        sr.curve = curve;
        sr.config = &cfg;
        const core::i32 pc = EvalPhysicalCritChancePct(pr);
        const core::i32 sc = EvalSpellCritChancePct(sr);
        CHECK((pc <= 40 && sc <= 40 && std::abs(pc - sc) <= 3));
    }

    struct CurveExpect {
        ScaleCurve c;
        core::f64 skill, magic;
    };
    for (const auto& e :
         std::array{CurveExpect{ScaleCurve::Balanced, 36.0, 23.0}, CurveExpect{ScaleCurve::Dynamic, 48.0, 30.0},
                    CurveExpect{ScaleCurve::Challenge, 52.0, 32.0}, CurveExpect{ScaleCurve::Overdrive, 78.0, 50.0}}) {
        CHECK((cfg.Curve(e.c).skill_cap_pct == doctest::Approx(e.skill) &&
               cfg.Curve(e.c).magic_cap_pct == doctest::Approx(e.magic)));
    }
    CHECK((cfg.Curve(ScaleCurve::Balanced).spell_crit_dmg_pct == 145 &&
           cfg.Curve(ScaleCurve::Overdrive).spell_crit_dmg_pct == 165));

    CHECK(ComputeEncounterSpawnChances(0, 0, 0, 10, 0, kEnemyPackAdaptive) == kClassicEncounterSpawnChances);
    const auto dt7 = ComputeEncounterSpawnChances(0, 0, 0, 10, 7, kEnemyPackAdaptive);
    const auto dt20 = ComputeEncounterSpawnChances(0, 0, 0, 10, 20, kEnemyPackAdaptive);
    CHECK((dt7[7] < 16u && dt7[3] <= 14u));
    CHECK((dt20[3] == 14u && dt20[4] == 13u && dt20[5] == 11u && dt20[6] == 9u && dt20[7] == 7u));

    CHECK((RollDynamicReinforcementCount(0, kEnemyPackAdaptive, 42u) == 0 &&
           RollDynamicReinforcementCount(10, kEnemyPackOff, 42u) == 0 &&
           RollDynamicReinforcementCount(12, kEnemyPackAdaptive, 0x12345678ULL) ==
               RollDynamicReinforcementCount(12, kEnemyPackAdaptive, 0x12345678ULL)));
    int max_low = 0;
    int sum_low = 0;
    int sum_high = 0;
    for (core::u64 s = 1u; s <= 1000u; ++s) {
        const int lo = RollDynamicReinforcementCount(2, kEnemyPackAdaptive, s);
        const int hi = RollDynamicReinforcementCount(18, kEnemyPackAdaptive, s);
        CHECK((lo >= 0 && lo <= 2 && hi >= 0 && hi <= 3));
        max_low = std::max(max_low, lo);
        sum_low += lo;
        sum_high += hi;
    }
    CHECK((max_low == 2 && sum_high > sum_low));
}

TEST_CASE("sim::scaling: DragonApTurnState and DragonTrialDirector transitions") {
    DragonApTurnState ap{};
    CHECK_FALSE(ap.HasResolvedRound(1));
    const auto r1 = ap.ResolveUpkeep(1, 15, 10, 12);
    CHECK((ap.HasResolvedRound(1) && ap.phase == DragonApTurnPhase::Handled && r1.upkeep_cost == 15 &&
           !r1.clear_regen_acc));
    const auto dup = ap.ResolveUpkeep(1, 0, 10, 99);
    CHECK((dup.upkeep_cost == 15 && !dup.clear_regen_acc));
    const auto rev = ap.ResolveUpkeep(2, 5, 10, 0);
    CHECK((ap.phase == DragonApTurnPhase::Reverted && rev.upkeep_cost == 10 && rev.clear_regen_acc));

    ap.OnReverted(3);
    const auto regen = ap.ConsumeRegenHook(3, false, 25);
    CHECK((ap.phase == DragonApTurnPhase::FormReverted && !ap.HasResolvedRound(3) && regen.handled &&
           regen.clear_regen_acc && regen.value == 25));

    const auto neg = ap.ResolveUpkeep(4, -5, 10, 4);
    CHECK((ap.phase == DragonApTurnPhase::Reverted && neg.upkeep_cost == 10 && neg.clear_regen_acc));
    const auto huge = ap.ResolveUpkeep(5, 100000, 40000, 10000);
    CHECK((ap.phase == DragonApTurnPhase::Handled && huge.upkeep_cost == 50000 && !huge.clear_regen_acc));

    const ScalingConfig cfg = DefaultScalingConfig();
    DragonTrialDirectorState st{};
    st.baseline_tier = st.active_tier = 4;
    DirectorBattleSample boss{.turns = 4, .avg_party_hp_pct = 85, .is_boss = true};
    StepDragonTrialDirector(st, kDirectorStandard, boss, &cfg);
    CHECK((st.active_tier == 5 && st.phase == DirectorPhase::Escalating &&
           st.cooldown_battles == kDirectorCooldownBattles));

    DirectorBattleSample wipe{.party_wiped = true};
    StepDragonTrialDirector(st, kDirectorStandard, wipe, &cfg);
    CHECK((st.active_tier == 4 && st.phase == DirectorPhase::Relief && st.dungeon_chain == 0));

    st.active_tier = 6;
    st.dungeon_chain = 4;
    st.tension = 30;
    OnDirectorPartyRest(st, kDirectorStandard, &cfg);
    CHECK((st.active_tier == 5 && st.dungeon_chain == 0 && st.tension == 0 && st.phase == DirectorPhase::Relief));
    OnDirectorChapterChange(st, kDirectorStandard, &cfg);
    CHECK((st.active_tier == 4 && st.phase == DirectorPhase::Calibrating && st.cooldown_battles == 0));
}

TEST_CASE("sim::scaling: concurrent active config and enemy override reads/writes are race-free") {
    struct Cleanup {
        ~Cleanup() {
            ResetActiveScalingConfig();
            ResetEnemyScalingOverrides();
        }
    } cleanup{};

    std::atomic<bool> stop{false};
    std::atomic<core::u64> reads{0u};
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
                const core::i32 cap = ActiveScalingConfig().combat.max_non_guaranteed_crit_pct;
                CHECK((cap == 40 || cap == 45));
                CHECK(ResolveEnemyScalingOverride(t, t, EnemyFamily::Dragon).hp_mult >= 1.0);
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
                reads.fetch_add(1u, std::memory_order_relaxed);
            } while (!stop.load(std::memory_order_acquire));
        });
    }
    writer.join();
    for (auto& r : readers) r.join();
    CHECK(reads.load(std::memory_order_relaxed) > 0u);
}

} // namespace
