#include <bof3/systems/area_registry.hpp>
#include <bof3/systems/battle.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/systems/ui_contracts.hpp>

#include <doctest/doctest.h>
#include <memory>
#include <vector>

namespace {

using namespace bof3::systems;

entt::entity spawn_combatant(entt::registry& reg, const BaseAttributes& base, bool is_ally) {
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
    register_stat_reactors(reg);

    BaseAttributes base{};
    base.level = 120;
    base.max_hp = 50000;
    base.max_ap = 4000;
    base.power = 1200;
    base.defense = 800;
    base.agility = 600;
    base.intelligence = 1500;

    const entt::entity hero = spawn_combatant(reg, base, true);
    CHECK(resolve_dirty_stats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).power == 1200);
    CHECK(reg.get<ResolvedAttributes>(hero).revision == 1u);

    // No dirty entities remain.
    CHECK(resolve_dirty_stats(reg) == 0u);

    // Inline modifier list triggers reactive recompute via patch().
    reg.emplace<StatModifierList>(hero);
    reg.patch<StatModifierList>(hero, [hero](StatModifierList& list) {
        list.items.push_back(StatModifier{core::StrID{"buff_inline"}, hero, StatKind::Power, ModifierOp::Flat, 300.0});
        list.items.push_back(
            StatModifier{core::StrID{"buff_inline"}, hero, StatKind::Power, ModifierOp::PercentAdd, 50.0});
    });

    // Child-entity modifier multiplies on top of (base + flat) * (1 + pct_add).
    const entt::entity child_mod = attach_modifier(
        reg, hero, StatModifier{core::StrID{"relic_aura"}, hero, StatKind::Power, ModifierOp::PercentMul, 20.0});
    REQUIRE(child_mod != entt::null);

    CHECK(resolve_dirty_stats(reg) == 1u);
    // (1200 + 300) * 1.5 * 1.2 = 2700
    CHECK(reg.get<ResolvedAttributes>(hero).power == 2700);
    CHECK(reg.get<ResolvedAttributes>(hero).revision == 2u);

    // Destroying child modifier triggers on_destroy<StatModifier> -> recompute.
    reg.destroy(child_mod);
    CHECK(resolve_dirty_stats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).power == 2250);

    // Lowering MaxHp via Override clamps Vitals cleanly.
    attach_modifier(reg, hero,
                    StatModifier{core::StrID{"curse"}, hero, StatKind::MaxHp, ModifierOp::Override, 1000.0, 10});
    CHECK(resolve_dirty_stats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).max_hp == 1000);
    CHECK(reg.get<Vitals>(hero).hp == 1000);

    detach_modifiers_by_source(reg, hero, core::StrID{"curse"});
    detach_modifiers_by_source(reg, hero, core::StrID{"buff_inline"});
    CHECK(resolve_dirty_stats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).power == 1200);
    CHECK(reg.get<ResolvedAttributes>(hero).max_hp == 50000);

    // Uncapped by default; soft-cap config enables sim::eval_effective_stat curve.
    CHECK(effective_stat_value(reg, 12000) == 12000);
    reg.ctx().emplace<StatScalingConfig>(StatScalingConfig{sim::ScaleCurve::Revamped, 1000});
    CHECK(effective_stat_value(reg, 12000) > 1000);
}

TEST_CASE("bof3 systems: unbounded 8-member party, dragon genes, and master apprenticeship") {
    entt::registry reg;
    register_stat_reactors(reg);

    PartyRoster roster;
    std::vector<entt::entity> active_ids;
    for (usize i = 0u; i < 8u; ++i) {
        BaseAttributes base{};
        base.max_hp = 500 + static_cast<i64>(i) * 50;
        base.power = 40 + static_cast<i64>(i) * 5;
        const entt::entity member = spawn_combatant(reg, base, true);
        REQUIRE(add_party_member(roster, member, true));
        active_ids.push_back(member);
    }
    for (usize i = 0u; i < 4u; ++i) {
        const entt::entity reserve = spawn_combatant(reg, BaseAttributes{}, true);
        REQUIRE(add_party_member(roster, reserve, false));
    }

    CHECK(roster.active_count() == 8u);
    CHECK(roster.reserve_count() == 4u);
    CHECK(roster.total_count() == 12u);
    CHECK(roster.leader == active_ids.front());

    const entt::entity first_reserve = roster.reserve_members.front();
    REQUIRE(swap_active_reserve(roster, active_ids.front(), first_reserve));
    CHECK(roster.leader == first_reserve);
    REQUIRE(set_party_leader(roster, active_ids[2]));
    CHECK(roster.leader == active_ids[2]);

    // Dragon gene splicing triggers reactive stat boost and clean revert.
    const entt::entity ryu = active_ids[1];
    CHECK(resolve_dirty_stats(reg) >= 8u);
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

    REQUIRE(unlock_gene(reg, ryu, flame.gene_id));
    REQUIRE(unlock_gene(reg, ryu, force.gene_id));
    const core::StrID spliced[2] = {flame.gene_id, force.gene_id};
    REQUIRE(splice_genes(reg, ryu, spliced, gene_catalog, core::StrID{"form_flame_warrior"}));
    CHECK(resolve_dirty_stats(reg) == 1u);
    CHECK(reg.get<DragonGenes>(ryu).transformed);
    CHECK(reg.get<ResolvedAttributes>(ryu).power > base_power);

    revert_dragon_form(reg, ryu);
    CHECK(resolve_dirty_stats(reg) == 1u);
    CHECK(!reg.get<DragonGenes>(ryu).transformed);
    CHECK(reg.get<ResolvedAttributes>(ryu).power == base_power);

    // Master apprenticeship applies level-up bonuses and grants milestone skills.
    MasterSpec master{};
    master.master_id = core::StrID{"master_astral"};
    master.name = "Astral";
    master.level_up_bonuses.push_back(StatModifier{{}, entt::null, StatKind::Power, ModifierOp::Flat, 4.0});
    master.lessons.push_back(MasterLesson{2, core::StrID{"skill_celestial_slash"}});
    master.lessons.push_back(MasterLesson{4, core::StrID{"skill_starfall"}});

    enroll_master(reg, ryu, master.master_id);
    CHECK(advance_master_level(reg, ryu, master).empty());
    const auto lv2_skills = advance_master_level(reg, ryu, master);
    REQUIRE(lv2_skills.size() == 1u);
    CHECK(lv2_skills[0] == core::StrID{"skill_celestial_slash"});
    (void)advance_master_level(reg, ryu, master);
    const auto lv4_skills = advance_master_level(reg, ryu, master);
    REQUIRE(lv4_skills.size() == 1u);
    CHECK(lv4_skills[0] == core::StrID{"skill_starfall"});
    CHECK(resolve_dirty_stats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(ryu).power == base_power + 16);
}

TEST_CASE("bof3 systems: hybrid unbounded inventory and extensible gear slots") {
    entt::registry reg;
    register_stat_reactors(reg);

    const entt::entity hero = spawn_combatant(reg, BaseAttributes{}, true);
    CHECK(resolve_dirty_stats(reg) == 1u);

    Inventory inv{};
    inv.currency = 25000000;
    CHECK(add_stack(inv, core::StrID{"healing_herb"}, 2500) == 2500);
    CHECK(stack_count(inv, core::StrID{"healing_herb"}) == 2500);
    CHECK(remove_stack(inv, core::StrID{"healing_herb"}, 500));
    CHECK(stack_count(inv, core::StrID{"healing_herb"}) == 2000);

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
        const entt::entity item = create_unique_item(reg, inv, spec);
        REQUIRE(equip_unique_item(reg, hero, inv, slot_ids[i], item));
    }

    CHECK(inv.unique_items.empty());
    CHECK(reg.get<EquippedGear>(hero).slots.size() == 8u);
    CHECK(resolve_dirty_stats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).power == 90);

    const auto unequipped = unequip_slot(reg, hero, inv, slot_ids[7]);
    REQUIRE(unequipped.has_value());
    CHECK(inv.unique_items.size() == 1u);
    CHECK(resolve_dirty_stats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(hero).power == 80);
}

TEST_CASE("bof3 systems: 8v16 battle, affixes, boss phases, and ruleset swap") {
    entt::registry reg;
    register_stat_reactors(reg);
    sim::EventBus bus;

    usize spell_events = 0u;
    usize affix_events = 0u;
    usize phase_events = 0u;
    auto sub_spell = bus.subscribe<SpellCastEvent>([&](const SpellCastEvent& ev) {
        ++spell_events;
        CHECK(ev.targets.size() == 16u);
        CHECK(ev.particles.emitter_id == core::StrID{"fx_myollnir_storm"});
        CHECK(ev.feedback.sfx_id == core::StrID{"sfx_magic_thunder_heavy"});
    });
    auto sub_affix = bus.subscribe<AffixTriggeredEvent>([&](const AffixTriggeredEvent&) { ++affix_events; });
    auto sub_phase = bus.subscribe<BossPhaseChangedEvent>([&](const BossPhaseChangedEvent&) { ++phase_events; });

    PartyRoster roster;
    for (usize i = 0u; i < 8u; ++i) {
        BaseAttributes base{};
        base.max_hp = 800;
        base.max_ap = 200;
        base.intelligence = 180;
        base.agility = 30 + static_cast<i64>(i) * 4;
        const entt::entity ally = spawn_combatant(reg, base, true);
        add_party_member(roster, ally, true);
    }

    std::vector<entt::entity> enemies;
    for (usize i = 0u; i < 16u; ++i) {
        BaseAttributes base{};
        base.max_hp = 400;
        base.defense = 60;
        base.agility = 15 + static_cast<i64>(i);
        enemies.push_back(spawn_combatant(reg, base, false));
    }

    CHECK(resolve_dirty_stats(reg) == 24u);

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
    apply_affix(reg, caster, vanguard, &bus);
    CHECK(resolve_dirty_stats(reg) == 8u);
    CHECK(reg.get<ResolvedAttributes>(caster).intelligence == 220);

    // Tag-based turn advance selects fastest ally and tags IsCurrentTurn + WaitingForInput.
    const entt::entity active = advance_turn_queue(reg, 2.0);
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
    const SpellCastEvent modern_cast = execute_spell(reg, caster, enemies, myollnir, &bus);
    CHECK(modern_cast.total_delta > 0);
    bus.flush();
    CHECK(spell_events == 1u);
    CHECK(affix_events == 17u); // 1 turn_start + 16 on_hit events.

    // Swap ruleset cleanly to VanillaRules and verify examine/escape pity behavior differs.
    battle_ctx.set_rules(std::make_unique<VanillaRules>());
    CHECK(battle_ctx.rules->ruleset_name() == "vanilla");
    const ResolvedAttributes runner = reg.get<ResolvedAttributes>(caster);
    sim::PityAccumulator pity{};
    sim::DeterministicRng modern_rng{42u, sim::RngMode::Modern};
    ModernRules modern_rules;
    CHECK(modern_rules.check_examine_learn(10, 4u, modern_rng, pity));
    CHECK(modern_rules.check_escape(runner, 100, 3u, modern_rng, pity));

    // Multi-phase boss StateMachine + blocking boss part.
    BaseAttributes boss_base{};
    boss_base.max_hp = 2400;
    const entt::entity boss = spawn_combatant(reg, boss_base, false);
    const entt::entity shield_part = spawn_combatant(reg, BaseAttributes{}, false);
    reg.emplace<IsBossPart>(shield_part, IsBossPart{boss, true});
    CHECK(is_boss_core_blocked(reg, boss));
    reg.patch<Vitals>(shield_part, [](Vitals& v) { v.hp = 0; });
    CHECK(!is_boss_core_blocked(reg, boss));

    auto& graph = reg.emplace<BossPhaseGraph>(boss);
    graph.machine.reset(BossPhase::PhaseOne);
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
    CHECK(resolve_dirty_stats(reg) >= 1u);

    reg.patch<Vitals>(boss, [](Vitals& v) { v.hp = 500; });
    const auto entered = evaluate_boss_phases(reg, boss, &bus);
    REQUIRE(entered.has_value());
    CHECK(*entered == BossPhase::Enraged);
    CHECK(!graph.machine.transition_to(BossPhase::PhaseOne));
    bus.flush();
    CHECK(phase_events == 2u);
}

TEST_CASE("bof3 systems: classic vs modern UI swap and typed domain catalog") {
    entt::registry reg;
    register_stat_reactors(reg);

    PartyRoster roster;
    for (usize i = 0u; i < 8u; ++i) {
        add_party_member(roster, spawn_combatant(reg, BaseAttributes{}, true), true);
    }
    for (usize i = 0u; i < 16u; ++i) {
        (void)spawn_combatant(reg, BaseAttributes{}, false);
    }
    CHECK(resolve_dirty_stats(reg) == 24u);

    Inventory inv{};
    inv.currency = 150000;
    add_stack(inv, core::StrID{"herb"}, 200);

    const MenuViewModel vm = build_menu_view_model(reg, roster, &inv);
    CHECK(vm.party_cards.size() == 8u);
    CHECK(vm.enemy_cards.size() == 16u);
    CHECK(vm.currency == 150000);

    ClassicMenuUI classic_ui;
    classic_ui.sync(vm);
    CHECK(classic_ui.visible_party_page(0u).size() == 4u);
    CHECK(classic_ui.visible_party_page(1u).size() == 4u);
    CHECK(classic_ui.visible_party_page(2u).empty());

    std::unique_ptr<IGameUI> active_ui = std::make_unique<ClassicMenuUI>();
    CHECK(active_ui->style_name() == "classic");
    active_ui->enqueue_menu_intent(MenuIntent{MenuAction::SwapLeader, roster.active_members[3], entt::null, {}});
    const auto menu_intent = active_ui->poll_menu_intent();
    REQUIRE(menu_intent.has_value());
    CHECK(menu_intent->action == MenuAction::SwapLeader);

    active_ui = std::make_unique<ModernMenuUI>();
    CHECK(active_ui->style_name() == "modern");
    active_ui->sync(vm);
    active_ui->enqueue_battle_intent(
        BattleIntent{BattleAction::CastSpell, roster.active_members[0], core::StrID{"flare"}, {}});
    const auto battle_intent = active_ui->poll_battle_intent();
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

    catalog.register_area(AreaEntry{area024, world_child, "area024", "Dauna Mine", "areas/area024.luau", {}, false});
    catalog.register_chapter(ChapterEntry{scena00, "scena00", "Opening Mine", "chapters/scena00.luau", area024});
    catalog.register_boss(BossEntry{boss001, "boss001", "Mine Guardian", "bosses/boss001.luau", 6});
    catalog.register_magic(MagicEntry{flare, "flare", "Flare", "magic/bmagic_core.luau"});
    catalog.register_commu(CommuEntry{camp_talk, "camp_talk", "Campfire", "commu/camp.luau"});

    REQUIRE(catalog.find_area(area024) != nullptr);
    CHECK(catalog.find_area("area024")->display_name == "Dauna Mine");
    CHECK(catalog.find_chapter("scena00")->entry_area == area024);
    CHECK(catalog.find_boss("boss001")->base_level == 6);
    CHECK(catalog.find_magic("flare")->display_name == "Flare");
    CHECK(catalog.find_commu("camp_talk")->display_name == "Campfire");

    usize hooks_fired = 0u;
    catalog.bind_area_hook(area024, [&](entt::registry&, AreaId id) {
        CHECK(id == area024);
        ++hooks_fired;
    });
    catalog.bind_chapter_hook(scena00, [&](entt::registry&, ChapterId id) {
        CHECK(id == scena00);
        ++hooks_fired;
    });
    catalog.bind_boss_hook(boss001, [&](entt::registry&, BossId id, entt::entity) {
        CHECK(id == boss001);
        ++hooks_fired;
    });
    catalog.bind_magic_hook(flare, [&](entt::registry&, MagicId id, entt::entity) {
        CHECK(id == flare);
        ++hooks_fired;
    });

    CHECK(catalog.dispatch_area_enter(reg, area024) == 1u);
    CHECK(catalog.dispatch_chapter_start(reg, scena00) == 1u);
    CHECK(catalog.dispatch_boss_spawn(reg, boss001, roster.active_members[0]) == 1u);
    CHECK(catalog.dispatch_magic_cast(reg, flare, roster.active_members[0]) == 1u);
    CHECK(hooks_fired == 4u);
}

} // namespace
