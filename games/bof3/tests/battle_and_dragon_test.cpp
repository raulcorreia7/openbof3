#include "../src/battle/battle_scene.hpp"
#include "../src/boss/boss_ai.hpp"
#include "../src/character/character_growth.hpp"
#include "../src/character/masters.hpp"
#include "../src/dragon/dragon_system.hpp"
#include "../src/magic/spell_timeline.hpp"

#include <bof3/battle_damage.hpp>
#include <doctest/doctest.h>

#include <array>
#include <string>
#include <vector>

namespace bof3 {
namespace {

sim::PrototypeDb MakeSyntheticGrowthCatalog() {
    sim::PrototypeDb db;
    i64 exp = 0;
    for (i64 lvl = 1; lvl <= 99; ++lvl) {
        const i64 step = 100 * lvl;
        exp += step;
        sim::PrototypeRecord rec;
        rec.category = "growth";
        rec.id = "ryu_" + std::to_string(lvl);
        rec.numbers["exp"] = static_cast<f64>(exp);
        rec.numbers["step"] = static_cast<f64>(step);
        rec.numbers["hp"] = 18.0;
        rec.numbers["ap"] = 12.0;
        rec.numbers["pwr"] = 12.0;
        rec.numbers["def"] = 12.0;
        rec.numbers["agl"] = 11.0;
        rec.numbers["intel"] = 11.0;
        if (lvl == 5) rec.numbers["skill_0"] = 91.0;
        db.Upsert(std::move(rec));
    }
    sim::PrototypeRecord bunyan;
    bunyan.category = "master";
    bunyan.id = "bunyan";
    bunyan.strings["name"] = "Bunyan";
    bunyan.numbers["hp_mod"] = 2.0;
    bunyan.numbers["ap_mod"] = -2.0;
    bunyan.numbers["pwr_mod"] = 2.0;
    bunyan.numbers["def_mod"] = 1.0;
    bunyan.numbers["agl_mod"] = 0.0;
    bunyan.numbers["intel_mod"] = -3.0;
    db.Upsert(std::move(bunyan));

    sim::PrototypeRecord flame;
    flame.category = "dragon_gene";
    flame.id = "flame";
    flame.strings["name"] = "Flame";
    flame.numbers["ap_cost"] = 5.0;
    db.Upsert(std::move(flame));
    return db;
}

FieldMap MakeFlatField(f32 height = 2.5f) {
    FieldMap map{};
    map.area_id = "test_field";
    map.width = 16u;
    map.height = 16u;
    map.corner_heights.assign(16u * 16u, {height, height, height, height});
    return map;
}

entt::entity SpawnAlly(entt::registry& reg, i64 hp = 200, i64 ap = 80, i64 pwr = 40, i64 def = 25, i64 agi = 20,
                       i64 intel = 30, u32 slot = 0u) {
    const entt::entity e = reg.create();
    reg.emplace<systems::BaseAttributes>(e, systems::BaseAttributes{
                                                .level = 1,
                                                .max_hp = hp,
                                                .max_ap = ap,
                                                .power = pwr,
                                                .defense = def,
                                                .agility = agi,
                                                .intelligence = intel,
                                            });
    reg.emplace<systems::Vitals>(e, systems::Vitals{.hp = hp, .ap = ap});
    reg.emplace<Combatant>(e, Combatant{.slot = slot, .is_ally = true});
    ElementalAffinity aff{};
    aff.resistance.fill(2u);
    aff.resistance[5] = 5u;
    reg.emplace<ElementalAffinity>(e, aff);
    systems::MarkStatsDirty(reg, e);
    return e;
}

} // namespace

TEST_CASE("CharacterGrowth supports Lv1->99 vanilla caps and uncapped Lv120 with Masters & SkillInk") {
    entt::registry reg;
    systems::RegisterStatReactors(reg);
    sim::EventBus bus;
    i64 levels_emitted = 0;
    const auto sub = bus.Subscribe<LevelGained>([&](const LevelGained&) { ++levels_emitted; });

    const auto catalog = MakeSyntheticGrowthCatalog();
    MasterRoster masters;
    masters.HydrateFromCatalog(catalog);
    CHECK(masters.All().size() == kMasterCount);
    CHECK(masters.Get(MasterId::Bunyan).name == "Bunyan");

    CharacterGrowth growth(&masters);
    const entt::entity ryu = SpawnAlly(reg, 40, 20, 10, 10, 10, 10, 0u);
    const entt::entity nina = SpawnAlly(reg, 30, 30, 6, 6, 12, 14, 1u);
    masters.Enroll(reg, ryu, MasterId::Bunyan);
    (void)systems::ResolveDirtyStats(reg);

    // Vanilla caps stop at Lv99 and clamp stats to 999.
    const auto cap_summary =
        growth.GrantExp(reg, catalog, ryu, "ryu", 10'000'000, GrowthConfig{.vanilla_caps = true}, &bus);
    bus.Flush();
    CHECK(cap_summary.new_level == 99);
    CHECK(reg.get<systems::BaseAttributes>(ryu).max_hp == 999);
    CHECK(reg.get<systems::BaseAttributes>(ryu).power == 999);
    CHECK(reg.get<SkillBook>(ryu).HasSkill(170u)); // RiskyBlow at 2 levels under Bunyan
    CHECK(reg.get<SkillBook>(ryu).HasSkill(3u));   // SuperCombo at 8 levels under Bunyan
    CHECK(levels_emitted == 98);

    // Uncapped mode scales past Lv99 to Lv120+ with no 999 clamp.
    const entt::entity ryu_uncapped = SpawnAlly(reg, 40, 20, 10, 10, 10, 10, 2u);
    const i64 exp_120 = CharacterGrowth::ExpRequiredForLevel(catalog, "ryu", 120, false);
    const auto uncapped_summary =
        growth.GrantExp(reg, catalog, ryu_uncapped, "ryu", exp_120, GrowthConfig{.vanilla_caps = false}, &bus);
    CHECK(uncapped_summary.new_level >= 120);
    CHECK(reg.get<systems::BaseAttributes>(ryu_uncapped).max_hp > 999);
    CHECK(reg.get<systems::BaseAttributes>(ryu_uncapped).power > 999);

    // SkillInk transfers a learned skill cleanly from Ryu to Nina.
    u32 ink = 1u;
    const auto tx = MasterRoster::TransferSkillWithInk(reg, ryu, nina, 170u, ink);
    CHECK(tx.transferred);
    CHECK(tx.remaining_ink == 0u);
    CHECK(reg.get<SkillBook>(nina).HasSkill(170u));
    CHECK(!reg.get<SkillBook>(ryu).HasSkill(170u));
    const auto failed = MasterRoster::TransferSkillWithInk(reg, nina, ryu, 170u, ink);
    CHECK(!failed.transferred);
}

TEST_CASE("All 6 formations, rotating diamond command ring, tactical ring, agility OrderTurns & EX-Turn") {
    entt::registry reg;
    systems::RegisterStatReactors(reg);

    const entt::entity a0 = SpawnAlly(reg, 200, 60, 40, 40, 50, 20, 0u);
    const entt::entity a1 = SpawnAlly(reg, 180, 60, 30, 30, 15, 25, 1u);
    const entt::entity a2 = SpawnAlly(reg, 160, 90, 20, 20, 18, 40, 2u);
    const std::array<entt::entity, 3> party{a0, a1, a2};

    for (u8 f = 0u; f < 6u; ++f) {
        const auto fid = static_cast<FormationId>(f);
        CHECK(!CombatResolver::FormationName(fid).empty());
        CombatResolver::ApplyFormationBonuses(reg, party, fid);
        if (fid == FormationId::Attack) {
            CHECK(reg.get<systems::ResolvedAttributes>(a0).power == 60);
            CHECK(reg.get<systems::ResolvedAttributes>(a0).defense == 30);
        } else if (fid == FormationId::Defense) {
            CHECK(reg.get<systems::ResolvedAttributes>(a0).agility == 38);
        } else if (fid == FormationId::Chain) {
            CHECK(reg.get<systems::ResolvedAttributes>(a1).agility == 50);
            CHECK(reg.get<systems::ResolvedAttributes>(a0).defense == 20);
        } else if (fid == FormationId::Magic) {
            CHECK(reg.get<systems::ResolvedAttributes>(a2).intelligence == 60);
            CHECK(reg.get<systems::ResolvedAttributes>(a0).intelligence == 15);
        }
    }

    // Diamond ring navigation + Observe toggle + shoulder tactical ring.
    CommandRing ring;
    CHECK(ring.PrimarySlot() == PrimaryRingSlot::Attack);
    (void)ring.HandleInput({.left = true, .toggle_observe = true});
    CHECK(ring.ObserveMode());
    const auto obs = ring.HandleInput({.confirm = true});
    CHECK(obs.committed);
    CHECK(obs.choice.kind == ActionKind::Observe);

    (void)ring.HandleInput({.shoulder_right = true});
    CHECK(ring.Layer() == RingLayer::Tactical);
    CHECK(ring.TacticalSlot() == TacticalRingSlot::Formation);
    (void)ring.HandleInput({.right = true});
    (void)ring.HandleInput({.right = true});
    ring.Step(0.1f);
    (void)ring.HandleInput({.down = true}); // -> Examine (or next)
    CHECK(ring.Layer() == RingLayer::Tactical);
    (void)ring.HandleInput({.cancel = true});
    CHECK(ring.Layer() == RingLayer::Primary);

    // Pure round-based OrderTurns + EX-Turn (NO ATB).
    TurnScheduler sched;
    sim::DeterministicRng rng{42u, sim::RngMode::Original};
    const entt::entity e0 = reg.create();
    const std::array<RoundCombatantInput, 2> combatants{{
        {.entity = a0, .is_ally = true, .alive = true, .level = 10, .agility = 60, .command_kind = ActionKind::Attack},
        {.entity = e0, .is_ally = false, .alive = true, .level = 10, .agility = 20},
    }};
    sched.BuildRoundOrder(combatants, TurnOrderOptions{.ex_turn_enabled = true}, rng);
    CHECK(sched.Queue().size() == 3u); // a0 normal + a0 EX-Turn + e0
    bool saw_ex = false;
    sim::EventBus bus;
    const auto tsub = bus.Subscribe<TurnStarted>([&](const TurnStarted& ev) {
        if (ev.extra_turn) saw_ex = true;
    });
    while (sched.PopNextTurn(&bus).has_value()) {
    }
    bus.Flush();
    CHECK(saw_ex);
}

TEST_CASE("Enhanced options: RngMode, spell_crit, heal-on-undead, Dragon Trials, Examine, Charge, Escape, Observe") {
    entt::registry reg;
    systems::RegisterStatReactors(reg);
    sim::EventBus bus;
    SpellTimelineTable spells;
    DragonSystem dragons;
    CharacterGrowth growth;
    CombatResolver resolver(&spells, &dragons, &growth);
    BattleDamageFxQueue fx;

    const entt::entity hero = SpawnAlly(reg, 200, 100, 50, 30, 40, 60, 0u);
    reg.emplace<CombatFlags>(hero, CombatFlags{.last_observed_skill = 97u});
    const entt::entity undead = reg.create();
    reg.emplace<systems::BaseAttributes>(undead, systems::BaseAttributes{
                                                     .level = 5,
                                                     .max_hp = 500,
                                                     .max_ap = 20,
                                                     .power = 20,
                                                     .defense = 10,
                                                     .agility = 10,
                                                     .intelligence = 15,
                                                 });
    reg.emplace<systems::Vitals>(undead, systems::Vitals{.hp = 500, .ap = 20});
    reg.emplace<Combatant>(undead, Combatant{.slot = 0u, .enemy_id = 77u, .is_ally = false});
    ElementalAffinity uaff{};
    uaff.resistance.fill(2u);
    uaff.resistance[5] = 0u; // holy rank 0 = undead
    reg.emplace<ElementalAffinity>(undead, uaff);
    reg.emplace<CombatFlags>(undead, CombatFlags{.undead = true, .enemy_id = 77u});
    (void)systems::ResolveDirtyStats(reg);

    GameContent content{};
    {
        Ability heal{};
        heal.id = 70u;
        heal.cost = 4u;
        heal.power = 60u;
        heal.elements = kBattleElementHoly;
        heal.type = 0u;
        content.abilities.push_back(std::move(heal));

        Ability flare{};
        flare.id = 91u;
        flare.cost = 6u;
        flare.power = 80u;
        flare.elements = kBattleElementFire;
        flare.type = 2u;
        content.abilities.push_back(std::move(flare));

        Ability jolt{};
        jolt.id = 97u;
        jolt.cost = 5u;
        jolt.power = 40u;
        jolt.elements = kBattleElementElectric;
        jolt.type = 2u;
        jolt.ability_flags = 0x200u;
        content.abilities.push_back(std::move(jolt));
    }

    const std::array<entt::entity, 1> allies{hero};
    const std::array<entt::entity, 1> enemies{undead};
    sim::DeterministicRng rng{1337u, sim::RngMode::Lucky};

    // Heal-on-undead deals positive damage.
    const CombatOptions opts{.rng_mode = sim::RngMode::Lucky,
                             .dragon_trial = 4,
                             .spell_crit = true,
                             .spell_crit_base_pct = 100,
                             .heal_on_undead = true};
    const auto heal_res = resolver.ResolveAction(reg, &content, hero,
                                                 {.kind = ActionKind::Ability, .action_id = 70u, .target = undead},
                                                 allies, enemies, FormationId::Normal, 0u, false, opts, rng, &bus, &fx);
    CHECK(heal_res.undead_reversed);
    CHECK(reg.get<systems::Vitals>(undead).hp < 500);

    // Guaranteed spell crit triggers on offensive spell.
    const auto crit_res = resolver.ResolveAction(reg, &content, hero,
                                                 {.kind = ActionKind::Ability, .action_id = 91u, .target = undead},
                                                 allies, enemies, FormationId::Normal, 0u, false, opts, rng, &bus, &fx);
    CHECK(crit_res.critical);

    // Observe skill learn + Examine + Charge + Escape.
    const auto obs = resolver.ResolveAction(reg, &content, hero, {.kind = ActionKind::Observe}, allies, enemies,
                                            FormationId::Normal, 0u, false, opts, rng, &bus, &fx);
    CHECK(obs.observe.attempted);
    const auto ex = resolver.ResolveAction(reg, &content, hero, {.kind = ActionKind::Examine, .target = undead},
                                           allies, enemies, FormationId::Normal, 0u, false, opts, rng, &bus, &fx);
    CHECK(ex.examine.valid);
    CHECK(ex.examine.max_hp == 500);
    (void)resolver.ResolveAction(reg, &content, hero, {.kind = ActionKind::Charge}, allies, enemies,
                                 FormationId::Normal, 0u, false, opts, rng, &bus, &fx);
    CHECK(reg.get<CombatFlags>(hero).charging);
    const auto esc = resolver.ResolveAction(reg, &content, hero, {.kind = ActionKind::Escape}, allies, enemies,
                                            FormationId::Normal, 3u, false, opts, rng, &bus, &fx);
    CHECK(esc.escape.escaped);
}

TEST_CASE("All 18 Dragon Genes, 25 splices, Kaiser controlled vs berserk, 19 plchar programs & Rei Weretiger") {
    DragonSystem dragons;
    CHECK(dragons.Genes().size() == 18u);
    CHECK(dragons.Splices().size() == 25u);
    CHECK(dragons.PlCharPrograms().size() == 19u);
    CHECK(dragons.FindPlCharProgram(0u, 1u, 2u) != nullptr);
    CHECK(dragons.FindPlCharProgram(7u, 8u, 6u) != nullptr);

    const auto kaiser_genes = std::to_array<GeneId>({GeneId::Infinity, GeneId::Trance, GeneId::Radiance});
    const auto kaiser = dragons.ResolveSplice(kaiser_genes);
    CHECK(kaiser.form == DragonSpliceId::TrueKaiser);
    CHECK(kaiser.is_kaiser);
    CHECK(kaiser.controlled);
    CHECK(!kaiser.berserk);
    CHECK(kaiser.total_ap_cost == 53u);

    const auto berserk_genes = std::to_array<GeneId>({GeneId::Infinity});
    const auto berserk = dragons.ResolveSplice(berserk_genes);
    CHECK(berserk.form == DragonSpliceId::BerserkKaiser);
    CHECK(berserk.berserk);
    CHECK(!berserk.controlled);

    const auto trygon_genes = std::to_array<GeneId>({GeneId::Flame, GeneId::Frost, GeneId::Thunder});
    CHECK(dragons.ResolveSplice(trygon_genes).form == DragonSpliceId::Trygon);

    const auto tiamat_genes = std::to_array<GeneId>({GeneId::Shadow, GeneId::Trance});
    CHECK(dragons.ResolveSplice(tiamat_genes).form == DragonSpliceId::Tiamat);

    const auto myrm_genes = std::to_array<GeneId>({GeneId::Force, GeneId::Trance});
    CHECK(dragons.ResolveSplice(myrm_genes).form == DragonSpliceId::Myrmidon);

    const auto mam_genes = std::to_array<GeneId>({GeneId::Miracle, GeneId::Unknown});
    CHECK(dragons.ResolveSplice(mam_genes).form == DragonSpliceId::Mammoth);

    const auto pyg_genes = std::to_array<GeneId>({GeneId::Mutant, GeneId::Unknown});
    CHECK(dragons.ResolveSplice(pyg_genes).form == DragonSpliceId::Pygmy);

    // 3-member party fusion with Fusion gene.
    const auto fusion_genes = std::to_array<GeneId>({GeneId::Fusion});
    const std::array<u8, 2> others{2u, 4u}; // Garr + Rei
    const auto fused = dragons.ResolveSplice(fusion_genes, others);
    CHECK(fused.used_party_fusion);

    // Accession transform + AP drain upkeep + revert.
    entt::registry reg;
    systems::RegisterStatReactors(reg);
    sim::EventBus bus;
    i32 transforms = 0;
    const auto dsub = bus.Subscribe<DragonTransformed>([&](const DragonTransformed&) { ++transforms; });
    const entt::entity ryu = SpawnAlly(reg, 100, 60, 20, 20, 20, 20, 0u);
    (void)systems::ResolveDirtyStats(reg);
    (void)dragons.EnterDragonForm(reg, ryu, kaiser_genes, {}, nullptr, false, &bus);
    CHECK(reg.get<systems::BaseAttributes>(ryu).max_hp == 300);
    const auto up1 = dragons.StepUpkeep(reg, ryu, &bus);
    CHECK(up1.drained);
    CHECK(up1.remaining_ap == 7);
    const auto up2 = dragons.StepUpkeep(reg, ryu, &bus);
    CHECK(up2.reverted);
    CHECK(reg.get<systems::BaseAttributes>(ryu).max_hp == 100);

    // Rei Weretiger + berserk target pick across allies & enemies.
    const entt::entity rei = SpawnAlly(reg, 120, 40, 30, 20, 25, 15, 1u);
    CHECK(dragons.EnterWeretiger(reg, rei, false, &bus));
    CHECK(reg.get<systems::BaseAttributes>(rei).power == 60);
    sim::DeterministicRng rng{99u, sim::RngMode::Original};
    const std::array<BerserkTargetCandidate, 2> cands{{{ryu, true, true}, {rei, true, true}}};
    CHECK(DragonSystem::SelectBerserkTarget(cands, rng) != entt::null);
    CHECK(dragons.RevertWeretiger(reg, rei, &bus));
    bus.Flush();
    CHECK(transforms == 4);
}

TEST_CASE("SpellTimeline covers all 124 bmagic IDs and BossAi covers all 35 bosses + reactions + BossPhaseChanged") {
    SpellTimelineTable spells;
    CHECK(spells.All().size() == 124u);
    for (const SpellTimelineDef& def : spells.All()) {
        CHECK(spells.Find(def.effect_id) != nullptr);
    }
    const auto* ebonfire = spells.Find(55u);
    REQUIRE(ebonfire != nullptr);
    CHECK(SpellTimelineTable::QueryBridge(*ebonfire).ring.has_value());
    SpellPlayback pb;
    pb.Start(*ebonfire);
    bool saw_impact = false;
    bool completed = false;
    for (u32 i = 0u; i < 100u && !completed; ++i) {
        const auto cue = pb.StepFrame();
        if (cue.trigger_impact) saw_impact = true;
        completed = cue.completed;
    }
    CHECK(saw_impact);
    CHECK(completed);

    BossAi boss_ai;
    CHECK(boss_ai.AllBosses().size() == 35u);
    CHECK(boss_ai.FindBoss(12u) != nullptr);
    CHECK(boss_ai.FindBoss(38u) != nullptr);
    CHECK(boss_ai.FindBoss(55u) != nullptr);

    sim::DeterministicRng rng{7u, sim::RngMode::Original};
    const std::array<u32, 2> skills{91u, 92u};
    const auto dec = boss_ai.ChooseAction(
        EnemyTacticsContext{.pattern_id = 34u, .formation_id = 1u, .skill_pool = skills}, rng);
    CHECK(dec.target_party_slot >= 0);

    const std::array<Tactics, 1> reactions{Tactics{.pattern = 1u, .skills = {102u}, .condition = static_cast<u32>(EnemyReactionTrigger::HpBelow50)}};
    const auto rx = boss_ai.EvaluateReactions(reactions, 0.4, 3u, false, true, false, rng);
    CHECK(rx.triggered);
    CHECK(rx.skill_id == 102u);

    sim::EventBus bus;
    i32 phase_events = 0;
    const auto psub = bus.Subscribe<BossPhaseChanged>([&](const BossPhaseChanged& ev) {
        CHECK(ev.previous == 1u);
        CHECK(ev.current == 2u);
        ++phase_events;
    });
    const entt::entity boss = static_cast<entt::entity>(10);
    const auto up = boss_ai.UpdateBossPhase(boss, 32u, 1u, 0.5, &bus);
    bus.Flush();
    CHECK(up.changed);
    CHECK(phase_events == 1);
}

TEST_CASE("BattleScene stages authentic 3D on-field battle emitting EngineCamera and billboard EngineSprites") {
    entt::registry reg;
    systems::RegisterStatReactors(reg);
    sim::EventBus bus;
    bool started = false;
    bool ended = false;
    const auto ssub = bus.Subscribe<BattleStarted>([&](const BattleStarted&) { started = true; });
    const auto esub = bus.Subscribe<BattleEnded>([&](const BattleEnded& ev) { ended = ev.victory; });

    GameContent content{};
    content.catalog = MakeSyntheticGrowthCatalog();
    const FieldMap field = MakeFlatField(3.0f);
    const entt::entity ryu = SpawnAlly(reg, 200, 60, 120, 30, 40, 25, 0u);
    const std::array<entt::entity, 1> allies{ryu};
    const std::array<StrView, 1> slugs{"ryu"};
    Enemy e1{};
    e1.id = 1u;
    e1.hp = 20;
    e1.pwr = 5;
    e1.def = 2;
    e1.agl = 5;
    e1.xp = 150;
    e1.money = 50;
    e1.level = 1;
    e1.sprite_id = 0u;
    Enemy e2 = e1;
    e2.id = 2u;
    e2.sprite_id = 1u;
    const std::array<Enemy, 2> enemies{e1, e2};

    BattleScene scene;
    scene.Enter(reg, &content, &field,
                BattleSetup{
                    .area_index = 24u,
                    .field_origin = {8.0f, 3.0f, 8.0f},
                    .formation = FormationId::Attack,
                    .party_entities = allies,
                    .party_slugs = slugs,
                    .enemies = enemies,
                },
                &bus);
    bus.Flush();
    CHECK(started);
    CHECK(scene.Active());

    const auto frame = scene.BuildRenderFrame(reg);
    CHECK(frame.camera.distance > 0.0f);
    CHECK(frame.camera.cut_epoch > 0u);
    CHECK(frame.sprites.size() == 3u); // 1 ally + 2 enemies
    for (const EngineSprite& sp : frame.sprites) {
        CHECK(sp.world_space);
        CHECK(sp.depth_test);
        CHECK(sp.position.y == doctest::Approx(3.0f));
    }

    // Commit Attack commands across rounds until victory.
    for (u32 step = 0u; step < 30u && scene.Active(); ++step) {
        if (scene.Scheduler().Phase() == RoundPhase::CommandCommit) {
            entt::entity target = scene.Enemies()[0];
            for (const entt::entity e : scene.Enemies()) {
                if (reg.get<systems::Vitals>(e).Alive()) {
                    target = e;
                    break;
                }
            }
            (void)scene.CommitCommand(reg, ryu, {.kind = ActionKind::Attack, .target = target}, &bus);
        }
        scene.Step(reg, 1.0 / 60.0, &bus);
    }
    bus.Flush();
    CHECK(ended);
    CHECK(scene.Status().victory);
    CHECK(scene.Status().rewards.total_xp == 300);
    CHECK(scene.Status().rewards.total_zenny == 100);
    scene.Exit(reg);
}

} // namespace bof3
