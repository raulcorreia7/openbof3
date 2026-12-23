#include <bof3/systems/area_registry.hpp>
#include <bof3/systems/battle.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/post_battle_recovery.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/systems/ui_contracts.hpp>
#include <engine/base/io/vfs.hpp>
#include <engine/base/platform/directory_mount.hpp>

#include <doctest/doctest.h>
#include <memory>
#include <vector>

namespace {

using namespace bof3::systems;

entt::entity SpawnCombatant(entt::registry& reg, const BaseAttributes& base, bool is_ally) {
    const entt::entity e = reg.create();
    reg.emplace<BaseAttributes>(e, base);
    reg.emplace<Vitals>(e, Vitals{base.max_hp, base.max_ap, 0.0, 100.0});
    if (is_ally) {
        reg.emplace<IsAlly>(e);
    } else {
        reg.emplace<IsEnemy>(e);
    }
    return e;
}

TEST_CASE("bof3 systems: reactive 3-tier unbounded stats and scaling curve") {
    entt::registry reg;
    RegisterStatReactors(reg);

    BaseAttributes base{};
    base.level = 120;
    base.max_hp = 50000;
    base.max_ap = 4000;
    base.power = 1200;
    base.defense = 800;
    base.agility = 600;
    base.intelligence = 1500;

    const entt::entity hero = SpawnCombatant(reg, base, true);
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).power == 1200);
    CHECK(reg.get<ResolvedAttributes>(hero).revision == 1u);

    // No dirty entities remain.
    CHECK(ResolveDirtyStats(reg) == 0u);

    // Inline modifier list triggers reactive recompute via patch().
    reg.emplace<StatModifierList>(hero);
    reg.patch<StatModifierList>(hero, [hero](StatModifierList& list) {
        list.items.push_back(StatModifier{core::StrID{"buff_inline"}, hero, StatKind::Power, ModifierOp::Flat, 300.0});
        list.items.push_back(
            StatModifier{core::StrID{"buff_inline"}, hero, StatKind::Power, ModifierOp::PercentAdd, 50.0});
    });

    // Child-entity modifier multiplies on top of (base + flat) * (1 + pct_add).
    const entt::entity child_mod = AttachModifier(
        reg, hero, StatModifier{core::StrID{"relic_aura"}, hero, StatKind::Power, ModifierOp::PercentMul, 20.0});
    REQUIRE(child_mod != entt::null);

    CHECK(ResolveDirtyStats(reg) == 1u);
    // (1200 + 300) * 1.5 * 1.2 = 2700
    CHECK(reg.get<ResolvedAttributes>(hero).power == 2700);
    CHECK(reg.get<ResolvedAttributes>(hero).revision == 2u);

    // Destroying child modifier triggers on_destroy<StatModifier> -> recompute.
    reg.destroy(child_mod);
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).power == 2250);

    // Lowering MaxHp via Override clamps Vitals cleanly.
    AttachModifier(reg, hero,
                   StatModifier{core::StrID{"curse"}, hero, StatKind::MaxHp, ModifierOp::Override, 1000.0, 10});
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).max_hp == 1000);
    CHECK(reg.get<Vitals>(hero).hp == 1000);

    DetachModifiersBySource(reg, hero, core::StrID{"curse"});
    DetachModifiersBySource(reg, hero, core::StrID{"buff_inline"});
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).power == 1200);
    CHECK(reg.get<ResolvedAttributes>(hero).max_hp == 50000);

    // Uncapped by default; soft-cap config enables sim::eval_effective_stat curve.
    CHECK(EffectiveStatValue(reg, 12000) == 12000);
    reg.ctx().emplace<StatScalingConfig>(StatScalingConfig{sim::ScaleCurve::Revamped, 1000});
    CHECK(EffectiveStatValue(reg, 12000) > 1000);
}

TEST_CASE("bof3 systems: unbounded 8-member party, dragon genes, and master apprenticeship") {
    entt::registry reg;
    RegisterStatReactors(reg);

    PartyRoster roster;
    std::vector<entt::entity> active_ids;
    for (usize i = 0u; i < 8u; ++i) {
        BaseAttributes base{};
        base.max_hp = 500 + static_cast<i64>(i) * 50;
        base.power = 40 + static_cast<i64>(i) * 5;
        const entt::entity member = SpawnCombatant(reg, base, true);
        REQUIRE(AddPartyMember(roster, member, true));
        active_ids.push_back(member);
    }
    for (usize i = 0u; i < 4u; ++i) {
        const entt::entity reserve = SpawnCombatant(reg, BaseAttributes{}, true);
        REQUIRE(AddPartyMember(roster, reserve, false));
    }

    CHECK(roster.ActiveCount() == 8u);
    CHECK(roster.ReserveCount() == 4u);
    CHECK(roster.TotalCount() == 12u);
    CHECK(roster.leader == active_ids.front());

    const entt::entity first_reserve = roster.reserve_members.front();
    REQUIRE(SwapActiveReserve(roster, active_ids.front(), first_reserve));
    CHECK(roster.leader == first_reserve);
    REQUIRE(SetPartyLeader(roster, active_ids[2]));
    CHECK(roster.leader == active_ids[2]);

    // Dragon gene splicing triggers reactive stat boost and clean revert.
    const entt::entity ryu = active_ids[1];
    CHECK(ResolveDirtyStats(reg) >= 8u);
    const i64 base_power = reg.get<ResolvedAttributes>(ryu).power;

    StringMap<GeneEntry> gene_catalog;
    GeneEntry flame{};
    flame.gene_id = core::StrID{"gene_flame"};
    flame.name = "Flame";
    flame.modifiers.push_back(StatModifier{{}, entt::null, StatKind::Power, ModifierOp::PercentAdd, 50.0});
    gene_catalog.emplace("flame", flame);

    GeneEntry force{};
    force.gene_id = core::StrID{"gene_force"};
    force.name = "Force";
    force.modifiers.push_back(StatModifier{{}, entt::null, StatKind::Power, ModifierOp::Flat, 25.0});
    gene_catalog.emplace("force", force);

    REQUIRE(UnlockGene(reg, ryu, flame.gene_id));
    REQUIRE(UnlockGene(reg, ryu, force.gene_id));
    const core::StrID spliced[2] = {flame.gene_id, force.gene_id};
    REQUIRE(SpliceGenes(reg, ryu, spliced, gene_catalog, core::StrID{"form_flame_warrior"}));
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<DragonGenes>(ryu).transformed);
    CHECK(reg.get<ResolvedAttributes>(ryu).power > base_power);

    RevertDragonForm(reg, ryu);
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(!reg.get<DragonGenes>(ryu).transformed);
    CHECK(reg.get<ResolvedAttributes>(ryu).power == base_power);

    // Master apprenticeship applies level-up bonuses and grants milestone skills.
    MasterSpec master{};
    master.master_id = core::StrID{"master_astral"};
    master.name = "Astral";
    master.level_up_bonuses.push_back(StatModifier{{}, entt::null, StatKind::Power, ModifierOp::Flat, 4.0});
    master.lessons.push_back(MasterLesson{2, core::StrID{"skill_celestial_slash"}});
    master.lessons.push_back(MasterLesson{4, core::StrID{"skill_starfall"}});

    EnrollMaster(reg, ryu, master.master_id);
    CHECK(AdvanceMasterLevel(reg, ryu, master).empty());
    const auto lv2_skills = AdvanceMasterLevel(reg, ryu, master);
    REQUIRE(lv2_skills.size() == 1u);
    CHECK(lv2_skills[0] == core::StrID{"skill_celestial_slash"});
    (void)AdvanceMasterLevel(reg, ryu, master);
    const auto lv4_skills = AdvanceMasterLevel(reg, ryu, master);
    REQUIRE(lv4_skills.size() == 1u);
    CHECK(lv4_skills[0] == core::StrID{"skill_starfall"});
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(ryu).power == base_power + 16);
}

TEST_CASE("bof3 systems: hybrid unbounded inventory and extensible gear slots") {
    entt::registry reg;
    RegisterStatReactors(reg);

    const entt::entity hero = SpawnCombatant(reg, BaseAttributes{}, true);
    CHECK(ResolveDirtyStats(reg) == 1u);

    Inventory inv{};
    inv.currency = 25000000;
    CHECK(AddStack(inv, core::StrID{"healing_herb"}, 2500) == 2500);
    CHECK(StackCount(inv, core::StrID{"healing_herb"}) == 2500);
    CHECK(RemoveStack(inv, core::StrID{"healing_herb"}, 500));
    CHECK(StackCount(inv, core::StrID{"healing_herb"}) == 2000);

    // Equip 8 simultaneous gear slots (exceeding retail 6-slot limit).
    const core::StrID slot_ids[8] = {
        core::StrID{"weapon"}, core::StrID{"shield"}, core::StrID{"helm"},   core::StrID{"armor"},
        core::StrID{"ring_a"}, core::StrID{"ring_b"}, core::StrID{"amulet"}, core::StrID{"crest"},
    };
    for (usize i = 0u; i < 8u; ++i) {
        UniqueItem spec{};
        spec.prototype_id = core::StrID{"unique_gear"};
        spec.display_name = "Relic " + Str(std::to_string(i));
        spec.item_level = 50;
        spec.affix_ids.push_back(core::StrID{"blazing_vanguard"});
        spec.rolled_modifiers.push_back(StatModifier{{}, entt::null, StatKind::Power, ModifierOp::Flat, 10.0});
        const entt::entity item = CreateUniqueItem(reg, inv, spec);
        REQUIRE(EquipUniqueItem(reg, hero, inv, slot_ids[i], item));
    }

    CHECK(inv.unique_items.empty());
    CHECK(reg.get<EquippedGear>(hero).slots.size() == 8u);
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).power == 90);

    const auto unequipped = UnequipSlot(reg, hero, inv, slot_ids[7]);
    REQUIRE(unequipped.has_value());
    CHECK(inv.unique_items.size() == 1u);
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).power == 80);
}

TEST_CASE("bof3 systems: 8v16 battle, affixes, boss phases, and ruleset swap") {
    entt::registry reg;
    RegisterStatReactors(reg);
    sim::EventBus bus;

    usize spell_events = 0u;
    usize affix_events = 0u;
    usize phase_events = 0u;
    auto sub_spell = bus.Subscribe<SpellCastEvent>([&](const SpellCastEvent& ev) {
        ++spell_events;
        CHECK(ev.targets.size() == 16u);
        CHECK(ev.particles.emitter_id == core::StrID{"fx_myollnir_storm"});
        CHECK(ev.feedback.sfx_id == core::StrID{"sfx_magic_thunder_heavy"});
    });
    auto sub_affix = bus.Subscribe<AffixTriggeredEvent>([&](const AffixTriggeredEvent&) { ++affix_events; });
    auto sub_phase = bus.Subscribe<BossPhaseChangedEvent>([&](const BossPhaseChangedEvent&) { ++phase_events; });

    PartyRoster roster;
    for (usize i = 0u; i < 8u; ++i) {
        BaseAttributes base{};
        base.max_hp = 800;
        base.max_ap = 200;
        base.intelligence = 180;
        base.agility = 30 + static_cast<i64>(i) * 4;
        const entt::entity ally = SpawnCombatant(reg, base, true);
        AddPartyMember(roster, ally, true);
    }

    std::vector<entt::entity> enemies;
    for (usize i = 0u; i < 16u; ++i) {
        BaseAttributes base{};
        base.max_hp = 400;
        base.defense = 60;
        base.agility = 15 + static_cast<i64>(i);
        enemies.push_back(SpawnCombatant(reg, base, false));
    }

    CHECK(ResolveDirtyStats(reg) == 24u);

    // Apply Diablo/PoE affix with ally-affecting aura socket.
    AffixPrototype vanguard{};
    vanguard.id = core::StrID{"blazing_vanguard"};
    vanguard.name = "Blazing Vanguard";
    vanguard.modifiers.push_back(StatModifier{{}, entt::null, StatKind::Intelligence, ModifierOp::Flat, 40.0});
    vanguard.on_hit_event = core::StrID{"affix.burn_pulse"};
    vanguard.on_turn_start_event = core::StrID{"affix.ember_chant"};
    vanguard.aura = AuraSocket{
        core::StrID{"aura_ember_rally"},
        8.0,
        true,
        false,
        {StatModifier{{}, entt::null, StatKind::Power, ModifierOp::Flat, 15.0}},
    };
    const entt::entity caster = roster.active_members.back();
    ApplyAffix(reg, caster, vanguard, &bus);
    CHECK(ResolveDirtyStats(reg) == 8u);
    CHECK(reg.get<ResolvedAttributes>(caster).intelligence == 220);

    // Tag-based turn advance selects fastest ally and tags IsCurrentTurn + WaitingForInput.
    const entt::entity active = AdvanceTurnQueue(reg, 2.0);
    REQUIRE(active == caster);
    CHECK(reg.all_of<IsCurrentTurn, WaitingForInput>(active));

    // Cast AoE spell across all 16 enemies using ModernRules.
    SpellPrototype myollnir{};
    myollnir.id = core::StrID{"myollnir"};
    myollnir.name = "Myollnir";
    myollnir.targeting = TargetScope::AllEnemies;
    myollnir.ap_cost = 24;
    myollnir.power_scale = 2.0;
    myollnir.base_power = 80.0;
    myollnir.particles = ParticleEmitterDesc{core::StrID{"fx_myollnir_storm"}, 0.75f, 64u, Vec3{0.6f, 0.8f, 1.0f}};
    myollnir.feedback = FeedbackCue{core::StrID{"sfx_magic_thunder_heavy"}, 0.8f, 0.5f, 0.6f, 0.25f};

    auto& battle_ctx = reg.ctx().emplace<BattleContext>();
    const SpellCastEvent modern_cast = ExecuteSpell(reg, caster, enemies, myollnir, &bus);
    CHECK(modern_cast.total_delta > 0);
    bus.Flush();
    CHECK(spell_events == 1u);
    CHECK(affix_events == 17u); // 1 turn_start + 16 on_hit events.

    // Swap ruleset cleanly to VanillaRules and verify examine/escape pity behavior differs.
    battle_ctx.SetRules(std::make_unique<VanillaRules>());
    CHECK(battle_ctx.rules->RulesetName() == "vanilla");
    const ResolvedAttributes runner = reg.get<ResolvedAttributes>(caster);
    sim::PityAccumulator pity{};
    sim::DeterministicRng modern_rng{42u, sim::RngMode::Modern};
    ModernRules modern_rules;
    CHECK(modern_rules.CheckExamineLearn(10, 4u, modern_rng, pity));
    CHECK(modern_rules.CheckEscape(runner, 100, 3u, modern_rng, pity));

    // Unified hit/evasion helpers and non-halved evasion in ModernRules::CheckHit / CheckHitWithAttacker.
    CHECK(EvalTrueHitAboveHalf(40) == 40);
    CHECK(EvalTrueHitAboveHalf(50) == 50);
    CHECK(EvalTrueHitAboveHalf(80) == sim::EvalTrueHit2rn(80));
    CHECK(EvalPhysicalHitChancePct({.raw_accuracy = 90,
                                    .atk_agi = 50,
                                    .def_agi = 50,
                                    .atk_level = 20,
                                    .def_level = 20,
                                    .def_evasion = 20,
                                    .is_party_attacker = false,
                                    .rng_mode = sim::RngMode::Original}) == 80);
    CHECK(EvalPhysicalHitChancePct({.raw_accuracy = 10,
                                    .atk_agi = 1,
                                    .def_agi = 500,
                                    .atk_level = 1,
                                    .def_level = 99,
                                    .def_evasion = 100,
                                    .is_party_attacker = false,
                                    .rng_mode = sim::RngMode::Original}) == 25);
    CHECK(EvalPhysicalHitChancePct({.raw_accuracy = 90,
                                    .atk_agi = 50,
                                    .def_agi = 50,
                                    .is_party_attacker = true,
                                    .rng_mode = sim::RngMode::Modern}) == sim::EvalTrueHit2rn(92));
    CHECK(EvalPhysicalEvadeChancePct({.raw_evasion = 30,
                                      .atk_agi = 50,
                                      .def_agi = 50,
                                      .atk_accuracy = 90,
                                      .is_party_defender = true,
                                      .rng_mode = sim::RngMode::Modern,
                                      .overdrive_scaling = true}) == 40);
    CHECK(EvalPhysicalEvadeChancePct({.raw_evasion = 90,
                                      .atk_agi = 1,
                                      .def_agi = 500,
                                      .atk_accuracy = 50,
                                      .is_party_defender = true,
                                      .rng_mode = sim::RngMode::Lucky,
                                      .overdrive_scaling = true}) == 65);
    ResolvedAttributes agile_defender{};
    agile_defender.evasion = 40.0;
    agile_defender.agility = 120;
    agile_defender.level = 30;
    ResolvedAttributes slow_attacker{};
    slow_attacker.agility = 30;
    slow_attacker.level = 20;
    sim::DeterministicRng hit_rng_a{77u, sim::RngMode::Modern};
    sim::DeterministicRng hit_rng_b{77u, sim::RngMode::Modern};
    i32 hits_no_eva = 0;
    i32 hits_high_eva = 0;
    ResolvedAttributes no_eva_defender = agile_defender;
    no_eva_defender.evasion = 0.0;
    for (i32 i = 0; i < 400; ++i) {
        if (modern_rules.CheckHitWithAttacker(95.0, slow_attacker, no_eva_defender, false, hit_rng_a)) ++hits_no_eva;
        if (modern_rules.CheckHitWithAttacker(95.0, slow_attacker, agile_defender, false, hit_rng_b)) ++hits_high_eva;
    }
    CHECK(hits_high_eva < hits_no_eva - 100);

    // Revive, status/ability, and stat-change helpers.
    CHECK(static_cast<u8>(HitChanceMode::StatChangeDelta) == 4u);
    CHECK(EvalReviveHitChancePct({.rng_mode = sim::RngMode::Original, .scaling_active = false}) == 75);
    CHECK(EvalReviveHitChancePct({.rng_mode = sim::RngMode::Modern}) == 100);
    CHECK(EvalReviveHitChancePct({.rng_mode = sim::RngMode::Lucky}) == 100);
    CHECK(EvalReviveHitChancePct({.rng_mode = sim::RngMode::Original, .scaling_active = true}) == 100);
    CHECK(EvalStatusAbilityHitChancePct({.raw_hit_pct = 10, .resistance_pct = 0, .same_side_helpful = true}) == 100);
    CHECK(EvalStatusAbilityHitChancePct({.raw_hit_pct = 90, .resistance_pct = 0}) == 0);
    CHECK(EvalStatusAbilityHitChancePct(
              {.raw_hit_pct = 10, .atk_int = 1, .def_int = 500, .resistance_pct = 50, .is_party_caster = false}) == 35);
    CHECK(EvalStatusAbilityHitChancePct({.raw_hit_pct = 95,
                                         .atk_int = 500,
                                         .def_int = 1,
                                         .resistance_pct = 100,
                                         .is_party_caster = true,
                                         .rng_mode = sim::RngMode::Original}) == 95);
    CHECK(EvalStatChangeDelta({.delta = 10, .atk_int = 0}) == 10);
    CHECK(EvalStatChangeDelta({.delta = 10, .atk_int = 180}) == 12);
    CHECK(EvalStatChangeDelta({.delta = 10, .atk_int = 10000, .is_party_caster = true, .overdrive_boost = true}) == 15);
    CHECK(EvalStatChangeDelta({.delta = 45, .atk_int = 10000, .is_party_caster = true, .overdrive_boost = true}) == 50);
    CHECK(EvalStatChangeDelta({.delta = -20, .atk_int = 500, .def_int = 1, .target_is_boss = false}) == -26);
    CHECK(EvalStatChangeDelta({.delta = -20, .atk_int = 500, .def_int = 1, .target_is_boss = true}) == -18);
    CHECK(EvalStatChangeDelta({.delta = -30, .atk_int = 500, .def_int = 1, .target_is_boss = false}) == -30);
    CHECK(EvalStatChangeDelta({.delta = -30, .atk_int = 500, .def_int = 1, .target_is_boss = true}) == -22);
    CHECK(EvalStatChangeDelta({.delta = 10, .atk_int = 200, .formula = ScalingFormula::Overdrive}) >
          EvalStatChangeDelta({.delta = 10, .atk_int = 200, .formula = ScalingFormula::Classic}));
    CHECK(EvalPhysicalHitChancePct({.raw_accuracy = 80,
                                    .atk_agi = 100,
                                    .def_agi = 50,
                                    .is_party_attacker = true,
                                    .rng_mode = sim::RngMode::Original,
                                    .formula = ScalingFormula::Overdrive}) >
          EvalPhysicalHitChancePct({.raw_accuracy = 80,
                                    .atk_agi = 100,
                                    .def_agi = 50,
                                    .is_party_attacker = true,
                                    .rng_mode = sim::RngMode::Original,
                                    .formula = ScalingFormula::Tactical}));
    CHECK(EvalStatusAbilityHitChancePct({.raw_hit_pct = 60,
                                         .atk_int = 120,
                                         .def_int = 60,
                                         .is_party_caster = true,
                                         .rng_mode = sim::RngMode::Original,
                                         .formula = ScalingFormula::Overdrive}) >
          EvalStatusAbilityHitChancePct({.raw_hit_pct = 60,
                                         .atk_int = 120,
                                         .def_int = 60,
                                         .is_party_caster = true,
                                         .rng_mode = sim::RngMode::Original,
                                         .formula = ScalingFormula::Classic}));

    // Multi-phase boss StateMachine + blocking boss part.
    BaseAttributes boss_base{};
    boss_base.max_hp = 2400;
    const entt::entity boss = SpawnCombatant(reg, boss_base, false);
    const entt::entity shield_part = SpawnCombatant(reg, BaseAttributes{}, false);
    reg.emplace<IsBossPart>(shield_part, IsBossPart{boss, true});
    CHECK(IsBossCoreBlocked(reg, boss));
    reg.patch<Vitals>(shield_part, [](Vitals& v) { v.hp = 0; });
    CHECK(!IsBossCoreBlocked(reg, boss));

    auto& graph = reg.emplace<BossPhaseGraph>(boss);
    graph.machine.Reset(BossPhase::PhaseOne);
    graph.thresholds.push_back(BossPhaseThreshold{
        BossPhase::PhaseTwo,
        0.65,
        core::StrID{"boss_phase_two"},
        {StatModifier{{}, entt::null, StatKind::Power, ModifierOp::PercentAdd, 20.0}},
    });
    graph.thresholds.push_back(BossPhaseThreshold{
        BossPhase::Enraged,
        0.30,
        core::StrID{"boss_enraged"},
        {StatModifier{{}, entt::null, StatKind::Agility, ModifierOp::PercentAdd, 30.0}},
    });
    CHECK(ResolveDirtyStats(reg) >= 1u);

    reg.patch<Vitals>(boss, [](Vitals& v) { v.hp = 500; });
    const auto entered = EvaluateBossPhases(reg, boss, &bus);
    REQUIRE(entered.has_value());
    CHECK(*entered == BossPhase::Enraged);
    CHECK(!graph.machine.TransitionTo(BossPhase::PhaseOne));
    bus.Flush();
    CHECK(phase_events == 2u);
}

TEST_CASE("bof3 systems: classic vs modern UI swap and typed domain catalog") {
    entt::registry reg;
    RegisterStatReactors(reg);

    PartyRoster roster;
    for (usize i = 0u; i < 8u; ++i) {
        AddPartyMember(roster, SpawnCombatant(reg, BaseAttributes{}, true), true);
    }
    for (usize i = 0u; i < 16u; ++i) {
        (void)SpawnCombatant(reg, BaseAttributes{}, false);
    }
    CHECK(ResolveDirtyStats(reg) == 24u);

    Inventory inv{};
    inv.currency = 150000;
    AddStack(inv, core::StrID{"herb"}, 200);

    const MenuViewModel vm = BuildMenuViewModel(reg, roster, &inv);
    CHECK(vm.party_cards.size() == 8u);
    CHECK(vm.enemy_cards.size() == 16u);
    CHECK(vm.currency == 150000);

    ClassicMenuUI classic_ui;
    classic_ui.Sync(vm);
    CHECK(classic_ui.VisiblePartyPage(0u).size() == 4u);
    CHECK(classic_ui.VisiblePartyPage(1u).size() == 4u);
    CHECK(classic_ui.VisiblePartyPage(2u).empty());

    std::unique_ptr<IGameUI> active_ui = std::make_unique<ClassicMenuUI>();
    CHECK(active_ui->StyleName() == "classic");
    active_ui->EnqueueMenuIntent(MenuIntent{MenuAction::SwapLeader, roster.active_members[3], entt::null, {}});
    const auto menu_intent = active_ui->PollMenuIntent();
    REQUIRE(menu_intent.has_value());
    CHECK(menu_intent->action == MenuAction::SwapLeader);

    active_ui = std::make_unique<ModernMenuUI>();
    CHECK(active_ui->StyleName() == "modern");
    active_ui->Sync(vm);
    active_ui->EnqueueBattleIntent(
        BattleIntent{BattleAction::CastSpell, roster.active_members[0], core::StrID{"flare"}, {}});
    const auto battle_intent = active_ui->PollBattleIntent();
    REQUIRE(battle_intent.has_value());
    CHECK(battle_intent->action == BattleAction::CastSpell);

    // Strongly-typed DomainRegistry with hook dispatch.
    DomainRegistry catalog;
    const AreaId area024{"area024"};
    const WorldId world_child{"world_childhood"};
    const ChapterId scena00{"scena00"};
    const BossId boss001{"boss001"};
    const MagicId flare{"flare"};
    const CommuId camp_talk{"camp_talk"};

    catalog.RegisterArea(AreaEntry{area024, world_child, "area024", "Dauna Mine", "areas/area024.luau", {}, false});
    catalog.RegisterChapter(ChapterEntry{scena00, "scena00", "Opening Mine", "chapters/scena00.luau", area024});
    catalog.RegisterBoss(BossEntry{boss001, "boss001", "Mine Guardian", "bosses/boss001.luau", 6});
    catalog.RegisterMagic(MagicEntry{flare, "flare", "Flare", "magic/bmagic_core.luau"});
    catalog.RegisterCommu(CommuEntry{camp_talk, "camp_talk", "Campfire", "commu/camp.luau"});

    REQUIRE(catalog.FindArea(area024) != nullptr);
    CHECK(catalog.FindArea("area024")->display_name == "Dauna Mine");
    CHECK(catalog.FindChapter("scena00")->entry_area == area024);
    CHECK(catalog.FindBoss("boss001")->base_level == 6);
    CHECK(catalog.FindMagic("flare")->display_name == "Flare");
    CHECK(catalog.FindCommu("camp_talk")->display_name == "Campfire");

    usize hooks_fired = 0u;
    catalog.BindAreaHook(area024, [&](entt::registry&, AreaId id) {
        CHECK(id == area024);
        ++hooks_fired;
    });
    catalog.BindChapterHook(scena00, [&](entt::registry&, ChapterId id) {
        CHECK(id == scena00);
        ++hooks_fired;
    });
    catalog.BindBossHook(boss001, [&](entt::registry&, BossId id, entt::entity) {
        CHECK(id == boss001);
        ++hooks_fired;
    });
    catalog.BindMagicHook(flare, [&](entt::registry&, MagicId id, entt::entity) {
        CHECK(id == flare);
        ++hooks_fired;
    });

    CHECK(catalog.DispatchAreaEnter(reg, area024) == 1u);
    CHECK(catalog.DispatchChapterStart(reg, scena00) == 1u);
    CHECK(catalog.DispatchBossSpawn(reg, boss001, roster.active_members[0]) == 1u);
    CHECK(catalog.DispatchMagicCast(reg, flare, roster.active_members[0]) == 1u);
    CHECK(hooks_fired == 4u);
}

TEST_CASE("bof3 systems: party change anywhere modes and VFS sprite/palette reload") {
    entt::registry reg;
    PartyRoster roster;

    const entt::entity ryu = SpawnCombatant(reg, BaseAttributes{}, true);
    const entt::entity nina = SpawnCombatant(reg, BaseAttributes{}, true);
    const entt::entity peco = SpawnCombatant(reg, BaseAttributes{}, true);
    reg.emplace<PartyCondition>(ryu, PartyCondition{kStatusNone, 0, 10, 100, true});
    reg.emplace<PartyCondition>(nina, PartyCondition{kStatusNone, 0, 10, 100, true});
    reg.emplace<PartyCondition>(peco, PartyCondition{kStatusNone, 0, 10, 100, false});

    REQUIRE(AddPartyMember(roster, ryu, true));
    REQUIRE(AddPartyMember(roster, nina, false));
    REQUIRE(AddPartyMember(roster, peco, false));

    // Off rejects all swaps.
    CHECK_FALSE(CanSwapPartyMember(reg, roster, nina, PartyChangeMode::Off));
    CHECK_FALSE(CanSwapPartyMember(reg, roster, peco, PartyChangeMode::Off));
    CHECK_FALSE(SwapPartyMemberAnywhere(reg, roster, ryu, nina, PartyChangeMode::Off));

    // AnywhereJoined accepts joined reserve members and rejects unjoined ones.
    CHECK(CanSwapPartyMember(reg, roster, nina, PartyChangeMode::AnywhereJoined));
    CHECK_FALSE(CanSwapPartyMember(reg, roster, peco, PartyChangeMode::AnywhereJoined));
    CHECK_FALSE(SwapPartyMemberAnywhere(reg, roster, ryu, peco, PartyChangeMode::AnywhereJoined));

    // Build an in-memory VFS with Nina's sprite and palette only (no peco palette).
    auto mount = io::MakeMemoryMount({
        {"sprites/nina.bin", {std::byte{0x01}}},
        {"palettes/nina.pal", {std::byte{0x02}}},
        {"sprites/peco.bin", {std::byte{0x03}}},
    });
    REQUIRE(mount.has_value());
    io::Vfs vfs;
    vfs.Add(*mount);

    PartySwapSpriteReload nina_reload{};
    nina_reload.sprite_vfs_path = "sprites/nina.bin";
    nina_reload.palette_vfs_path = "palettes/nina.pal";
    REQUIRE(SwapPartyMemberAnywhere(reg, roster, ryu, nina, PartyChangeMode::AnywhereJoined, &nina_reload, &vfs));
    CHECK(roster.leader == nina);
    CHECK(nina_reload.member == nina);
    CHECK(nina_reload.sprite_loaded);
    CHECK(nina_reload.palette_loaded);

    // AnywhereAll allows unjoined reserve members, marks joined=true, and reports VFS reload status.
    CHECK(CanSwapPartyMember(reg, roster, peco, PartyChangeMode::AnywhereAll));
    PartySwapSpriteReload peco_reload{};
    peco_reload.sprite_vfs_path = "sprites/peco.bin";
    peco_reload.palette_vfs_path = "palettes/missing.pal";
    REQUIRE(SwapPartyMemberAnywhere(reg, roster, nina, peco, PartyChangeMode::AnywhereAll, &peco_reload, &vfs));
    CHECK(roster.leader == peco);
    CHECK(reg.get<PartyCondition>(peco).joined);
    CHECK(peco_reload.member == peco);
    CHECK(peco_reload.sprite_loaded);
    CHECK_FALSE(peco_reload.palette_loaded);
}

} // namespace
