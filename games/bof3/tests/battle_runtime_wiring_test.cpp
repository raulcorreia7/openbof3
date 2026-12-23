#include <bof3/systems/battle.hpp>
#include <bof3/systems/battle_turn_regen.hpp>
#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/stats.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/world.hpp>

#include "battle_controller.hpp"
#include "battle_damage_fx.hpp"

#include <array>
#include <doctest/doctest.h>
#include <memory>
#include <vector>

namespace {

using namespace bof3;

constexpr i64 kHeroHighHp = 200;
constexpr i64 kHeroHighAp = 100;
constexpr i64 kHeroLowHp = 100;
constexpr i64 kHeroLowAp = 50;
constexpr i64 kHeroPower = 18;
constexpr i64 kHeroDefense = 10;
constexpr i64 kHeroAgility = 12;
constexpr i64 kHeroInt = 20;
constexpr i64 kHighStatPastSoftCap = 300;
constexpr i64 kPartHp = 12;
constexpr i64 kBossHp = 120;
constexpr u32 kBossEncounterId = 9001u;
constexpr u32 kLargeOrcCount = 3u;
constexpr u8 kLargeOrcReach = 2u;
constexpr u32 kScrollDirCount = 4u;
constexpr i32 kFullCritPct = 100;
constexpr i32 kMidCritPct = 50;
constexpr u64 kFixedTestSeed = 0x123456789ABCDEF0ULL;
constexpr u32 kMaxFxTicks = 120u;
constexpr u32 kMaxExamineTries = 12u;
constexpr u32 kGuaranteedCritRounds = 16u;
constexpr u16 kPopupTestX = 160u;
constexpr u16 kPopupTestY = 100u;
constexpr i64 kPopupDamageAmt = 42;
constexpr i64 kPopupHealAmt = 25;
constexpr i64 kPopupCritAmt = 63;

struct RegenEventLog {
    std::vector<systems::TurnRegenEvent> events{};
    void OnEvent(const systems::TurnRegenEvent& ev) { events.push_back(ev); }
};

struct WiringRig {
    sim::SimWorld world{};
    RuntimeSessionState session{};
    RuntimeFeatureFlags features{};
    FadeState fade{};
    BattleController ctrl{};
    entt::entity hero = entt::null;

    explicit WiringRig(bool modern_rules = true) {
        features.use_modern_battle_rules = modern_rules;
        features.enable_ai_director = true;
        features.enable_enemy_scaling = false;
        features.enable_post_battle_recovery = false;
        auto& reg = world.Registry();
        systems::RegisterStatReactors(reg);
        hero = reg.create();
        systems::BaseAttributes base{};
        base.level = 1;
        base.max_hp = kHeroHighHp;
        base.max_ap = kHeroHighAp;
        base.power = kHeroPower;
        base.defense = kHeroDefense;
        base.agility = kHeroAgility;
        base.intelligence = kHeroInt;
        reg.emplace<systems::BaseAttributes>(hero, base);
        reg.emplace<systems::Vitals>(hero, systems::Vitals{kHeroLowHp, kHeroLowAp, 0.0, systems::kDefaultAtbThreshold});
        reg.emplace<systems::IsAlly>(hero);
        (void)systems::ResolveDirtyStats(reg);
    }

    [[nodiscard]] BattleContextArgs Args() noexcept { return BattleContextArgs{world, session, features, fade}; }

    void StartEncounter(const BattleRequest& req) {
        BattleContextArgs args = Args();
        ctrl.BeginTransition(req, fade);
        ctrl.EnterBattle(args);
    }
};

} // namespace

TEST_CASE("Battle turn HP/AP regen uses 2.25% AP base bp, soft cap, party edge, and emits TurnRegenEvent") {
    CHECK(systems::kTurnRegenBaseBp == 200u);
    CHECK(systems::kTurnRegenApBaseBp == 225u);

    // Zero stat, neutral 100% setting: enemy gets exact base bp, party gets +10% edge.
    CHECK(systems::ComputeTurnRegenRateBp(true, 0, false, 100) == 200u);
    CHECK(systems::ComputeTurnRegenRateBp(false, 0, false, 100) == 225u);
    CHECK(systems::ComputeTurnRegenRateBp(true, 0, true, 100) == 220u);
    CHECK(systems::ComputeTurnRegenRateBp(false, 0, true, 100) == 248u);
    CHECK(systems::ComputeTurnRegenRateBp(true, 0, true, 100, true) == 242u);
    CHECK(systems::ComputeTurnRegenRateBp(true, 0, true, -100, true) == 162u);

    // DEF/INT past soft cap (200) uses 50% post-cap efficiency: 300 -> 250 effective -> +125 bp.
    const u64 capped_ap_bp = systems::ComputeTurnRegenRateBp(false, kHighStatPastSoftCap, false, 100);
    CHECK(capped_ap_bp == 225u + 125u);

    WiringRig rig;
    auto& reg = rig.world.Registry();
    RegenEventLog log{};
    auto conn = rig.world.EventsBus().Connect<systems::TurnRegenEvent, &RegenEventLog::OnEvent>(log);

    auto& bctx = reg.ctx().emplace<systems::BattleContext>();
    bctx.event_bus = &rig.world.EventsBus();
    bctx.turn_regen = {.enabled = false, .percent = 100};

    // Opt-in gate: disabled emits nothing and leaves vitals untouched.
    reg.patch<systems::Vitals>(rig.hero, [](systems::Vitals& v) { v.atb = systems::kDefaultAtbThreshold; });
    CHECK(systems::AdvanceTurnQueue(reg) == rig.hero);
    rig.world.EventsBus().Flush();
    CHECK(log.events.empty());
    CHECK(reg.get<systems::Vitals>(rig.hero).hp == kHeroLowHp);
    CHECK(reg.get<systems::Vitals>(rig.hero).ap == kHeroLowAp);

    // Enabled: regen applies and emits TurnRegenEvent.
    bctx.turn_regen = {.enabled = true, .percent = 100};
    reg.patch<systems::Vitals>(rig.hero, [](systems::Vitals& v) { v.atb = systems::kDefaultAtbThreshold; });
    CHECK(systems::AdvanceTurnQueue(reg) == rig.hero);
    rig.world.EventsBus().Flush();
    REQUIRE(log.events.size() == 1u);
    CHECK(log.events[0].actor == rig.hero);
    CHECK(log.events[0].hp_delta > 0);
    CHECK(log.events[0].ap_delta > 0);
    CHECK(reg.get<systems::Vitals>(rig.hero).hp == kHeroLowHp + log.events[0].hp_delta);
    CHECK(reg.get<systems::Vitals>(rig.hero).ap == kHeroLowAp + log.events[0].ap_delta);

    // Drain sign flip clears accumulator and respects floors (HP >= 1, AP >= 0).
    reg.patch<systems::Vitals>(rig.hero, [](systems::Vitals& v) {
        v.hp = 1;
        v.ap = 0;
        v.atb = systems::kDefaultAtbThreshold;
    });
    bctx.turn_regen = {.enabled = true, .percent = -200};
    CHECK(systems::AdvanceTurnQueue(reg) == rig.hero);
    CHECK(reg.get<systems::Vitals>(rig.hero).hp == 1);
    CHECK(reg.get<systems::Vitals>(rig.hero).ap == 0);
    CHECK(reg.get<systems::TurnRegenAccumulator>(rig.hero).last_sign == i8{-1});
}

TEST_CASE("BattleAiDirector acquires and releases tickets cleanly on enemy and boss turns") {
    for (const bool is_boss : {false, true}) {
        WiringRig rig;
        rig.StartEncounter({.encounter_id = is_boss ? kBossEncounterId : 11u,
                            .boss_ai_id = is_boss ? 1u : 0u,
                            .enemy_count = 1u,
                            .enemy_level = 1,
                            .transition_ticks = 0u,
                            .is_boss = is_boss});
        auto& reg = rig.world.Registry();
        // Force enemy to win the next ATB turn immediately.
        for (const auto [e, v] : reg.view<const systems::IsEnemy, systems::Vitals>().each()) {
            v.atb = systems::kDefaultAtbThreshold * 4.0;
            v.hp = kBossHp;
            (void)e;
        }
        reg.patch<systems::Vitals>(rig.hero, [](systems::Vitals& v) { v.atb = 0.0; });

        BattleContextArgs args = rig.Args();
        CHECK(rig.ctrl.ExecuteCommand(args, BattleMenuCommand::Defend) == BattleTickResult::Stay);
        CHECK(rig.ctrl.TicketsAcquired() == 1u);
        CHECK(rig.ctrl.TicketsReleased() == 1u);
        CHECK_FALSE(rig.ctrl.HasActiveEnemyTicket());

        REQUIRE(rig.ctrl.AiDirector() != nullptr);
        sim::TicketSnapshot snap{};
        rig.ctrl.AiDirector()->CaptureSnapshot(snap);
        CHECK(snap.active_lease_count == 0u);

        bool saw_awarded = false;
        bool saw_released = false;
        for (u16 i = 0u; i < snap.trace_count; ++i) {
            if (snap.recent_events[i].kind == sim::TicketEventKind::Awarded) saw_awarded = true;
            if (snap.recent_events[i].kind == sim::TicketEventKind::Released) saw_released = true;
        }
        CHECK(saw_awarded);
        CHECK(saw_released);
    }
}

TEST_CASE("IsBossCoreBlocked protects boss core until blocking part is defeated") {
    WiringRig rig;
    rig.StartEncounter({.encounter_id = kBossEncounterId,
                        .boss_ai_id = 1u,
                        .enemy_count = 1u,
                        .enemy_level = 1,
                        .transition_ticks = 0u,
                        .is_boss = true});
    auto& reg = rig.world.Registry();
    entt::entity boss = entt::null;
    for (const auto [e, v] : reg.view<const systems::IsEnemy, systems::Vitals>().each()) {
        boss = e;
        v.hp = kBossHp;
    }
    REQUIRE(boss != entt::null);

    const entt::entity shield = reg.create();
    systems::BaseAttributes shield_base{};
    shield_base.max_hp = kPartHp;
    shield_base.defense = 1;
    reg.emplace<systems::BaseAttributes>(shield, shield_base);
    reg.emplace<systems::Vitals>(shield, systems::Vitals{kPartHp, 0, 0.0, systems::kDefaultAtbThreshold});
    reg.emplace<systems::IsBossPart>(shield, systems::IsBossPart{.core_boss = boss, .blocks_core = true});
    (void)systems::ResolveDirtyStats(reg);

    REQUIRE(systems::IsBossCoreBlocked(reg, boss));
    BattleContextArgs args = rig.Args();
    (void)rig.ctrl.ExecuteCommand(args, BattleMenuCommand::Attack);
    CHECK(rig.ctrl.LastCoreBlocked());
    CHECK(reg.get<systems::Vitals>(boss).hp == kBossHp);
    CHECK(reg.get<systems::Vitals>(shield).hp < kPartHp);

    // Defeat the blocking part; subsequent attacks hit the core directly.
    reg.patch<systems::Vitals>(shield, [](systems::Vitals& v) { v.hp = 0; });
    CHECK_FALSE(systems::IsBossCoreBlocked(reg, boss));
    (void)rig.ctrl.ExecuteCommand(args, BattleMenuCommand::Attack);
    CHECK_FALSE(rig.ctrl.LastCoreBlocked());
    CHECK(reg.get<systems::Vitals>(boss).hp < kBossHp);
}

TEST_CASE("Spell crit applies 1.5x damage via side-channel stream without perturbing retail RNG") {
    auto run_cast = [](i32 crit_pct, u64 side_seed) {
        WiringRig rig(true);
        rig.StartEncounter({.encounter_id = 77u, .enemy_count = 1u, .enemy_level = 1, .transition_ticks = 0u});
        rig.ctrl.SetSpellCritBasePct(crit_pct);
        rig.ctrl.SetSpellCritSeed(side_seed);
        auto& reg = rig.world.Registry();
        for (const auto [e, v] : reg.view<const systems::IsEnemy, systems::Vitals>().each()) {
            v.hp = kBossHp * 4;
            (void)e;
        }
        auto& bctx = reg.ctx().get<systems::BattleContext>();
        const sim::RngSnapshot before_rng = bctx.rng.SaveState();
        BattleContextArgs args = rig.Args();
        (void)rig.ctrl.ExecuteCommand(args, BattleMenuCommand::Skill);
        const sim::RngSnapshot after_rng = bctx.rng.SaveState();
        return std::tuple{rig.ctrl.LastDamageAmount(), rig.ctrl.LastSpellCrit(), before_rng == after_rng,
                          rig.ctrl.DamageFx().Size()};
    };

    const auto [base_dmg, base_crit, base_pure, base_fx] = run_cast(0, kFixedTestSeed);
    const auto [crit_dmg, crit_hit, crit_pure, crit_fx] = run_cast(kFullCritPct, kFixedTestSeed);
    CHECK(base_pure);
    CHECK(crit_pure);
    CHECK_FALSE(base_crit);
    CHECK(crit_hit);
    CHECK(crit_dmg == systems::ApplySpellCritDamage(base_dmg));
    CHECK(base_fx >= 1u);
    CHECK(crit_fx >= 1u);

    // Side-channel stream determinism across identical seeds.
    auto collect_crits = [](u64 seed) {
        WiringRig rig(true);
        rig.StartEncounter({.encounter_id = 78u, .enemy_count = 1u, .enemy_level = 1, .transition_ticks = 0u});
        rig.ctrl.SetSpellCritBasePct(kMidCritPct);
        rig.ctrl.SetSpellCritSeed(seed);
        auto& reg = rig.world.Registry();
        for (const auto [e, v] : reg.view<const systems::IsEnemy, systems::Vitals>().each()) {
            v.hp = kBossHp * 10;
            (void)e;
        }
        std::vector<bool> seq{};
        BattleContextArgs args = rig.Args();
        for (u32 i = 0u; i < kGuaranteedCritRounds; ++i) {
            reg.patch<systems::Vitals>(rig.hero, [](systems::Vitals& v) { v.ap = kHeroHighAp; });
            (void)rig.ctrl.ExecuteCommand(args, BattleMenuCommand::Skill);
            seq.push_back(rig.ctrl.LastSpellCrit());
        }
        return seq;
    };
    CHECK(collect_crits(kFixedTestSeed) == collect_crits(kFixedTestSeed));
}

TEST_CASE("Spell crits emit unified visual and audio feedback cues deduplicated per cast") {
    WiringRig rig(true);
    rig.StartEncounter({.encounter_id = 79u, .enemy_count = 1u, .enemy_level = 1, .transition_ticks = 0u});
    rig.ctrl.SetSpellCritBasePct(kFullCritPct);
    rig.ctrl.SetSpellCritSeed(kFixedTestSeed);

    u32 crit_audio_cues = 0u;
    const auto sub = rig.world.EventsBus().Subscribe<AudioCueEvent>([&](const AudioCueEvent& ev) {
        if (ev.kind == AudioCueKind::CritHit) ++crit_audio_cues;
    });
    (void)sub;
    auto& reg = rig.world.Registry();
    for (const auto [e, v] : reg.view<const systems::IsEnemy, systems::Vitals>().each()) {
        v.hp = kBossHp;
        (void)e;
    }
    BattleContextArgs args = rig.Args();
    (void)rig.ctrl.ExecuteCommand(args, BattleMenuCommand::Skill);
    rig.world.EventsBus().Flush();
    CHECK(rig.ctrl.LastSpellCrit());
    CHECK(rig.ctrl.CritCueCount() == 1u);
    CHECK(crit_audio_cues == 1u);
    CHECK(rig.ctrl.CritVisual().banner_visible);
    CHECK(rig.ctrl.CritVisual().flash_alpha > 0.0f);
    CHECK(rig.ctrl.CritVisual().camera_punch_px > 0.0f);
    CHECK(rig.ctrl.CritVisual().is_spell_crit);

    // Direct ModernRules ExecuteSpell path also flags SpellCastEvent::is_crit & feedback once.
    auto& bctx = reg.ctx().get<systems::BattleContext>();
    bctx.SetRules(std::make_unique<systems::ModernRules>(sim::ScaleCurve::Revamped, 10, kFullCritPct));
    bool saw_spell_event_crit = false;
    bool saw_dedup = false;
    const auto ssub = rig.world.EventsBus().Subscribe<systems::SpellCastEvent>([&](const systems::SpellCastEvent& ev) {
        saw_spell_event_crit = ev.is_crit;
        saw_dedup = ev.crit_cue_emitted && ev.feedback.shake_intensity > 0.0f;
    });
    (void)ssub;
    entt::entity foe = entt::null;
    for (const auto [e, v] : reg.view<const systems::IsEnemy, systems::Vitals>().each()) {
        foe = e;
        v.hp = kBossHp;
    }
    REQUIRE(foe != entt::null);
    reg.patch<systems::Vitals>(rig.hero, [](systems::Vitals& v) { v.ap = kHeroHighAp; });
    systems::SpellPrototype bolt{};
    bolt.id = core::StrID{"skill.test_bolt"};
    bolt.name = "Bolt";
    bolt.ap_cost = 4;
    bolt.uses_intelligence = true;
    const std::array<entt::entity, 1> targets{foe};
    (void)systems::ExecuteSpell(reg, rig.hero, Span<const entt::entity>(targets), bolt, &rig.world.EventsBus());
    rig.world.EventsBus().Flush();
    CHECK(saw_spell_event_crit);
    CHECK(saw_dedup);
}

TEST_CASE("Dragon form AP upkeep runs once without underflow and before turn AP regen") {
    // Case 1: ap=5, cost=10 reverts cleanly without underflowing or receiving AP regen mid-revert.
    {
        WiringRig rig(true);
        auto& reg = rig.world.Registry();
        auto& bctx = reg.ctx().emplace<systems::BattleContext>();
        bctx.turn_regen = {.enabled = true, .percent = 1000};
        reg.emplace<systems::DragonFormState>(
            rig.hero, systems::DragonFormState{.active = true, .reverting = false, .ap_upkeep_cost = 10});
        reg.patch<systems::Vitals>(rig.hero, [](systems::Vitals& v) {
            v.ap = 5;
            v.atb = systems::kDefaultAtbThreshold * 2.0;
        });
        CHECK(systems::AdvanceTurnQueue(reg) == rig.hero);
        CHECK_FALSE(reg.get<systems::DragonFormState>(rig.hero).active);
        CHECK(reg.get<systems::Vitals>(rig.hero).ap == 5);
    }
    // Case 2: ap=12, cost=10 subtracts ONCE to 2 (zero double-subtraction underflow).
    {
        WiringRig rig(true);
        auto& reg = rig.world.Registry();
        auto& bctx = reg.ctx().emplace<systems::BattleContext>();
        bctx.turn_regen = {.enabled = false, .percent = 0};
        reg.emplace<systems::DragonFormState>(
            rig.hero, systems::DragonFormState{.active = true, .reverting = false, .ap_upkeep_cost = 10});
        reg.patch<systems::Vitals>(rig.hero, [](systems::Vitals& v) {
            v.ap = 12;
            v.atb = systems::kDefaultAtbThreshold * 2.0;
        });
        CHECK(systems::AdvanceTurnQueue(reg) == rig.hero);
        CHECK(reg.get<systems::DragonFormState>(rig.hero).active);
        CHECK(reg.get<systems::Vitals>(rig.hero).ap == 2);
    }
}

TEST_CASE("Examine command learn pity increments on misses and resets on learn") {
    WiringRig rig(true);
    rig.StartEncounter({.encounter_id = 33u, .enemy_count = 1u, .enemy_level = 1, .transition_ticks = 0u});
    auto& reg = rig.world.Registry();
    for (const auto [e, v] : reg.view<const systems::IsEnemy, systems::Vitals>().each()) {
        v.hp = kBossHp * 4;
        (void)e;
    }
    BattleContextArgs args = rig.Args();
    bool ever_learned = false;
    bool saw_reset = false;
    for (u32 i = 0u; i < kMaxExamineTries; ++i) {
        (void)rig.ctrl.ExecuteCommand(args, BattleMenuCommand::Examine);
        const auto& bctx = reg.ctx().get<systems::BattleContext>();
        CHECK(rig.ctrl.ExamineAttempts() == bctx.learn_pity.consecutive_misses);
        if (rig.ctrl.LastExamineLearned()) {
            ever_learned = true;
            CHECK(rig.ctrl.ExamineAttempts() == 0u);
            saw_reset = true;
            break;
        }
    }
    CHECK(ever_learned);
    CHECK(saw_reset);
}

TEST_CASE("BattleDamageFxQueue advances domain motion, switches draw plans, and expires cleanly") {
    BattleDamageFxQueue fx{};
    fx.Spawn(
        {.screen_x = kPopupTestX, .screen_y = kPopupTestY, .amount = kPopupDamageAmt, .kind = DamagePopupKind::Damage});
    fx.Spawn(
        {.screen_x = kPopupTestX, .screen_y = kPopupTestY, .amount = kPopupHealAmt, .kind = DamagePopupKind::Heal});
    fx.Spawn(
        {.screen_x = kPopupTestX, .screen_y = kPopupTestY, .amount = kPopupCritAmt, .kind = DamagePopupKind::Crit});
    fx.Spawn({.screen_x = kPopupTestX, .screen_y = kPopupTestY, .amount = 0, .kind = DamagePopupKind::Miss});
    REQUIRE(fx.Size() == 4u);

    CHECK(fx.BuildDrawPlan(fx.Entries()[0]).kind == DamageNumbers::DrawKind::RollingDigits);
    CHECK(fx.BuildDrawPlan(fx.Entries()[3]).kind == DamageNumbers::DrawKind::Label);

    const i16 initial_y = fx.Entries()[0].ScreenY();
    bool saw_moved = false;
    bool saw_number_mode = false;
    for (u32 i = 0u; i < kMaxFxTicks && !fx.Empty(); ++i) {
        fx.Advance(kDamageFxStepIntervalSec);
        if (!fx.Empty()) {
            if (fx.Entries()[0].ScreenY() != initial_y) saw_moved = true;
            if (fx.BuildDrawPlan(fx.Entries()[0]).kind == DamageNumbers::DrawKind::Number) saw_number_mode = true;
        }
    }
    CHECK(saw_moved);
    CHECK(saw_number_mode);
    CHECK(fx.Empty());

    // RenderBattle emits labels for active damage/crit popups.
    WiringRig rig;
    rig.StartEncounter({.encounter_id = 44u, .enemy_count = 1u, .enemy_level = 1, .transition_ticks = 0u});
    rig.ctrl.MutableDamageFx().Spawn(
        {.screen_x = kPopupTestX, .screen_y = kPopupTestY, .amount = kPopupCritAmt, .kind = DamagePopupKind::Crit});
    sim::RenderFrameOutput frame{};
    rig.ctrl.RenderBattle(frame, {}, 4.0f / 3.0f, rig.world.Registry(), rig.session);
    bool found_crit_label = false;
    for (const auto& label : frame.labels) {
        if (label.text == "63!") found_crit_label = true;
    }
    CHECK(found_crit_label);
}

TEST_CASE("Three large Orcs (reach=2) spawn without overlap across all scroll directions and never force-spawn") {
    std::array<std::pair<i32, i32>, kScrollDirCount> first_orc_pos{};
    for (u32 dir = 0u; dir < kScrollDirCount; ++dir) {
        WiringRig rig;
        rig.ctrl.SetPlacementConfig({.origin_half_x = 0,
                                     .origin_half_y = 0,
                                     .scroll_dir = static_cast<u8>(dir),
                                     .default_reach = kLargeOrcReach});
        rig.StartEncounter(
            {.encounter_id = 50u + dir, .enemy_count = kLargeOrcCount, .enemy_level = 1, .transition_ticks = 0u});
        CHECK(rig.ctrl.SkippedSpawnCount() == 0u);

        std::vector<EnemySpawnPlacement> placements{};
        for (const auto [e, p] : rig.world.Registry().view<const EnemySpawnPlacement>().each()) {
            (void)e;
            CHECK(p.reach == kLargeOrcReach);
            placements.push_back(p);
        }
        REQUIRE(placements.size() == kLargeOrcCount);
        first_orc_pos[dir] = {placements[0].half_x, placements[0].half_y};

        for (usize i = 0u; i < placements.size(); ++i) {
            for (usize j = i + 1u; j < placements.size(); ++j) {
                // Verify Pass 1 breathing room (+1 half-tile beyond exact retail) and exact retail clearance.
                CHECK(BattleController::ArePlacementsClear(placements[i], placements[j], 1));
                CHECK(BattleController::ArePlacementsClear(placements[i], placements[j], 0));
            }
        }
    }
    // All four scroll directions rotate into distinct coordinates.
    for (u32 i = 0u; i < kScrollDirCount; ++i) {
        for (u32 j = i + 1u; j < kScrollDirCount; ++j) {
            CHECK(first_orc_pos[i] != first_orc_pos[j]);
        }
    }

    // No force-spawn when the entire 49-offset search window is blocked by huge surrounding reach=2 enemies.
    std::vector<EnemySpawnPlacement> wall{};
    for (i32 gx = -12; gx <= 24; gx += 4) {
        for (i32 gy = -12; gy <= 12; gy += 4) {
            wall.push_back({.half_x = gx, .half_y = gy, .reach = kLargeOrcReach});
        }
    }
    const auto blocked = BattleController::FindEncounterEnemySlot(
        Span<const EnemySpawnPlacement>(wall.data(), wall.size()), 1u, 0u, kLargeOrcReach, 0, 0, 0u);
    CHECK_FALSE(blocked.has_value());
}

TEST_CASE("Reinforcement placement enforces isometric separation, Normal companion fallback, and graceful skip") {
    // Tight isometric depth-axis pair is rejected even when grid clearance (combined == 3) passes.
    const EnemySpawnPlacement front{.half_x = 0, .half_y = 0, .reach = 0u, .height = 56u};
    const EnemySpawnPlacement behind_close{.half_x = 3, .half_y = 2, .reach = 0u, .height = 56u};
    CHECK_FALSE(BattleController::ArePlacementsClear(front, behind_close, -1, 0u));
    const EnemySpawnPlacement flank_clear{.half_x = 4, .half_y = -4, .reach = 0u, .height = 56u};
    CHECK(BattleController::ArePlacementsClear(front, flank_clear, -1, 0u));

    // When >= 2 large enemies are placed on a Normal random encounter with Swarm pack scaling,
    // reinforcements pick smaller is_normal companions and strictly ignore !is_normal candidates.
    WiringRig rig;
    rig.features.enable_enemy_scaling = true;
    rig.session.scaling_config.enabled = true;
    rig.session.scaling_config.enemy_pack_scaling = systems::EnemyPackScaling::Swarm;
    rig.ctrl.SetPlacementConfig({
        .origin_half_x = 0,
        .origin_half_y = 0,
        .scroll_dir = 0u,
        .default_reach = kLargeOrcReach,
        .default_height = 56u,
        .companion_candidates =
            {
                {.enemy_id = 999u, .reach = 0u, .height = 24u, .is_normal = false}, // Must be ignored.
                {.enemy_id = 17u, .reach = 0u, .height = 28u, .is_normal = true},
            },
    });
    rig.StartEncounter({.encounter_id = 0u, .enemy_count = 2u, .enemy_level = 20, .transition_ticks = 0u});

    std::vector<EnemySpawnPlacement> spawned{};
    bool saw_smaller_companion = false;
    bool saw_non_normal = false;
    for (const auto [e, p] : rig.world.Registry().view<const EnemySpawnPlacement>().each()) {
        (void)e;
        CHECK_FALSE(p.used_fallback_pass);
        if (p.enemy_id == 17u && p.reach == 0u) saw_smaller_companion = true;
        if (p.enemy_id == 999u) saw_non_normal = true;
        spawned.push_back(p);
    }
    CHECK(saw_smaller_companion);
    CHECK_FALSE(saw_non_normal);
    for (usize i = 0u; i < spawned.size(); ++i) {
        for (usize j = i + 1u; j < spawned.size(); ++j) {
            CHECK(BattleController::ArePlacementsClear(spawned[i], spawned[j], -1, 0u));
        }
    }

    // Graceful skip when primary and all companions are blocked in the formation search window.
    std::vector<EnemySpawnPlacement> dense_wall{};
    for (i32 gx = -12; gx <= 24; gx += 2) {
        for (i32 gy = -12; gy <= 12; gy += 2) {
            dense_wall.push_back({.half_x = gx, .half_y = gy, .reach = 1u, .height = 48u});
        }
    }
    const auto skipped = BattleController::FindEncounterEnemySlot(
        Span<const EnemySpawnPlacement>(dense_wall.data(), dense_wall.size()), 4u, 3u, 0u, 0, 0, 0u, 28u);
    CHECK_FALSE(skipped.has_value());
}
