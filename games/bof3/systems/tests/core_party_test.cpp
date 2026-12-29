#include <bof3/extras/enhanced_settings.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/enemy_action_director.hpp>
#include <bof3/systems/battle/selection.hpp>
#include <bof3/systems/core/area_cache.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/dispatch_table.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/core/flag_bits.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/play_clock.hpp>
#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/core/setup_script.hpp>
#include <bof3/systems/core/tick_cadence.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/fishing_controller.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/equipment.hpp>
#include <bof3/systems/party/growth_table.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/progression.hpp>
#include <bof3/systems/world/map_controller.hpp>
#include <engine/sim/luau_host.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace ::core;
using ::core::literals::operator""_id;
using namespace bof3;
using namespace bof3::core;
using namespace bof3::party;

TEST_CASE("Core utilities: PrecisionPolicy, TickCadence, GameRand, FlagBank, PlayClock, AreaCache, CatalogView") {
    const PrecisionPolicy retail{};
    const PrecisionPolicy modern{QuantizationMode::ModernContinuous};
    const Coord c = Coord::FromFloat(3.5f);
    const f32 tiny = 1.0f + (1.0f / 262144.0f);
    CHECK((retail.IsRetailParity() && c.raw == (3 * kCoordOne) + (kCoordOne / 2) &&
           c.ToFloat() == doctest::Approx(3.5f) && c.FloorInt() == 3 && retail.QuantizeCoord(tiny) == 1.0f &&
           modern.QuantizeCoord(tiny) == tiny));
    CHECK((Angle12::FromDegrees(90.0f).raw == 1024u && Angle12::FromRaw(4096 + 512).raw == 512u &&
           Angle12::FromRaw(-1).raw == 4095u && QuantizationModeName(QuantizationMode::RetailParity) == "retail" &&
           QuantizationModeName(QuantizationMode::ModernContinuous) == "modern" &&
           ParseQuantizationMode("retail") == QuantizationMode::RetailParity &&
           ParseQuantizationMode("modern") == QuantizationMode::ModernContinuous &&
           !ParseQuantizationMode("invalid").has_value() &&
           PrecisionPolicy::Modern().QuantizeCoordF64(123456.789123) == 123456.789123 &&
           PrecisionPolicy::Modern().QuantizeAngleRadF64(0.123456789) == 0.123456789));

    TickCadence cad{};
    CHECK((cad.Mode() == TickMode::Gameplay30Hz && cad.TargetHz() == 30u && cad.VsyncInterval() == 2u &&
           cad.FixedDt() == doctest::Approx(1.0 / 30.0) && cad.Accumulate(1.0 / 60.0).steps == 0u &&
           cad.Accumulate(1.0 / 60.0).steps == 1u && cad.TotalTicks() == 1u));
    cad.SetMode(TickMode::MovieOrFade60Hz);
    CHECK((cad.TargetHz() == 60u && cad.VsyncInterval() == 0u && cad.Accumulate(1.0 / 60.0).steps == 1u));

    CHECK((RngPolicyFromConfig(0u) == RngPolicy::RetailClassic && SimRngModeFromConfig(0u) == sim::RngMode::Original &&
           SimRngModeFromConfig(1u) == sim::RngMode::Modern));
    GameRand rng{0x12345678u};
    u32 ref = 0x12345678u;
    for (i32 i = 0; i < 16; ++i) {
        ref = (ref * 0x41C64E6Du) + 0x3039u;
        CHECK((rng.Next15() == ((ref >> 16u) & 0x7FFFu) && rng.RawSeed() == ref));
    }
    const auto snap = rng.SaveState();
    const u32 da = rng.NextU32();
    const u32 db = rng.Range(10u, 99u);
    rng.RestoreState(snap);
    CHECK((rng.NextU32() == da && rng.Range(10u, 99u) == db));

    FlagBank bank;
    FlagBank copy;
    bank.Set(5u);
    bank.Set(130u);
    bank.Clear(5u);
    bank.SetVar(3u, 42);
    CHECK((!bank.Test(5u) && bank.Test(130u) && bank.IncVar(3u, 8) == 50));
    copy.LoadWords(bank.Words());
    copy.LoadVars(bank.Vars());
    CHECK(copy == bank);

    PlayClock::State clk{.celerity_timer = {0u, 0u, 1u, 0u}};
    CHECK(PlayClock::Step(clk, PlayClock::Phase::SceneCamera) == clk);
    for (u32 i = 0u; i < 30u; ++i) clk = PlayClock::Step(clk, PlayClock::Phase::Playing);
    CHECK((clk.play_clock == PlayClock::Time{0u, 0u, 1u, 0u} && clk.celerity_timer == PlayClock::Time{0u, 0u, 0u, 0u}));

    // AreaCache spawn resolution + byte-budget eviction + CatalogView queries.
    FieldMap area{};
    area.area_id = "area024";
    area.width = 32u;
    area.height = 32u;
    area.cell_flags.assign(1024u, CellFlags::Blocked);
    Placement ent{};
    ent.kind = PlacementKind::Entrance;
    ent.position = Vec2{7.25f, 11.5f};
    ent.direction = 3u;
    area.placements.push_back(ent);
    const auto sp1 = AreaCache::ResolveRetailSpawn(area);
    const auto sp2 = AreaCache::ResolveRetailSpawn(area, Vec2{2.0f, 3.0f});
    CHECK((sp1.from_entrance && !sp1.from_explicit && sp1.xz.x == doctest::Approx(7.25f) && sp1.direction == 3u &&
           sp2.from_explicit && sp2.xz.x == doctest::Approx(2.0f)));

    GameContent content{};
    sim::PrototypeRecord gr{};
    gr.category = "growth";
    gr.id = "ryu_2";
    gr.numbers["exp"] = 35.0;
    gr.numbers["hp"] = 12.0;
    content.Catalog().Upsert(gr);
    content.items.push_back(
        Item{.name = "Broad Sword", .id = 10u, .category = 1u, .price = 200, .pwr = 14, .def = 0, .agl = 0});
    const CatalogView view{content};
    const auto* row = view.FindGrowthRow("ryu", 2);
    CHECK((view.HasContent() && row && CatalogView::ReadI64(*row, "exp") == 35 && view.FindItem(10u)->pwr == 14));

    for (u32 i = 0u; i < 2u; ++i) {
        FieldMap a{};
        a.area_id = i == 0u ? "area_a" : "area_b";
        a.grid.assign(256u, 1u);
        a.cell_codes.assign(256u, 0u);
        a.corner_heights.assign(256u, {0, 0, 0, 0});
        AreaModel m{};
        m.quads.resize(64u);
        a.models.push_back(std::move(m));
        Placement p{};
        p.image.rgba.assign(1024u, byte{1});
        p.opened.rgba.assign(512u, byte{2});
        a.placements.push_back(std::move(p));
        sim::RenderImage mt{};
        mt.rgba.assign(512u, byte{3});
        a.model_textures.push_back(std::move(mt));
        content.areas.push_back(std::move(a));
    }
    AreaCache cache{32u, 16u * 1024u};
    CHECK((cache.GetOrLoad(content, 0u) != nullptr && cache.LoadedCount() == 1u &&
           cache.GetOrLoad(content, 1u) != nullptr && cache.Find(0u) == nullptr && cache.Find(1u) != nullptr));
}

TEST_CASE("Party systems: CharacterProgression, Equipment, 17 Masters, GrowthService, and DragonCatalog") {
    PartyRoster roster;
    const CharacterId ryu = roster.CreateCharacter();
    const CharacterId nina = roster.CreateCharacter();
    auto& prog = roster.Find(ryu)->progression;
    CHECK((prog.AddAbility(170u) && prog.AddEnemySkill(44u) && prog.TotalSkillCount() == 2u));
    u32 ink = 2u;
    const auto xfer = TransferSkillNote(roster, ryu, nina, 44u, ink);
    CHECK((xfer.transferred && xfer.was_enemy_skill && xfer.remaining_ink == 1u && !prog.HasAnySkill(44u) &&
           roster.Find(nina)->progression.HasEnemySkill(44u)));

    // 6-slot equipment + eligibility + stat totals.
    GameContent eq_content{};
    eq_content.items = {
        Item{.name = "Iron Sword",
             .id = 1u,
             .category = 1u,
             .price = 100,
             .pwr = 15,
             .def = 0,
             .agl = 0,
             .slot = static_cast<u32>(EquipSlot::Weapon),
             .eligible = 1u},
        Item{.name = "Buckler",
             .id = 2u,
             .category = 2u,
             .price = 80,
             .pwr = 0,
             .def = 8,
             .agl = -1,
             .slot = static_cast<u32>(EquipSlot::Shield),
             .eligible = 1u},
        Item{.name = "Bandana",
             .id = 3u,
             .category = 2u,
             .price = 60,
             .pwr = 0,
             .def = 4,
             .agl = 2,
             .slot = static_cast<u32>(EquipSlot::Helm),
             .eligible = 1u},
        Item{.name = "Leather Armor",
             .id = 4u,
             .category = 2u,
             .price = 150,
             .pwr = 0,
             .def = 12,
             .agl = 0,
             .slot = static_cast<u32>(EquipSlot::Armor),
             .eligible = 1u},
        Item{.name = "Ring of Fire",
             .id = 5u,
             .category = 3u,
             .price = 300,
             .pwr = 3,
             .def = 2,
             .agl = 1,
             .slot = static_cast<u32>(EquipSlot::Acc1),
             .eligible = 3u,
             .intl = 5},
        Item{.name = "Speed Boots",
             .id = 6u,
             .category = 3u,
             .price = 400,
             .pwr = 0,
             .def = 1,
             .agl = 10,
             .slot = static_cast<u32>(EquipSlot::Acc1),
             .eligible = 3u},
    };
    const CatalogView eq_view{eq_content};
    CHECK_FALSE(EquipItem(roster, ryu, eq_view, EquipSlot::Weapon, 1u, 2u).has_value());
    for (u32 s = 0u; s < 6u; ++s)
        REQUIRE(EquipItem(roster, ryu, eq_view, static_cast<EquipSlot>(s), s + 1u, 1u).has_value());
    const auto tot = ComputeEquipTotals(eq_view, roster.Find(ryu)->equipment);
    CHECK((tot.power == 18 && tot.defense == 27 && tot.agility == 12 && tot.intelligence == 5));
    CHECK((UnequipItem(roster, ryu, EquipSlot::Weapon) == 1u &&
           roster.Find(ryu)->equipment.Get(EquipSlot::Weapon) == kEmptyEquipItemId));

    // All 17 Masters + Bais/Lang/Lee/Wynn special rewards.
    const MasterRoster masters{};
    CHECK((masters.All().size() == 17u && masters.Get(MasterId::Bunyan).milestone_count == 4u &&
           masters.Get(MasterId::Bunyan).milestones[0].skill_id == 170u &&
           masters.Get(MasterId::Bais).special_reward == MasterSpecialRewardKind::UnlockAttackFormation &&
           masters.Get(MasterId::Lang).special_reward == MasterSpecialRewardKind::GrantCupidsLyre &&
           masters.Get(MasterId::Lee).special_reward == MasterSpecialRewardKind::UnlockChainFormation &&
           masters.Get(MasterId::Wynn).special_reward == MasterSpecialRewardKind::UnlockRefugeFormation));
    PartyRoster mrost;
    const CharacterId mryu = mrost.CreateCharacter();
    MasterRoster::Enroll(mrost, mryu, MasterId::Bais);
    for (i32 lvl = 1; lvl <= 12; ++lvl) {
        const auto out = masters.ApplyLevelUp(mrost, mryu);
        CHECK((out.unlocked_skills.empty() &&
               out.unlocked_special_reward ==
                   (lvl == 3 ? MasterSpecialRewardKind::UnlockAttackFormation : MasterSpecialRewardKind::None)));
    }

    // GrowthService 7x99 table + vanilla_caps RulePipeline.
    GameContent gcontent{};
    for (const StrView slug : kPlayableCharacterSlugs)
        for (i64 lvl = 1; lvl <= kRetailMaxLevel; ++lvl) {
            sim::PrototypeRecord rec{};
            rec.category = "growth";
            rec.id = Str{slug} + "_" + std::to_string(lvl);
            rec.numbers = {{"exp", static_cast<f64>(lvl * 100)},
                           {"step", 100.0},
                           {"hp", 10.0},
                           {"ap", 3.0},
                           {"pwr", 2.0},
                           {"def", 2.0},
                           {"agl", 1.0},
                           {"intel", 1.0}};
            if (lvl == 3) rec.numbers["skill_0"] = 55.0;
            gcontent.Catalog().Upsert(rec);
        }
    const CatalogView gview{gcontent};
    const MasterRoster gmasters{gview};
    const GrowthService growth{&gmasters};
    PartyRoster grost;
    const CharacterId gryu = grost.CreateCharacter();
    MasterRoster::Enroll(grost, gryu, MasterId::Bunyan);
    const auto sum = growth.GrantExp(grost, gview, gryu, "ryu", 350);
    const auto& gprog = grost.Find(gryu)->progression;
    CHECK((sum.new_level == 3 && sum.levels_gained == 2 && gprog.exp_to_next == 50 && gprog.HasAbility(55u) &&
           gprog.HasAbility(170u)));
    sim::RulePipelineRegistry rules;
    FrameArena arena;
    RegisterArenaRulePipelines(rules);
    rules.GetOrCreate<ArenaRuleContext>("bof3.stat_clamp_level"_id)
        .AddRule("cap99"_id, sim::RuleStage::After, 100,
                 [](ArenaRuleContext& c, bool&) { c.value = std::min(c.value, 99.0); });
    CHECK(growth.GrantExp(grost, gview, gryu, "ryu", 1'000'000, &rules, &arena).new_level == 99);

    // DragonCatalog hydration, splices, transform, and AP upkeep.
    GameContent dcontent{};
    sim::PrototypeRecord inf_r{};
    inf_r.category = "dragon_gene";
    inf_r.id = "infinity";
    inf_r.strings["name"] = "Infinity";
    inf_r.numbers["ap_cost"] = 40.0;
    sim::PrototypeRecord kai_r{};
    kai_r.category = "dragon_splice";
    kai_r.id = "kaiser_controlled";
    kai_r.strings["name"] = "Kaiser";
    dcontent.Catalog().Upsert(inf_r);
    dcontent.Catalog().Upsert(kai_r);
    const DragonCatalog dragons{CatalogView{dcontent}};
    CHECK((dragons.Genes().size() == 18u && dragons.Splices().size() == 25u &&
           dragons.Gene(GeneId::Infinity).name == "Infinity"));
    const std::array<GeneId, 3> kgenes{GeneId::Infinity, GeneId::Trance, GeneId::Radiance};
    const auto tk = dragons.ResolveSplice(kgenes);
    CHECK((tk.form == DragonSpliceId::TrueKaiser && tk.is_kaiser && tk.controlled && !tk.berserk &&
           tk.total_ap_cost == 53u));
    CHECK((dragons.ResolveSplice(std::array{GeneId::Infinity}).form == DragonSpliceId::BerserkKaiser &&
           dragons.ResolveSplice(std::array{GeneId::Shadow, GeneId::Trance}).form == DragonSpliceId::Tiamat &&
           dragons.ResolveSplice(std::array{GeneId::Force}).form == DragonSpliceId::Warrior));
    PartyRoster drost;
    Character init{};
    init.base = {.max_hp = 200, .max_ap = 100, .power = 50, .defense = 40, .agility = 30, .intelligence = 20};
    const CharacterId dryu = drost.CreateCharacter(std::move(init));
    (void)dragons.Transform(drost, dryu, kgenes);
    CHECK((drost.Find(dryu)->base.max_hp == 600 && drost.Find(dryu)->base.power == 125));
    i64 ap = 60;
    CHECK((DragonCatalog::StepUpkeep(drost, dryu, ap).drained && ap == 7 &&
           DragonCatalog::StepUpkeep(drost, dryu, ap).reverted && drost.Find(dryu)->base.max_hp == 200));
}

TEST_CASE("BattleSelection slot bounds and WorldMapController vehicle navigability") {
    BattleSelection sel{};
    std::array<BattleSelection::Combatant, 4> party{
        {{true, 0u, 0u, 10u}, {true, 0u, 0u, 25u}, {true, 0u, 0u, 15u}, {false, BattleSelection::kStatusKo, 0u, 99u}}};
    std::array<BattleSelection::Combatant, 2> enemies{{{true, 0u, 0u, 50u}, {true, 0u, 0u, 40u}}};
    const BattleSelection::State st{.party = party, .enemies = enemies};
    std::array<u8, 4> ord{};
    CHECK((sel.build_command_order(st, ord, sel) == 3u && ord[0] == 1u && ord[1] == 2u && ord[2] == 0u &&
           ord[3] == BattleSelection::kNone));
    const std::array<u8, 2> bad_ord{3u, 0u};
    CHECK((!sel.next_command_member(st, bad_ord, 0u, 0u).finished &&
           sel.next_command_member(st, bad_ord, 0u, 0u).member == 0u && sel.target_prev(st, 200u, sel) == 4u));

    FieldMap map{};
    map.width = 16u;
    map.height = 16u;
    map.corner_heights.assign(256u, {0.5f, 0.5f, 0.5f, 0.5f});
    map.cell_flags.assign(256u, CellFlags::None);
    for (u32 z = 0u; z < 16u; ++z)
        for (u32 x = 0u; x < 8u; ++x) {
            map.corner_heights[z * 16u + x] = {0, 0, 0, 0};
            map.cell_flags[z * 16u + x] = CellFlags::Blocked;
        }
    map.corner_heights[8u * 16u + 12u] = {2, 2, 2, 2};
    map.cell_flags[8u * 16u + 12u] = CellFlags::Blocked;

    bof3::world::WorldMapController wm{};
    REQUIRE(wm.EnterRegion(16u, &map, nullptr));
    CHECK((wm.IsTilePassable({9.5f, 8.5f}, bof3::world::WorldVehicle::Walk) &&
           !wm.IsTilePassable({4.5f, 8.5f}, bof3::world::WorldVehicle::Walk) &&
           !wm.IsTilePassable({12.5f, 8.5f}, bof3::world::WorldVehicle::Walk) &&
           wm.IsTilePassable({12.5f, 8.5f}, bof3::world::WorldVehicle::Air)));
    for (auto ship : {bof3::world::WorldVehicle::Ship, bof3::world::WorldVehicle::BlackShip})
        CHECK((wm.IsTilePassable({4.5f, 8.5f}, ship) && !wm.IsTilePassable({9.5f, 8.5f}, ship) &&
               !wm.IsTilePassable({12.5f, 8.5f}, ship)));
    wm.SetVehicle(bof3::world::WorldVehicle::Ship);
    wm.SetPosition({6.5f, 8.5f});
    (void)wm.Step({.move_x = 1.0f, .encounter_rate_scale = 0.0f}, 0.1);
    CHECK(wm.LeaderPosition().x == doctest::Approx(7.5f));
    (void)wm.Step({.move_x = 1.0f, .encounter_rate_scale = 0.0f}, 0.1);
    CHECK(wm.LeaderPosition().x == doctest::Approx(7.5f));

    FieldMap sea{};
    sea.width = 16u;
    sea.height = 16u;
    sea.corner_heights.assign(256u, {0, 0, 0, 0});
    sea.cell_flags.assign(256u, CellFlags::None);
    sea.cell_flags[4u * 16u + 4u] = CellFlags::Blocked;
    sea.corner_heights[6u * 16u + 6u] = {0.8f, 0.8f, 0.8f, 0.8f};
    REQUIRE(wm.EnterRegion(104u, &sea, nullptr));
    CHECK((wm.IsTilePassable({2.5f, 2.5f}, bof3::world::WorldVehicle::BlackShip) &&
           !wm.IsTilePassable({4.5f, 4.5f}, bof3::world::WorldVehicle::BlackShip) &&
           !wm.IsTilePassable({6.5f, 6.5f}, bof3::world::WorldVehicle::BlackShip)));
}

TEST_CASE("EnemyActionDirector: Off passthrough, presets, degradation, debt, anti-dogpile, filtering, and serde") {
    using bof3::battle::DecideEnemyRoundTickets;
    using bof3::battle::DeserializeTicketState;
    using bof3::battle::EnemyActionRole;
    using bof3::battle::EnemyTicketCandidate;
    using bof3::battle::EnemyTicketConfig;
    using bof3::battle::EnemyTicketDecision;
    using bof3::battle::EnemyTicketPreset;
    using bof3::battle::EnemyTicketState;
    using bof3::battle::ResolveTicketPresetConfig;
    using bof3::battle::SerializeTicketState;

    // Preset config resolution.
    const auto cfg_auto = ResolveTicketPresetConfig(EnemyTicketPreset::Auto);
    const auto cfg_tact = ResolveTicketPresetConfig(EnemyTicketPreset::Tactical);
    const auto cfg_aggr = ResolveTicketPresetConfig(EnemyTicketPreset::Aggressive);
    CHECK((cfg_auto.attackers == 2u && cfg_auto.aoe == 1u && cfg_auto.support == 1u && cfg_auto.defend == 1u));
    CHECK((cfg_tact.attackers == 2u && cfg_tact.aoe == 1u && cfg_tact.support == 2u && cfg_tact.defend == 1u));
    CHECK((cfg_aggr.attackers == 3u && cfg_aggr.aoe == 2u && cfg_aggr.support == 1u && cfg_aggr.defend == 0u));

    const std::array<u32, 3> allies{10u, 20u, 30u};

    // 1. Off preset: exact passthrough with zero state mutation.
    {
        EnemyTicketState state{};
        state.round_index = 4u;
        state.offense_debt = 2;
        state.ally_target_hits[0] = 3u;
        const EnemyTicketState before = state;
        const std::array<EnemyTicketCandidate, 2> cands{{
            {.actor_index = 0u, .preferred_role = EnemyActionRole::Aoe, .preferred_target = 10u},
            {.actor_index = 1u, .preferred_role = EnemyActionRole::Attack, .preferred_target = 10u},
        }};
        std::array<EnemyTicketDecision, 4> out{};
        const usize n = DecideEnemyRoundTickets(ResolveTicketPresetConfig(EnemyTicketPreset::Off), state, cands, allies,
                                                MutSpan{out});
        CHECK((n == 2u && state == before && out[0].assigned_role == EnemyActionRole::Aoe &&
               out[0].assigned_target == 10u && !out[0].modified && out[1].assigned_role == EnemyActionRole::Attack &&
               out[1].assigned_target == 10u && !out[1].modified));
    }

    // 2. Role exhaustion & degradation (AOE -> Attack -> Examine/Defend; Attack -> Support -> Examine -> Defend).
    {
        EnemyTicketState state{};
        EnemyTicketConfig cfg = ResolveTicketPresetConfig(EnemyTicketPreset::Auto);
        cfg.anti_dogpile = false;
        const std::array<EnemyTicketCandidate, 6> cands{{
            {.actor_index = 0u, .preferred_role = EnemyActionRole::Aoe, .preferred_target = 10u, .can_aoe = true},
            {.actor_index = 1u, .preferred_role = EnemyActionRole::Aoe, .preferred_target = 10u, .can_aoe = true},
            {.actor_index = 2u, .preferred_role = EnemyActionRole::Attack, .preferred_target = 10u},
            {.actor_index = 3u,
             .preferred_role = EnemyActionRole::Attack,
             .preferred_target = 10u,
             .can_support = true},
            {.actor_index = 4u,
             .preferred_role = EnemyActionRole::Attack,
             .preferred_target = 10u,
             .can_examine = true},
            {.actor_index = 5u, .preferred_role = EnemyActionRole::Attack, .preferred_target = 10u},
        }};
        std::array<EnemyTicketDecision, 6> out{};
        const usize n = DecideEnemyRoundTickets(cfg, state, cands, allies, MutSpan{out});
        REQUIRE(n == 6u);
        CHECK((out[0].assigned_role == EnemyActionRole::Aoe && !out[0].modified));
        CHECK((out[1].assigned_role == EnemyActionRole::Attack && out[1].modified));
        CHECK((out[2].assigned_role == EnemyActionRole::Attack && !out[2].modified));
        CHECK((out[3].assigned_role == EnemyActionRole::Support && out[3].modified));
        CHECK((out[4].assigned_role == EnemyActionRole::Examine && out[4].modified));
        CHECK((out[5].assigned_role == EnemyActionRole::Defend && out[5].modified));
    }

    // 3. Optional Examine disabled -> degrades to Defend instead of Examine.
    {
        EnemyTicketState state{};
        EnemyTicketConfig cfg{
            .preset = EnemyTicketPreset::Custom,
            .attackers = 0u,
            .aoe = 0u,
            .support = 0u,
            .defend = 1u,
            .anti_dogpile = false,
            .allow_examine = false,
        };
        const std::array<EnemyTicketCandidate, 1> cands{{
            {.actor_index = 0u,
             .preferred_role = EnemyActionRole::Attack,
             .preferred_target = 10u,
             .can_examine = true},
        }};
        std::array<EnemyTicketDecision, 2> out{};
        const usize n = DecideEnemyRoundTickets(cfg, state, cands, allies, MutSpan{out});
        REQUIRE(n == 1u);
        CHECK((out[0].assigned_role == EnemyActionRole::Defend && out[0].modified && state.offense_debt == 1));
    }

    // 4. Offense debt recovery: 0-attacker round increments debt, next round grants +1 attacker and decrements debt.
    {
        EnemyTicketState state{};
        const EnemyTicketConfig cfg{
            .preset = EnemyTicketPreset::Custom,
            .attackers = 0u,
            .aoe = 0u,
            .support = 0u,
            .defend = 2u,
            .anti_dogpile = false,
            .allow_examine = false,
        };
        const std::array<EnemyTicketCandidate, 1> cands{{
            {.actor_index = 0u, .preferred_role = EnemyActionRole::Attack, .preferred_target = 10u},
        }};
        std::array<EnemyTicketDecision, 1> out{};
        REQUIRE(DecideEnemyRoundTickets(cfg, state, cands, allies, MutSpan{out}) == 1u);
        CHECK((out[0].assigned_role == EnemyActionRole::Defend && state.offense_debt == 1 && state.round_index == 1u));
        REQUIRE(DecideEnemyRoundTickets(cfg, state, cands, allies, MutSpan{out}) == 1u);
        CHECK((out[0].assigned_role == EnemyActionRole::Attack && state.offense_debt == 0 && state.round_index == 2u));
    }

    // 5. Anti-dogpile target spreading with preferred_target tie-break, then lowest index.
    {
        EnemyTicketState state{};
        const EnemyTicketConfig cfg = ResolveTicketPresetConfig(EnemyTicketPreset::Aggressive);
        const std::array<EnemyTicketCandidate, 3> cands{{
            {.actor_index = 0u, .preferred_role = EnemyActionRole::Attack, .preferred_target = 20u},
            {.actor_index = 1u, .preferred_role = EnemyActionRole::Attack, .preferred_target = 20u},
            {.actor_index = 2u, .preferred_role = EnemyActionRole::Attack, .preferred_target = 20u},
        }};
        std::array<EnemyTicketDecision, 3> out{};
        REQUIRE(DecideEnemyRoundTickets(cfg, state, cands, allies, MutSpan{out}) == 3u);
        CHECK((out[0].assigned_target == 20u && !out[0].modified));
        CHECK((out[1].assigned_target == 10u && out[1].modified));
        CHECK((out[2].assigned_target == 30u && out[2].modified));
        CHECK((state.ally_target_hits[0] == 1u && state.ally_target_hits[1] == 1u && state.ally_target_hits[2] == 1u));
    }

    // 6. Scripted bypass + confused/charging/dead/inactive filtering.
    {
        EnemyTicketState state{};
        const EnemyTicketConfig cfg{
            .preset = EnemyTicketPreset::Custom,
            .attackers = 1u,
            .aoe = 0u,
            .support = 0u,
            .defend = 1u,
            .anti_dogpile = true,
            .allow_examine = true,
        };
        const std::array<EnemyTicketCandidate, 6> cands{{
            {.actor_index = 0u, .preferred_role = EnemyActionRole::Attack, .active = false},
            {.actor_index = 1u, .preferred_role = EnemyActionRole::Attack, .alive = false},
            {.actor_index = 2u, .preferred_role = EnemyActionRole::Attack, .confused = true},
            {.actor_index = 3u, .preferred_role = EnemyActionRole::Attack, .charging = true},
            {.actor_index = 4u, .preferred_role = EnemyActionRole::Aoe, .preferred_target = 30u, .scripted = true},
            {.actor_index = 5u, .preferred_role = EnemyActionRole::Attack, .preferred_target = 10u},
        }};
        std::array<EnemyTicketDecision, 6> out{};
        const usize n = DecideEnemyRoundTickets(cfg, state, cands, allies, MutSpan{out});
        REQUIRE(n == 2u);
        CHECK((out[0].actor_index == 4u && out[0].assigned_role == EnemyActionRole::Aoe &&
               out[0].assigned_target == 30u && !out[0].modified));
        CHECK((out[1].actor_index == 5u && out[1].assigned_role == EnemyActionRole::Attack &&
               out[1].assigned_target == 10u && !out[1].modified));
    }

    // 7. Serialization round-trip (exact same-turn rollback) + truncated buffer rejection.
    {
        EnemyTicketState state{};
        state.round_index = 7u;
        state.offense_debt = 1;
        state.ally_target_hits = {2u, 1u, 3u, 0u, 0u, 0u, 0u, 0u};

        std::vector<byte> blob{};
        SerializeTicketState(state, blob);

        EnemyTicketState restored{};
        REQUIRE(DeserializeTicketState(blob, restored));
        CHECK(restored == state);

        // Exact same-turn rollback produces identical decisions and post-state.
        const EnemyTicketConfig cfg = ResolveTicketPresetConfig(EnemyTicketPreset::Tactical);
        const std::array<EnemyTicketCandidate, 2> cands{{
            {.actor_index = 0u, .preferred_role = EnemyActionRole::Attack, .preferred_target = 10u},
            {.actor_index = 1u, .preferred_role = EnemyActionRole::Attack, .preferred_target = 10u},
        }};
        std::array<EnemyTicketDecision, 2> out_a{};
        std::array<EnemyTicketDecision, 2> out_b{};
        const usize na = DecideEnemyRoundTickets(cfg, state, cands, allies, MutSpan{out_a});
        const usize nb = DecideEnemyRoundTickets(cfg, restored, cands, allies, MutSpan{out_b});
        CHECK((na == nb && out_a == out_b && state == restored));

        // Truncated buffer rejected without mutating output.
        EnemyTicketState untouched{};
        untouched.round_index = 99u;
        CHECK_FALSE(DeserializeTicketState(ByteSpan{blob.data(), blob.size() - 1u}, untouched));
        CHECK_FALSE(DeserializeTicketState(ByteSpan{}, untouched));
        CHECK(untouched.round_index == 99u);
    }
}

TEST_CASE("EnhancedSettings clamping and GameplayPresetId apply/detect round-trip") {
    using bof3::extras::ApplyGameplayPreset;
    using bof3::extras::DetectGameplayPreset;
    using bof3::extras::EnhancedSettings;
    using bof3::extras::GameplayPresetId;
    using bof3::extras::ScalingRuntimeState;

    // Clamping of assist/QoL fields.
    EnhancedSettings s{};
    s.bench_exp_pct = 250;
    s.ap_cost_pct = 10;
    s.dragon_ap_pct = 500;
    s.fish_multiplier = 99;
    s.fishing_tension_mode = 9u;
    s.master_level_mode = 9u;
    s.master_penalty_mode = 9u;
    s.desert_water_mode = 9u;
    s.fairy_speed = 9u;
    s.enemy_ticket_preset = 9u;
    s.world_tier = 99;
    s.scale_curve = 9u;
    s.Clamp();
    CHECK((s.bench_exp_pct == 100 && s.ap_cost_pct == 25 && s.dragon_ap_pct == 200 && s.fish_multiplier == 10 &&
           s.fishing_tension_mode == 2u && s.master_level_mode == 2u && s.master_penalty_mode == 2u &&
           s.desert_water_mode == 2u && s.fairy_speed == 3u && s.enemy_ticket_preset == 4u && s.world_tier == 20 &&
           s.scale_curve == 4u));

    // All 5 presets round-trip via ScalingConfig and ScalingRuntimeState.
    const std::array<GameplayPresetId, 5> presets{
        GameplayPresetId::Off,       GameplayPresetId::Balanced,  GameplayPresetId::Dynamic,
        GameplayPresetId::Challenge, GameplayPresetId::Overdrive,
    };
    for (const GameplayPresetId preset : presets) {
        EnhancedSettings cfg_settings{};
        sim::scaling::ScalingConfig scaling_cfg = sim::scaling::DefaultScalingConfig();
        ApplyGameplayPreset(cfg_settings, scaling_cfg, preset);
        CHECK(DetectGameplayPreset(cfg_settings, scaling_cfg) == preset);

        EnhancedSettings rt_settings{};
        ScalingRuntimeState rt_state{};
        ApplyGameplayPreset(rt_settings, rt_state, preset);
        CHECK(DetectGameplayPreset(rt_settings, rt_state) == preset);
    }

    // Verify exact values for Dynamic and Overdrive + single-field mutation -> Custom.
    EnhancedSettings dyn{};
    sim::scaling::ScalingConfig dyn_cfg = sim::scaling::DefaultScalingConfig();
    ApplyGameplayPreset(dyn, dyn_cfg, GameplayPresetId::Dynamic);
    CHECK((dyn.exp_mult_pct == 125 && dyn.currency_mult_pct == 200 && dyn.bench_exp_pct == 25 &&
           dyn.ap_cost_pct == 100 && dyn.world_tier == 2 &&
           dyn.scale_curve == static_cast<u8>(sim::scaling::ScaleCurve::Dynamic) && dyn.adaptive_director));

    EnhancedSettings mutated = dyn;
    mutated.exp_mult_pct = 130;
    CHECK(DetectGameplayPreset(mutated, dyn_cfg) == GameplayPresetId::Custom);

    mutated = dyn;
    mutated.currency_mult_pct = 150;
    CHECK(DetectGameplayPreset(mutated, dyn_cfg) == GameplayPresetId::Custom);

    mutated = dyn;
    mutated.bench_exp_pct = 50;
    CHECK(DetectGameplayPreset(mutated, dyn_cfg) == GameplayPresetId::Custom);

    mutated = dyn;
    mutated.ap_cost_pct = 75;
    CHECK(DetectGameplayPreset(mutated, dyn_cfg) == GameplayPresetId::Custom);

    mutated = dyn;
    mutated.world_tier = 3;
    CHECK(DetectGameplayPreset(mutated, dyn_cfg) == GameplayPresetId::Custom);

    mutated = dyn;
    mutated.scale_curve = static_cast<u8>(sim::scaling::ScaleCurve::Balanced);
    CHECK(DetectGameplayPreset(mutated, dyn_cfg) == GameplayPresetId::Custom);

    mutated = dyn;
    mutated.adaptive_director = false;
    CHECK(DetectGameplayPreset(mutated, dyn_cfg) == GameplayPresetId::Custom);

    sim::scaling::ScalingConfig mutated_cfg = dyn_cfg;
    mutated_cfg.dragon_tier.max_tier = 10;
    CHECK(DetectGameplayPreset(dyn, mutated_cfg) == GameplayPresetId::Custom);
}

TEST_CASE("CombatResolver: #4124 dragon gene ID and AP bounds guards") {
    using bof3::battle::BattleActor;
    using bof3::battle::BattleRoster;
    using bof3::battle::CombatOptions;
    using bof3::battle::CombatResolver;
    using bof3::battle::FormationId;

    const DragonCatalog dragons{};
    BattleRoster roster{};
    BattleActor ryu{};
    ryu.base = {.max_hp = 200, .max_ap = 100, .power = 40, .defense = 30, .agility = 25, .intelligence = 20};
    ryu.stats = {
        .level = 10, .max_hp = 200, .max_ap = 100, .power = 40, .defense = 30, .agility = 25, .intelligence = 20};
    ryu.vitals = {.hp = 200, .ap = 50};
    const BattlerId ryu_id = roster.CreateActor(ryu);
    const std::array<BattlerId, 1u> allies{ryu_id};
    const std::array<BattlerId, 0u> enemies{};
    sim::DeterministicRng rng{4124u};
    CombatResolver resolver{};

    // Out-of-range GeneId is rejected cleanly without draining AP.
    CombatOptions opts{.dragon_catalog = &dragons,
                       .dragon_genes = {static_cast<GeneId>(42u), GeneId::Empty, GeneId::Empty}};
    const auto bad_out = resolver.ResolveAction(roster, nullptr, ryu_id, {.kind = ActionKind::Dragon}, allies, enemies,
                                                FormationId::Normal, 0u, false, opts, rng);
    CHECK((!bad_out.executed && !bad_out.dragon_transformed && roster.Find(ryu_id)->vitals.ap == 50));

    // Negative / insufficient AP is rejected without underflow.
    opts.dragon_genes = {GeneId::Force, GeneId::Empty, GeneId::Empty};
    roster.Find(ryu_id)->vitals.ap = -5;
    const auto neg_out = resolver.ResolveAction(roster, nullptr, ryu_id, {.kind = ActionKind::Dragon}, allies, enemies,
                                                FormationId::Normal, 0u, false, opts, rng);
    CHECK((!neg_out.executed && roster.Find(ryu_id)->vitals.ap == -5));

    // Valid transform succeeds and deducts exact AP cost without underflow.
    roster.Find(ryu_id)->vitals.ap = 50;
    const auto ok_out = resolver.ResolveAction(roster, nullptr, ryu_id, {.kind = ActionKind::Dragon}, allies, enemies,
                                               FormationId::Normal, 0u, false, opts, rng);
    CHECK((ok_out.executed && ok_out.dragon_transformed && roster.Find(ryu_id)->vitals.ap >= 0 &&
           roster.Find(ryu_id)->vitals.ap < 50));
}

TEST_CASE("dispatch_table: DispatchByteFrom bounds checks offset tables without pointer decay") {
    using StepFn = void (*)(i32&);
    constexpr std::array<StepFn, 4u> kSteps{
        [](i32& v) { v += 1; },
        [](i32& v) { v += 10; },
        nullptr,
        [](i32& v) { v += 100; },
    };

    i32 acc = 0;
    CHECK(DispatchByteFrom(kSteps, 1u, 0u, acc));
    CHECK(acc == 10);
    // Offset 1 + index 1 hits nullptr cleanly without crashing.
    CHECK(!DispatchByteFrom(kSteps, 1u, 1u, acc));
    CHECK(acc == 10);
    // Offset 1 + index 2 reaches slot 3 (previously softlocked when arr+1 decayed to pointer).
    CHECK(DispatchByteFrom(kSteps, 1u, 2u, acc));
    CHECK(acc == 110);
    // Out-of-bounds offset, index, or overflow rejected safely.
    CHECK(!DispatchByteFrom(kSteps, 1u, 3u, acc));
    CHECK(!DispatchByteFrom(kSteps, 4u, 0u, acc));
    CHECK(!DispatchByteFrom(kSteps, 2u, static_cast<usize>(-1), acc));
    CHECK(acc == 110);
}

TEST_CASE("W2-E: CampMenu known spells, warp picker, Skill Ink (0,88) vault, Order/Genes/Vital/Config") {
    using namespace bof3::menu;
    GameContent content{};
    content.abilities = {
        Ability{.name = "Heal",
                .id = 70u,
                .cost = 3u,
                .power = 20u,
                .elements = 0u,
                .type = 0u,
                .flags = 0u,
                .ability_flags = 0u},
        Ability{.name = "Vitalize",
                .id = 73u,
                .cost = 6u,
                .power = 40u,
                .elements = 0u,
                .type = 0u,
                .flags = 0u,
                .ability_flags = 0u},
        Ability{.name = "Astral Warp",
                .id = 17u,
                .cost = 8u,
                .power = 0u,
                .elements = 0u,
                .type = 0u,
                .flags = 0u,
                .ability_flags = 0u},
    };

    PartyRoster roster{};
    Character init_ryu{};
    init_ryu.identity.character_id = 0u;
    init_ryu.stats = {.level = 10, .max_hp = 120, .max_ap = 40, .intelligence = 50};
    init_ryu.vitals = {.hp = 40, .ap = 40};
    (void)init_ryu.progression.AddAbility(73u); // Vitalize (party-wide)
    (void)init_ryu.progression.AddAbility(17u); // Astral Warp
    (void)init_ryu.progression.AddEnemySkill(140u);
    init_ryu.dragon_genes.gene_flags.resize(20u, false);
    init_ryu.dragon_genes.gene_flags.Set(static_cast<usize>(GeneId::Force), true);
    init_ryu.dragon_genes.gene_flags.Set(static_cast<usize>(GeneId::Infinity), true);
    const CharacterId ryu = roster.CreateCharacter(std::move(init_ryu));
    (void)roster.AddMember(ryu, true);

    Character init_nina{};
    init_nina.identity.character_id = 1u;
    init_nina.stats = {.level = 10, .max_hp = 100, .max_ap = 50, .intelligence = 60};
    init_nina.vitals = {.hp = 30, .ap = 50};
    const CharacterId nina = roster.CreateCharacter(std::move(init_nina));
    (void)roster.AddMember(nina, true);

    Inventory inv{};
    CHECK(AddVitalItem(inv, static_cast<u32>(VitalItemId::Flier)));
    CHECK(AddVitalItem(inv, static_cast<u32>(VitalItemId::Passport)));
    (void)AddStack(inv, MakeItemStackId(kSkillInkCategory, kSkillInkId), 1);

    CampMenuConfig cfg{};
    SkillNoteBook notes{};
    CampMenuBindings b{.roster = &roster,
                       .inventory = &inv,
                       .content = &content,
                       .config = &cfg,
                       .in_dungeon = false,
                       .skill_notes = &notes,
                       .warp_destinations = CampMenu::DefaultWarpDestinations(),
                       .require_known_spells = true,
                       .use_warp_picker = true,
                       .unlocked_formations_mask = kDefaultUnlockedFormationMask};

    // Known-spell field Magic: Vitalize heals both party members, then Warp picker chooses destination.
    CampMenu menu{};
    menu.Open(CampMenuTab::Magic);
    const auto known = CampMenu::CollectKnownFieldSpells(b, ryu);
    REQUIRE(known.size() == 2u);
    CHECK((known[0].ability_id == 73u && known[0].party_wide && known[1].kind == FieldMagicKind::Warp));
    CHECK(menu.Tick(0u, sdk::kInputConfirm, b) == CampMenuResult::Active);
    CHECK((roster.Find(ryu)->vitals.hp == 100 && roster.Find(nina)->vitals.hp == 90 &&
           roster.Find(ryu)->vitals.ap == 34));
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    CHECK(menu.Tick(0u, sdk::kInputConfirm, b) == CampMenuResult::Active);
    CHECK(menu.IsWarpPickerOpen());
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    CHECK(menu.Tick(0u, sdk::kInputConfirm, b) == CampMenuResult::WarpRequested);
    CHECK((menu.LastFieldMagic().target_area == 3u && !menu.LastFieldMagic().to_world_map));

    // Skill Ink (0, 88) deposit to Skill Notes vault + free withdrawal to Nina + Fountain Pen free deposit.
    menu.Open(CampMenuTab::Skill);
    (void)menu.Tick(0u, sdk::kInputAction, b);
    CHECK((notes.HasSkill(140u) && !roster.Find(ryu)->progression.HasAnySkill(140u) &&
           StackCount(inv, MakeItemStackId(kSkillInkCategory, kSkillInkId)) == 0));
    menu.SelectMember(1u);
    (void)menu.Tick(0u, sdk::kInputRight, b);
    CHECK(menu.ActiveSubTab() == CampSubTab::SkillNotesVault);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK((!notes.HasSkill(140u) && roster.Find(nina)->progression.HasEnemySkill(140u)));
    CHECK(AddVitalItem(inv, static_cast<u32>(VitalItemId::FountainPen)));
    CHECK(CampMenu::DepositSkillNote(roster, inv, notes, nina, 140u, false));
    CHECK(notes.HasSkill(140u));

    // Vital Items, Dragon Genes, Party Order swap, Formation gating, and extended Config.
    menu.Open(CampMenuTab::Item);
    (void)menu.Tick(0u, sdk::kInputRight, b);
    CHECK(menu.ActiveSubTab() == CampSubTab::VitalItems);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK(menu.StatusText() == "Vital Item: Flier.");

    menu.SelectTab(CampMenuTab::Status);
    menu.SelectMember(0u);
    (void)menu.Tick(0u, sdk::kInputRight, b);
    CHECK((menu.ActiveSubTab() == CampSubTab::DragonGenes && CampMenu::CollectUnlockedGenes(roster, ryu).size() == 2u));

    menu.SelectTab(CampMenuTab::Formation);
    (void)menu.Tick(sdk::kInputDown, 0u, b); // Attack formation is locked under kDefaultUnlockedFormationMask
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK(menu.StatusText() == "Formation locked.");
    (void)menu.Tick(0u, sdk::kInputRight, b);
    CHECK(menu.ActiveSubTab() == CampSubTab::PartyOrder);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK((roster.active_members[0] == nina && roster.leader == nina));

    menu.Open(CampMenuTab::Config);
    for (u32 i = 0u; i < 5u; ++i) (void)menu.Tick(sdk::kInputDown, 0u, b);
    (void)menu.Tick(0u, sdk::kInputRight, b);
    CHECK(cfg.window_clut == 1u);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    (void)menu.Tick(0u, sdk::kInputRight, b);
    CHECK(cfg.auto_run);
}

TEST_CASE("W2-E: Shop Manillo barter, Inoculation, Inn Save prompt, and 17 Masters prereqs/mods/rewards") {
    using namespace bof3::menu;
    GameContent content{};
    content.items = {
        Item{.name = "Ring of Ice", .id = 30u, .category = 3u, .price = 400, .pwr = 0, .def = 6, .agl = 0, .slot = 4u},
    };
    PartyRoster roster{};
    Character init{};
    init.identity.character_id = 0u;
    init.progression.level = 12;
    init.stats = {.level = 12, .max_hp = 150, .max_ap = 40, .evasion = 10.0, .accuracy = 95.0};
    init.base = {.level = 12, .max_hp = 150, .max_ap = 40, .evasion = 10.0, .accuracy = 95.0};
    init.vitals = {.hp = 50, .ap = 10};
    const CharacterId ryu = roster.CreateCharacter(std::move(init));
    (void)roster.AddMember(ryu, true);

    Inventory inv{.currency = 500};
    (void)AddStack(inv, ShopController::ItemStackId(0u, 56u), 3);

    // Manillo fish barter + equip-now prompt with roster.
    ShopController shop{};
    shop.OpenManilloBarter(0u, content);
    const std::array<ShopManilloOffer, 1u> offers{{
        {.trade_id = 1u, .item_id = 30u, .category = 3u, .slot = 4u, .fish_cost = {{56u, 2u}}, .offer_equip = true},
    }};
    shop.SetManilloOffers(offers);
    CHECK(shop.CanAffordManilloOffer(0u, inv));
    shop.Tick(0u, sdk::kInputConfirm, content, inv, &roster);
    CHECK((shop.IsEquipPromptOpen() && StackCount(inv, ShopController::ItemStackId(0u, 56u)) == 1));
    shop.Tick(0u, sdk::kInputConfirm, content, inv, &roster);
    CHECK((!shop.IsEquipPromptOpen() &&
           roster.Find(ryu)->unique_gear.Find(CampMenu::EquipSlotId(menu::EquipSlot::Acc1)).Valid()));

    // Inoculation: level 12 -> 120 Z, Psionic -> resist slot 6 (+2), blocks second inoculation until cleared.
    shop.OpenInoculation();
    shop.Tick(0u, sdk::kInputConfirm, content, inv, &roster);
    CHECK(shop.Mode() == ShopMode::InoculationType);
    for (u32 i = 0u; i < 5u; ++i) shop.Tick(sdk::kInputDown, 0u, content, inv, &roster); // Psionic
    shop.Tick(0u, sdk::kInputConfirm, content, inv, &roster);
    CHECK(shop.Mode() == ShopMode::InoculationConfirm);
    shop.Tick(0u, sdk::kInputConfirm, content, inv, &roster);
    CHECK((inv.currency == 380 && ShopController::GetCharacterInoculation(*roster.Find(ryu)) == (1u << 5u) &&
           roster.Find(ryu)->affinity.resistance[6] == 2u));
    CHECK_FALSE(ShopController::ApplyInoculation(*roster.Find(ryu), InoculationType::Fire, inv));
    CHECK(ShopController::ClearInoculation(*roster.Find(ryu)));
    CHECK(roster.Find(ryu)->affinity.resistance[6] == 0u);

    // Inn Save prompt flow: Prompt -> Resting -> Result -> SavePrompt -> SaveSlot -> SaveRequested.
    InnController inn{};
    inn.Open({.base_cost = 40u, .offer_save = true});
    CHECK(inn.Tick(0u, sdk::kInputConfirm, roster, inv) == InnOutcome::Rested);
    (void)inn.Tick(0u, sdk::kInputConfirm, roster, inv);
    CHECK(inn.Mode() == InnMode::Result);
    (void)inn.Tick(0u, sdk::kInputConfirm, roster, inv);
    CHECK(inn.Mode() == InnMode::SavePrompt);
    (void)inn.Tick(0u, sdk::kInputConfirm, roster, inv);
    CHECK(inn.Mode() == InnMode::SaveSlot);
    (void)inn.Tick(sdk::kInputDown, 0u, roster, inv);
    (void)inn.Tick(0u, sdk::kInputRight, roster, inv);
    CHECK((inn.Tick(0u, sdk::kInputConfirm, roster, inv) == InnOutcome::SaveRequested && inn.SaveSlot() == 2u &&
           inn.SavePortIndex() == 1u && !inn.IsOpen()));

    // 17 Masters: prerequisites, secondary_mods application/removal, rewards, and Emitai battle encounter.
    const MasterRoster masters{};
    CHECK((masters.Get(MasterId::Emitai).battle_encounter_id == kMasterEmitaiEncounterId &&
           masters.Get(MasterId::Bais).unlocked_formation == bof3::battle::FormationId::Attack &&
           masters.Get(MasterId::Lee).unlocked_formation == bof3::battle::FormationId::Chain &&
           masters.Get(MasterId::Wynn).unlocked_formation == bof3::battle::FormationId::Refuge));
    MasterEnrollContext mctx{.distinct_weapons = 10u,
                             .battles_without_rest = 30u,
                             .fishing_points = 2500u,
                             .unlocked_genes = 18u,
                             .deis_awakened = false,
                             .hide_and_seek_won = true,
                             .inventory = &inv};
    CHECK_FALSE(masters.CheckPrerequisite(MasterId::Dlonzo, mctx).satisfied);
    CHECK_FALSE(masters.CheckPrerequisite(MasterId::Deis, mctx).satisfied);
    CHECK(masters.CheckPrerequisite(MasterId::Fahl, mctx).satisfied);
    CHECK(masters.CheckPrerequisite(MasterId::Ladon, mctx).satisfied);
    mctx.distinct_weapons = 15u;
    REQUIRE(masters.TryEnrollWithPrerequisite(roster, ryu, MasterId::Dlonzo, mctx).satisfied);
    const auto dlonzo_stats = ComputeResolvedAttributes(roster, ryu);
    CHECK((dlonzo_stats.evasion == doctest::Approx(15.0) && dlonzo_stats.accuracy == doctest::Approx(100.0)));
    REQUIRE(masters.TryEnrollWithPrerequisite(roster, ryu, MasterId::Ladon, mctx).satisfied);
    CHECK((roster.Find(ryu)->affinity.resistance[0] == 3u && roster.Find(ryu)->affinity.resistance[7] == 1u &&
           roster.Find(ryu)->affinity.resistance[8] == 1u));
    MasterRoster::Quit(roster, ryu);
    CHECK((roster.Find(ryu)->affinity.resistance[0] == 0u &&
           ComputeResolvedAttributes(roster, ryu).evasion == doctest::Approx(10.0)));

    u8 form_mask = kDefaultUnlockedFormationMask;
    CHECK((MasterRoster::ClaimSpecialReward(MasterSpecialRewardKind::UnlockAttackFormation, &inv, &form_mask) &&
           MasterRoster::IsFormationUnlocked(form_mask, bof3::battle::FormationId::Attack)));
    CHECK((MasterRoster::ClaimSpecialReward(MasterSpecialRewardKind::GrantCupidsLyre, &inv, &form_mask) &&
           StackCount(inv, MakeItemStackId(kCategoryAccessory, kCupidsLyreAccessoryId)) == 1));
}

TEST_CASE("W2-E: Persistent Fishing, ShisuScene, Persistent Fairy Village, and Desert/WorldMap") {
    using namespace bof3::field;
    using namespace bof3::world;

    // Persistent Fishing export/import + lure physics + Manillo inventory barter.
    sim::PrototypeDb db{};
    sim::PrototypeRecord rod{};
    rod.category = "rod";
    rod.id = "46";
    rod.numbers = {{"range", 18.0}, {"strength", 16.0}};
    db.Upsert(rod);
    sim::PrototypeRecord floater{};
    floater.category = "lure";
    floater.id = "28";
    floater.numbers = {{"family", 0.0}, {"level", 2.0}};
    db.Upsert(floater);
    sim::PrototypeRecord minnow{};
    minnow.category = "lure";
    minnow.id = "30";
    minnow.numbers = {{"family", 2.0}, {"level", 2.0}};
    db.Upsert(minnow);
    sim::PrototypeRecord trade{};
    trade.category = "manillo";
    trade.id = "1";
    trade.numbers = {{"item", 30.0}, {"category", 3.0}, {"fish_56", 2.0}};
    db.Upsert(trade);
    const CatalogView view{db};

    FishingController fish{};
    fish.HydrateFromCatalog(view);
    REQUIRE((fish.EnterSpot(0u) && fish.SelectTackle(46u, 30u) && fish.Cast(0.8f, 0.0f)));
    const f32 depth_before = fish.LureDepth();
    fish.Step({.held_mask = sdk::kInputConfirm}, 0.5f, nullptr, nullptr); // Minnow dives on reel
    CHECK(fish.LureDepth() > depth_before);

    Inventory inv{.currency = 1000};
    (void)AddStack(inv, MakeItemStackId(0u, 56u), 3);
    fish.SyncFromInventory(inv);
    CHECK(fish.BagCount(56u) == 3u);
    CHECK((fish.PurchaseManilloTrade(1u, &inv, false) && StackCount(inv, MakeItemStackId(0u, 56u)) == 1 &&
           StackCount(inv, MakeItemStackId(3u, 30u)) == 1));
    const auto fstate = fish.ExportState();
    FishingController fish2{};
    fish2.ImportState(fstate);
    CHECK((fish2.TradesCompleted() == 1u && fish2.BagCount(56u) == 1u));

    // Interactive ShisuScene: ingredient dependencies, mixing, retail scoring, inventory consumption.
    (void)AddStack(inv, MakeItemStackId(0u, 77u), 2);  // Mackerel
    (void)AddStack(inv, MakeItemStackId(0u, 35u), 15); // Shaly Seed
    (void)AddStack(inv, MakeItemStackId(0u, 36u), 5);  // Vinegar
    (void)AddStack(inv, MakeItemStackId(0u, 86u), 5);  // Horseradish
    ShisuScene shisu{};
    shisu.Begin(inv, 42u);
    CHECK(shisu.ToppingSize() == 11u);
    (void)shisu.Tick(sdk::kInputDown, 0u, inv);    // Ingredient 0: Mackerel
    (void)shisu.Tick(0u, sdk::kInputConfirm, inv); // +1 Mackerel
    (void)shisu.Tick(sdk::kInputDown, 0u, inv);    // Ingredient 1: Shaly Seed
    for (u32 i = 0u; i < 10u; ++i) (void)shisu.Tick(0u, sdk::kInputConfirm, inv);
    (void)shisu.Tick(sdk::kInputDown, 0u, inv); // Ingredient 2: Vinegar
    for (u32 i = 0u; i < 3u; ++i) (void)shisu.Tick(0u, sdk::kInputConfirm, inv);
    (void)shisu.Tick(sdk::kInputDown, 0u, inv); // Ingredient 3: Horseradish
    for (u32 i = 0u; i < 3u; ++i) (void)shisu.Tick(0u, sdk::kInputConfirm, inv);
    (void)shisu.Tick(0u, sdk::kInputCancel, inv);  // Back to Command (Mix)
    (void)shisu.Tick(0u, sdk::kInputConfirm, inv); // Mix round 1
    (void)shisu.Tick(0u, sdk::kInputConfirm, inv); // Mix round 2
    (void)shisu.Tick(sdk::kInputRight, 0u, inv);   // Command: Finish
    const ShisuResult sres = shisu.Tick(0u, sdk::kInputConfirm, inv);
    CHECK((sres.completed && sres.passed && sres.dish_score >= ShisuScene::kPassScoreThreshold &&
           StackCount(inv, MakeItemStackId(0u, 77u)) == 1 && StackCount(inv, MakeItemStackId(0u, 35u)) == 5));

    // Persistent Fairy Village: battle-tick advancement + all facilities & Casino.
    FairyVillageController village{};
    (void)village.GrowPopulation(3u);
    REQUIRE(village.BuildRoom(0u, VillageRoomKind::Inn));
    REQUIRE(village.BuildRoom(1u, VillageRoomKind::WeaponShop));
    REQUIRE(village.BuildRoom(2u, VillageRoomKind::Casino));
    REQUIRE(village.BuildRoom(3u, VillageRoomKind::CopyShop));
    REQUIRE(village.BuildRoom(4u, VillageRoomKind::FortuneTeller));
    CHECK(village.BuyCasinoCoins(2u, 20u, inv));
    CHECK(village.ConsultFortuneTeller(4u).has_value());
    CHECK(village.SubmitCopyOrder(3u, 1u, 100u, 3u));
    village.AdvanceBattles(5u, &inv);
    CHECK((village.TotalBattles() == 5u && village.CollectCopyOrder(3u, &inv).has_value()));
    const auto vstate = village.ExportState();
    FairyVillageController village2{};
    village2.ImportState(vstate);
    CHECK((village2.TotalBattles() == 5u && village2.Culture() == village.Culture()));

    // World Map discovery, story gating, teleporter, ship boarding, and Desert of Death Manmo (BOSS049).
    FieldMap wmap{};
    wmap.width = 24u;
    wmap.height = 24u;
    wmap.corner_heights.assign(24u * 24u, {0.5f, 0.5f, 0.5f, 0.5f});
    wmap.cell_flags.assign(24u * 24u, CellFlags::None);
    for (u32 z = 0u; z < 24u; ++z) {
        for (u32 x = 0u; x < 6u; ++x) {
            wmap.corner_heights[z * 24u + x] = {0.0f, 0.0f, 0.0f, 0.0f};
            wmap.cell_flags[z * 24u + x] = CellFlags::Blocked;
        }
    }
    WorldMapController wm{};
    REQUIRE(wm.EnterRegion(16u, &wmap, nullptr));
    wm.RegisterGatedLocationNode(70u, {14.0f, 12.0f}, "Hidden Ruin", false, 42u, 2u);
    wm.RegisterTeleporterNode(kWyndiaTeleporterAreaId, {18.0f, 12.0f}, "Wyndia Teleporter");
    CHECK_FALSE(wm.IsAreaDiscovered(70u));
    wm.SetPosition({11.5f, 12.0f});
    (void)wm.Step({.move_x = 1.0f, .encounter_rate_scale = 0.0f}, 0.2);
    CHECK(wm.IsAreaDiscovered(70u));
    wm.SetPosition({14.0f, 12.0f});
    FlagBank flags{};
    wm.SetChapter(1u);
    CHECK(wm.Step({.pressed_mask = sdk::kInputConfirm, .flags = &flags}, 0.016).action == WorldMapAction::None);
    wm.SetChapter(2u);
    flags.Set(42u);
    CHECK(wm.Step({.pressed_mask = sdk::kInputConfirm, .flags = &flags}, 0.016).target_area == 70u);
    wm.SetPosition({18.0f, 12.0f});
    CHECK(wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016).action == WorldMapAction::UseTeleporter);
    wm.SetPosition({6.5f, 10.0f});
    CHECK((wm.Step({.has_ship = true, .toggle_ship = true}, 0.016).action == WorldMapAction::ToggleShip &&
           wm.Vehicle() == WorldVehicle::Ship));

    // Desert of Death (area189) live state + Manmo (BOSS049).
    REQUIRE(wm.EnterRegion(kDesertOfDeathAreaId, &wmap, nullptr));
    CHECK(wm.IsDesertRegion());
    wm.SetDesertCell(22, 16);
    const auto manmo_step = wm.Step({.move_z = -1.0f, .encounter_rate_scale = 0.0f}, 0.5);
    CHECK((manmo_step.action == WorldMapAction::StartManmoBoss && manmo_step.encounter_slot == kManmoBossEncounterId &&
           manmo_step.target_area == kDesertManmoAreaId));
}

} // namespace
