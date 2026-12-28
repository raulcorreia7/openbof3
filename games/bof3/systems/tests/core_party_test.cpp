#include <bof3/systems/battle/selection.hpp>
#include <bof3/systems/core/area_cache.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/core/flag_bits.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/play_clock.hpp>
#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/core/setup_script.hpp>
#include <bof3/systems/core/tick_cadence.hpp>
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

GameContent MakeEquipTestContent() {
    GameContent content{};
    content.items.push_back(Item{.name = "Iron Sword",
                                 .id = 1u,
                                 .category = 1u,
                                 .price = 100,
                                 .pwr = 15,
                                 .def = 0,
                                 .agl = 0,
                                 .slot = static_cast<u32>(bof3::party::EquipSlot::Weapon),
                                 .eligible = 0x01u});
    content.items.push_back(Item{.name = "Buckler",
                                 .id = 2u,
                                 .category = 2u,
                                 .price = 80,
                                 .pwr = 0,
                                 .def = 8,
                                 .agl = -1,
                                 .slot = static_cast<u32>(bof3::party::EquipSlot::Shield),
                                 .eligible = 0x01u});
    content.items.push_back(Item{.name = "Bandana",
                                 .id = 3u,
                                 .category = 2u,
                                 .price = 60,
                                 .pwr = 0,
                                 .def = 4,
                                 .agl = 2,
                                 .slot = static_cast<u32>(bof3::party::EquipSlot::Helm),
                                 .eligible = 0x01u});
    content.items.push_back(Item{.name = "Leather Armor",
                                 .id = 4u,
                                 .category = 2u,
                                 .price = 150,
                                 .pwr = 0,
                                 .def = 12,
                                 .agl = 0,
                                 .slot = static_cast<u32>(bof3::party::EquipSlot::Armor),
                                 .eligible = 0x01u});
    content.items.push_back(Item{.name = "Ring of Fire",
                                 .id = 5u,
                                 .category = 3u,
                                 .price = 300,
                                 .pwr = 3,
                                 .def = 2,
                                 .agl = 1,
                                 .slot = static_cast<u32>(bof3::party::EquipSlot::Acc1),
                                 .eligible = 0x03u,
                                 .intl = 5});
    content.items.push_back(Item{.name = "Speed Boots",
                                 .id = 6u,
                                 .category = 3u,
                                 .price = 400,
                                 .pwr = 0,
                                 .def = 1,
                                 .agl = 10,
                                 .slot = static_cast<u32>(bof3::party::EquipSlot::Acc1),
                                 .eligible = 0x03u});
    return content;
}

GameContent MakeGrowthTestContent() {
    GameContent content{};
    for (const StrView slug : kPlayableCharacterSlugs) {
        for (i64 lvl = 1; lvl <= kRetailMaxLevel; ++lvl) {
            sim::PrototypeRecord rec{};
            rec.category = "growth";
            rec.id = Str{slug} + "_" + std::to_string(lvl);
            rec.numbers["exp"] = static_cast<f64>(lvl * 100);
            rec.numbers["step"] = 100.0;
            rec.numbers["hp"] = 10.0;
            rec.numbers["ap"] = 3.0;
            rec.numbers["pwr"] = 2.0;
            rec.numbers["def"] = 2.0;
            rec.numbers["agl"] = 1.0;
            rec.numbers["intel"] = 1.0;
            if (lvl == 3) rec.numbers["skill_0"] = 55.0;
            content.Catalog().Upsert(rec);
        }
    }
    return content;
}

TEST_CASE("PrecisionPolicy defaults to RetailParity 16.16 coord and 12-bit 4096-turn angle") {
    const PrecisionPolicy retail{};
    REQUIRE(retail.IsRetailParity());

    const Coord c = Coord::FromFloat(3.5f);
    CHECK(c.raw == (3 * kCoordOne) + (kCoordOne / 2));
    CHECK(c.ToFloat() == doctest::Approx(3.5f));
    CHECK(c.FloorInt() == 3);

    // 16.16 quantization snaps sub-1/65536 noise in RetailParity, preserves in ModernContinuous.
    const f32 tiny = 1.0f + (1.0f / 262144.0f);
    CHECK(retail.QuantizeCoord(tiny) == 1.0f);
    const PrecisionPolicy modern{QuantizationMode::ModernContinuous};
    CHECK(modern.QuantizeCoord(tiny) == tiny);

    // 12-bit 4096-turn angle wraps mod 4096 and represents 90 deg as 1024 turns.
    const Angle12 quarter = Angle12::FromDegrees(90.0f);
    CHECK(quarter.raw == 1024u);
    CHECK(quarter.ToDegrees() == doctest::Approx(90.0f));
    CHECK(Angle12::FromRaw(4096 + 512).raw == 512u);
    CHECK(Angle12::FromRaw(-1).raw == 4095u);

    // Mode string parsing, naming, and unbounded f64 ModernContinuous coordinates > 65536.0.
    CHECK(QuantizationModeName(QuantizationMode::RetailParity) == "retail");
    CHECK(QuantizationModeName(QuantizationMode::ModernContinuous) == "modern");
    CHECK(ParseQuantizationMode("retail") == QuantizationMode::RetailParity);
    CHECK(ParseQuantizationMode("modern") == QuantizationMode::ModernContinuous);
    CHECK_FALSE(ParseQuantizationMode("invalid").has_value());

    const PrecisionPolicy modern_policy = PrecisionPolicy::Modern();
    CHECK(modern_policy.IsModernContinuous());
    const f64 huge_coord = 123456.789123;
    CHECK(modern_policy.QuantizeCoordF64(huge_coord) == huge_coord);
    const f64 fine_angle = 0.123456789;
    CHECK(modern_policy.QuantizeAngleRadF64(fine_angle) == fine_angle);
}

TEST_CASE("TickCadence uses retail 30 Hz VSync(2) for gameplay and 60 Hz VSync(0) for movie/fade") {
    TickCadence cadence{};
    CHECK(cadence.Mode() == TickMode::Gameplay30Hz);
    CHECK(cadence.TargetHz() == 30u);
    CHECK(cadence.VsyncInterval() == 2u);
    CHECK(cadence.FixedDt() == doctest::Approx(1.0 / 30.0));

    // 1/60s frame accumulates 0.5 of a 30 Hz step -> 0 steps; second 1/60s -> 1 step.
    const auto b1 = cadence.Accumulate(1.0 / 60.0);
    CHECK(b1.steps == 0u);
    const auto b2 = cadence.Accumulate(1.0 / 60.0);
    CHECK(b2.steps == 1u);
    CHECK(cadence.TotalTicks() == 1u);

    // Switch to 60 Hz movie/fade mode: VSync(0), 1/60s -> 1 step immediately.
    cadence.SetMode(TickMode::MovieOrFade60Hz);
    CHECK(cadence.TargetHz() == 60u);
    CHECK(cadence.VsyncInterval() == 0u);
    const auto b3 = cadence.Accumulate(1.0 / 60.0);
    CHECK(b3.steps == 1u);
    CHECK(b3.mode == TickMode::MovieOrFade60Hz);
}

TEST_CASE("GameRand defaults to canonical PS1 32-bit LCG and maps config rng_mode 0 to RetailClassic") {
    CHECK(RngPolicyFromConfig(0u) == RngPolicy::RetailClassic);
    CHECK(SimRngModeFromConfig(0u) == sim::RngMode::Original);
    CHECK(SimRngModeFromConfig(1u) == sim::RngMode::Modern);

    GameRand rng{0x12345678u};
    CHECK(rng.Policy() == RngPolicy::RetailClassic);

    // Verify exact PS1 LCG recurrence: seed = seed * 0x41C64E6D + 0x3039; out = (seed >> 16) & 0x7FFF.
    u32 ref_seed = 0x12345678u;
    for (i32 i = 0; i < 16; ++i) {
        ref_seed = (ref_seed * 0x41C64E6Du) + 0x3039u;
        const u32 expected = (ref_seed >> 16u) & 0x7FFFu;
        CHECK(rng.Next15() == expected);
        CHECK(rng.RawSeed() == ref_seed);
    }

    // Snapshot round-trip produces identical future draws.
    const GameRandSnapshot snap = rng.SaveState();
    const u32 draw_a = rng.NextU32();
    const u32 draw_b = rng.Range(10u, 99u);
    rng.RestoreState(snap);
    CHECK(rng.NextU32() == draw_a);
    CHECK(rng.Range(10u, 99u) == draw_b);
}

TEST_CASE("FlagBank unifies bit flags and script variables with round-trip load") {
    FlagBank bank;
    CHECK_FALSE(bank.Test(0u));
    CHECK_FALSE(bank.Test(200u));

    bank.Set(5u);
    bank.Set(130u);
    CHECK(bank.Test(5u));
    CHECK(bank.Test(130u));
    bank.Clear(5u);
    CHECK_FALSE(bank.Test(5u));

    CHECK(bank.Var(3u) == 0);
    bank.SetVar(3u, 42);
    CHECK(bank.IncVar(3u, 8) == 50);

    FlagBank copy;
    copy.LoadWords(bank.Words());
    copy.LoadVars(bank.Vars());
    CHECK(copy == bank);
}

TEST_CASE("PlayClock advances at 30 Hz and suspends during SceneCamera") {
    PlayClock::State state{};
    state.celerity_timer = PlayClock::Time{.hours = 0u, .minutes = 0u, .seconds = 1u, .thirtieths = 0u};

    // SceneCamera suspends both play clock and countdown timers.
    const auto frozen = PlayClock::Step(state, PlayClock::Phase::SceneCamera);
    CHECK(frozen == state);

    // 30 gameplay ticks advance play_clock by 1 second and drain celerity_timer to 0.
    for (u32 i = 0u; i < 30u; ++i) {
        state = PlayClock::Step(state, PlayClock::Phase::Playing);
    }
    CHECK(state.play_clock == PlayClock::Time{0u, 0u, 1u, 0u});
    CHECK(state.celerity_timer == PlayClock::Time{0u, 0u, 0u, 0u});
}

TEST_CASE("AreaCache resolves exact retail setup spawn with zero 16-tile spiral distortion") {
    FieldMap area{};
    area.area_id = "area024";
    area.width = 32u;
    area.height = 32u;
    area.cell_flags.assign(32u * 32u, CellFlags::Blocked);

    Placement entrance{};
    entrance.kind = PlacementKind::Entrance;
    entrance.position = Vec2{7.25f, 11.5f};
    entrance.direction = 3u;
    area.placements.push_back(entrance);

    const AreaSpawnPoint from_entrance = AreaCache::ResolveRetailSpawn(area);
    CHECK(from_entrance.from_entrance);
    CHECK_FALSE(from_entrance.from_explicit);
    CHECK(from_entrance.xz.x == doctest::Approx(7.25f));
    CHECK(from_entrance.xz.y == doctest::Approx(11.5f));
    CHECK(from_entrance.direction == 3u);

    const AreaSpawnPoint from_explicit = AreaCache::ResolveRetailSpawn(area, Vec2{2.0f, 3.0f});
    CHECK(from_explicit.from_explicit);
    CHECK(from_explicit.xz.x == doctest::Approx(2.0f));
    CHECK(from_explicit.xz.y == doctest::Approx(3.0f));
}

TEST_CASE("CatalogView queries growth, masters, dragon genes, and items from GameContent") {
    GameContent content{};
    sim::PrototypeRecord growth_row{};
    growth_row.category = "growth";
    growth_row.id = "ryu_2";
    growth_row.numbers["exp"] = 35.0;
    growth_row.numbers["hp"] = 12.0;
    content.Catalog().Upsert(growth_row);

    content.items.push_back(
        Item{.name = "Broad Sword", .id = 10u, .category = 1u, .price = 200, .pwr = 14, .def = 0, .agl = 0});

    const CatalogView view{content};
    REQUIRE(view.HasContent());
    REQUIRE(view.HasCatalog());
    const auto* row = view.FindGrowthRow("ryu", 2);
    REQUIRE(row != nullptr);
    CHECK(CatalogView::ReadI64(*row, "exp") == 35);
    CHECK(CatalogView::ReadI32(*row, "hp") == 12);

    const auto* item = view.FindItem(10u);
    REQUIRE(item != nullptr);
    CHECK(item->name == "Broad Sword");
    CHECK(item->pwr == 14);
}

TEST_CASE("AreaCache byte cost accounts for models, heights, grid, cell_codes, and placements") {
    GameContent content{};
    for (u32 i = 0u; i < 2u; ++i) {
        FieldMap area{};
        area.area_id = i == 0u ? "area_a" : "area_b";
        area.grid.assign(256u, 1u);
        area.cell_codes.assign(256u, 0u);
        area.corner_heights.assign(256u, {0.0f, 0.0f, 0.0f, 0.0f});
        AreaModel model{};
        model.quads.resize(64u);
        area.models.push_back(std::move(model));
        Placement p{};
        p.image.rgba.assign(1024u, ::core::byte{1});
        p.opened.rgba.assign(512u, ::core::byte{2});
        area.placements.push_back(std::move(p));
        sim::RenderImage model_tex{};
        model_tex.rgba.assign(512u, ::core::byte{3});
        area.model_textures.push_back(std::move(model_tex));
        content.areas.push_back(std::move(area));
    }

    // Budget fits one full area (atlas/geometry are empty, so only full accounting triggers eviction).
    AreaCache cache{32u, 16u * 1024u};
    REQUIRE(cache.GetOrLoad(content, 0u) != nullptr);
    CHECK(cache.LoadedCount() == 1u);
    REQUIRE(cache.GetOrLoad(content, 1u) != nullptr);
    CHECK(cache.LoadedCount() == 1u);
    CHECK(cache.Find(0u) == nullptr);
    CHECK(cache.Find(1u) != nullptr);
}

TEST_CASE("Unified CharacterProgression keeps EXP, innate, master, and enemy skills together") {
    PartyRoster roster;
    const CharacterId ryu = roster.CreateCharacter();
    const CharacterId nina = roster.CreateCharacter();

    auto* ryu_ch = roster.Find(ryu);
    REQUIRE(ryu_ch != nullptr);
    auto& prog = ryu_ch->progression;
    CHECK(prog.AddAbility(170u));
    CHECK(prog.AddEnemySkill(44u));
    CHECK(prog.HasAnySkill(170u));
    CHECK(prog.HasAnySkill(44u));
    CHECK(prog.TotalSkillCount() == 2u);

    u32 ink = 2u;
    const auto res = TransferSkillNote(roster, ryu, nina, 44u, ink);
    CHECK(res.transferred);
    CHECK(res.was_enemy_skill);
    CHECK(res.remaining_ink == 1u);
    CHECK_FALSE(prog.HasAnySkill(44u));
    CHECK(prog.HasAbility(170u));
    CHECK(roster.Find(nina)->progression.HasEnemySkill(44u));
}

TEST_CASE("EquipmentLoadout enforces 6 retail equip slots with eligibility and stat totals") {
    const GameContent content = MakeEquipTestContent();
    const CatalogView view{content};
    PartyRoster roster;
    const CharacterId ryu = roster.CreateCharacter();
    constexpr u32 kRyuBit = 0x01u;
    constexpr u32 kNinaBit = 0x02u;

    // Nina cannot equip Ryu-only sword.
    CHECK_FALSE(EquipItem(roster, ryu, view, EquipSlot::Weapon, 1u, kNinaBit).has_value());

    // Equip all 6 retail slots on Ryu (Acc1 and Acc2 both accept accessory items).
    REQUIRE(EquipItem(roster, ryu, view, EquipSlot::Weapon, 1u, kRyuBit).has_value());
    REQUIRE(EquipItem(roster, ryu, view, EquipSlot::Shield, 2u, kRyuBit).has_value());
    REQUIRE(EquipItem(roster, ryu, view, EquipSlot::Helm, 3u, kRyuBit).has_value());
    REQUIRE(EquipItem(roster, ryu, view, EquipSlot::Armor, 4u, kRyuBit).has_value());
    REQUIRE(EquipItem(roster, ryu, view, EquipSlot::Acc1, 5u, kRyuBit).has_value());
    REQUIRE(EquipItem(roster, ryu, view, EquipSlot::Acc2, 6u, kRyuBit).has_value());

    const auto totals = ComputeEquipTotals(view, roster.Find(ryu)->equipment);
    CHECK(totals.power == 18);
    CHECK(totals.defense == 27);
    CHECK(totals.agility == 12);
    CHECK(totals.intelligence == 5);

    CHECK(UnequipItem(roster, ryu, EquipSlot::Weapon) == 1u);
    CHECK(roster.Find(ryu)->equipment.Get(EquipSlot::Weapon) == kEmptyEquipItemId);
}

TEST_CASE("All 17 Masters provide expected stat growth, skill milestones, and Bais/Lang/Lee/Wynn special rewards") {
    const MasterRoster masters{};
    REQUIRE(masters.All().size() == 17u);

    // Bunyan has 4 skill milestones: RiskyBlow(2), Focus(5), SuperCombo(8), Disembowel(10).
    const MasterRecord& bunyan = masters.Get(MasterId::Bunyan);
    CHECK(bunyan.milestone_count == 4u);
    CHECK(bunyan.milestones[0].levels_required == 2u);
    CHECK(bunyan.milestones[0].skill_id == 170u);

    // Bais, Lang, Lee, Wynn have zero skill milestones and grant 3-level special rewards.
    CHECK(masters.Get(MasterId::Bais).milestone_count == 0u);
    CHECK(masters.Get(MasterId::Bais).special_reward == MasterSpecialRewardKind::UnlockAttackFormation);
    CHECK(masters.Get(MasterId::Lang).milestone_count == 0u);
    CHECK(masters.Get(MasterId::Lang).special_reward == MasterSpecialRewardKind::GrantCupidsLyre);
    CHECK(masters.Get(MasterId::Lee).milestone_count == 0u);
    CHECK(masters.Get(MasterId::Lee).special_reward == MasterSpecialRewardKind::UnlockChainFormation);
    CHECK(masters.Get(MasterId::Wynn).milestone_count == 0u);
    CHECK(masters.Get(MasterId::Wynn).special_reward == MasterSpecialRewardKind::UnlockRefugeFormation);

    // Leveling 12 times under Bais unlocks Attack Formation at level 3 and never grants Bunyan skills.
    PartyRoster roster;
    const CharacterId ryu = roster.CreateCharacter();
    MasterRoster::Enroll(roster, ryu, MasterId::Bais);
    MasterSpecialRewardKind reward = MasterSpecialRewardKind::None;
    for (i32 lvl = 1; lvl <= 12; ++lvl) {
        const auto out = masters.ApplyLevelUp(roster, ryu);
        CHECK(out.unlocked_skills.empty());
        if (lvl == 3) {
            CHECK(out.unlocked_special_reward == MasterSpecialRewardKind::UnlockAttackFormation);
            reward = out.unlocked_special_reward;
        } else {
            CHECK(out.unlocked_special_reward == MasterSpecialRewardKind::None);
        }
    }
    CHECK(reward == MasterSpecialRewardKind::UnlockAttackFormation);
    CHECK(roster.Find(ryu)->progression.learned_abilities.empty());
}

TEST_CASE("GrowthService reads CatalogView 7x99 tables and updates unified CharacterProgression") {
    const GameContent content = MakeGrowthTestContent();
    const CatalogView view{content};
    const MasterRoster masters{view};
    const GrowthService growth{&masters};

    PartyRoster roster;
    const CharacterId ryu = roster.CreateCharacter();
    MasterRoster::Enroll(roster, ryu, MasterId::Bunyan);

    // Grant 350 EXP: advances Lv1 -> Lv3 (2 levels gained), unlocks catalog skill 55 + Bunyan Lv2 RiskyBlow (170).
    const auto summary = growth.GrantExp(roster, view, ryu, "ryu", 350);
    CHECK(summary.previous_level == 1);
    CHECK(summary.new_level == 3);
    CHECK(summary.levels_gained == 2);

    const auto& prog = roster.Find(ryu)->progression;
    CHECK(prog.level == 3);
    CHECK(prog.total_exp == 350);
    CHECK(prog.exp_to_next == 50);
    CHECK(prog.HasAbility(55u));
    CHECK(prog.HasAbility(170u));

    // Verify 99-level cap is respected when vanilla_caps RulePipeline is active.
    sim::RulePipelineRegistry rules;
    FrameArena arena;
    RegisterArenaRulePipelines(rules);
    rules.GetOrCreate<ArenaRuleContext>("bof3.stat_clamp_level"_id)
        .AddRule("cap99"_id, sim::RuleStage::After, 100,
                 [](ArenaRuleContext& ctx, bool&) { ctx.value = std::min(ctx.value, 99.0); });

    const auto capped = growth.GrantExp(roster, view, ryu, "ryu", 1'000'000, &rules, &arena);
    CHECK(capped.new_level == 99);
}

TEST_CASE("DragonCatalog hydrates from CatalogView and resolves all 18 genes and special forms") {
    GameContent content{};
    sim::PrototypeRecord inf_rec{};
    inf_rec.category = "dragon_gene";
    inf_rec.id = "infinity";
    inf_rec.strings["name"] = "Infinity";
    inf_rec.numbers["ap_cost"] = 40.0;
    content.Catalog().Upsert(inf_rec);

    sim::PrototypeRecord kaiser_rec{};
    kaiser_rec.category = "dragon_splice";
    kaiser_rec.id = "kaiser_controlled";
    kaiser_rec.strings["name"] = "Kaiser";
    content.Catalog().Upsert(kaiser_rec);

    const CatalogView view{content};
    const DragonCatalog dragons{view};
    REQUIRE(dragons.Genes().size() == 18u);
    REQUIRE(dragons.Splices().size() == 25u);
    CHECK(dragons.Gene(GeneId::Infinity).name == "Infinity");
    CHECK(dragons.Splice(DragonSpliceId::TrueKaiser).name == "Kaiser");

    const std::array<GeneId, 3> kaiser_genes{GeneId::Infinity, GeneId::Trance, GeneId::Radiance};
    const auto true_kaiser = dragons.ResolveSplice(kaiser_genes);
    CHECK(true_kaiser.form == DragonSpliceId::TrueKaiser);
    CHECK(true_kaiser.is_kaiser);
    CHECK(true_kaiser.controlled);
    CHECK_FALSE(true_kaiser.berserk);
    CHECK(true_kaiser.total_ap_cost == 53u);

    const std::array<GeneId, 1> berserk_genes{GeneId::Infinity};
    const auto berserk = dragons.ResolveSplice(berserk_genes);
    CHECK(berserk.form == DragonSpliceId::BerserkKaiser);
    CHECK(berserk.berserk);
    CHECK_FALSE(berserk.controlled);

    const std::array<GeneId, 2> tiamat_genes{GeneId::Shadow, GeneId::Trance};
    CHECK(dragons.ResolveSplice(tiamat_genes).form == DragonSpliceId::Tiamat);
    const std::array<GeneId, 1> force_genes{GeneId::Force};
    CHECK(dragons.ResolveSplice(force_genes).form == DragonSpliceId::Warrior);

    PartyRoster roster;
    Character init{};
    init.base =
        BaseAttributes{.max_hp = 200, .max_ap = 100, .power = 50, .defense = 40, .agility = 30, .intelligence = 20};
    const CharacterId ryu = roster.CreateCharacter(std::move(init));
    (void)dragons.Transform(roster, ryu, kaiser_genes);
    CHECK(roster.Find(ryu)->base.max_hp == 600);
    CHECK(roster.Find(ryu)->base.power == 125);

    i64 ap = 60;
    const auto turn1 = DragonCatalog::StepUpkeep(roster, ryu, ap);
    CHECK(turn1.drained);
    CHECK_FALSE(turn1.reverted);
    CHECK(ap == 7);

    const auto turn2 = DragonCatalog::StepUpkeep(roster, ryu, ap);
    CHECK(turn2.reverted);
    CHECK(roster.Find(ryu)->base.max_hp == 200);
    CHECK(roster.Find(ryu)->base.power == 50);
}

TEST_CASE("story::CopyString never overflows destination buffer and setup script loops respect step fuel") {
    std::array<u8, 6> src{'H', 'e', 'l', 'l', 'o', 0u};
    std::array<u8, 6> dst{};
    dst.fill(0xAAu);

    // limit = 4 means dst[0..3] capacity: copies 3 chars + NUL at dst[3], sentinel dst[4] untouched.
    bof3::story::CopyString(dst.data(), src.data(), 4);
    CHECK(dst[0] == 'H');
    CHECK(dst[1] == 'e');
    CHECK(dst[2] == 'l');
    CHECK(dst[3] == 0u);
    CHECK(dst[4] == 0xAAu);

    // limit <= 0 or null pointers are safe no-ops.
    dst.fill(0xBBu);
    bof3::story::CopyString(dst.data(), src.data(), 0);
    CHECK(dst[0] == 0xBBu);
    bof3::story::CopyString(dst.data(), src.data(), -5);
    CHECK(dst[0] == 0xBBu);
    bof3::story::CopyString(nullptr, src.data(), 4);

    // Malformed setup scripts (unknown control opcode 0xF2, StreamEnd 0xFF, zero-length opcode) terminate cleanly.
    constexpr std::array<u8, 16> kZeroLens{};
    std::array<u8, 8> malformed_if{0xF0u, 0x01u, 0x02u, 0xF2u, 0x00u, 0x00u, 0x00u, 0x00u};
    CHECK(bof3::story::SkipSetupIf(malformed_if.data(), kZeroLens) == malformed_if.data() + 3u);

    std::array<u8, 8> malformed_chain{0xF4u, 0x01u, 0xFFu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u};
    CHECK(bof3::story::SkipSetupIfChain(malformed_chain.data(), kZeroLens) == malformed_chain.data() + 2u);

    std::array<u8, 8> zero_len_body{0x10u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u};
    CHECK(bof3::story::SkipSetupChainBody(zero_len_body.data(), kZeroLens) == zero_len_body.data());

    // Non-advancing RunSetupChainBody callback terminates cleanly instead of infinite-looping.
    auto stall_cb = [](u8* p) -> u8* { return p; };
    CHECK(bof3::story::RunSetupChainBody(zero_len_body.data(), stall_cb, stall_cb) == zero_len_body.data());
}

TEST_CASE("BattleSelection bounds party slots below kPartySlots and never aliases into enemy array") {
    BattleSelection sel{};
    // 4-member party where slot 3 is KO'd, while enemy 0 is alive and fast.
    std::array<BattleSelection::Combatant, 4> party{{
        {.present = true, .status = 0u, .action_flags = 0u, .agility = 10u},
        {.present = true, .status = 0u, .action_flags = 0u, .agility = 25u},
        {.present = true, .status = 0u, .action_flags = 0u, .agility = 15u},
        {.present = false, .status = BattleSelection::kStatusKo, .action_flags = 0u, .agility = 99u},
    }};
    std::array<BattleSelection::Combatant, 2> enemies{{
        {.present = true, .status = 0u, .action_flags = 0u, .agility = 50u},
        {.present = true, .status = 0u, .action_flags = 0u, .agility = 40u},
    }};
    const BattleSelection::State st{.party = party, .enemies = enemies};

    std::array<u8, 4> order{};
    const usize count = sel.build_command_order(st, order, sel);
    REQUIRE(count == 3u);
    CHECK(order[0] == 1u);
    CHECK(order[1] == 2u);
    CHECK(order[2] == 0u);
    CHECK(order[3] == BattleSelection::kNone);

    // NextCommandMemberDefault ignores bogus party slot >= kPartySlots.
    const std::array<u8, 2> bad_order{3u, 0u};
    const auto next = sel.next_command_member(st, bad_order, 0u, 0u);
    CHECK_FALSE(next.finished);
    CHECK(next.member == 0u);

    // Out-of-range slot in TargetPrevDefault does not wrap signed i8.
    CHECK(sel.target_prev(st, 200u, sel) == 4u);
}

TEST_CASE("WorldMapController enforces water-tile navigability for ships and blocks dry land") {
    constexpr u32 kW = 16u;
    constexpr u32 kH = 16u;
    FieldMap map{};
    map.width = kW;
    map.height = kH;
    const usize cells = usize{kW} * kH;
    map.corner_heights.assign(cells, {0.5f, 0.5f, 0.5f, 0.5f});
    map.cell_flags.assign(cells, CellFlags::None);
    // Left half (x < 8): water at height 0.0 (blocked for Walk). Right half (x >= 8): dry land at height 0.5.
    for (u32 z = 0u; z < kH; ++z) {
        for (u32 x = 0u; x < 8u; ++x) {
            const usize idx = usize{z} * kW + x;
            map.corner_heights[idx] = {0.0f, 0.0f, 0.0f, 0.0f};
            map.cell_flags[idx] = CellFlags::Blocked;
        }
    }
    // Mountain at (12, 8): elevated and blocked.
    map.corner_heights[usize{8u} * kW + 12u] = {2.0f, 2.0f, 2.0f, 2.0f};
    map.cell_flags[usize{8u} * kW + 12u] = CellFlags::Blocked;

    bof3::world::WorldMapController wm{};
    REQUIRE(wm.EnterRegion(16u, &map, nullptr));

    // Walk passes dry land, rejects water and mountains; Air passes all in-bounds tiles.
    CHECK(wm.IsTilePassable({9.5f, 8.5f}, bof3::world::WorldVehicle::Walk));
    CHECK_FALSE(wm.IsTilePassable({4.5f, 8.5f}, bof3::world::WorldVehicle::Walk));
    CHECK_FALSE(wm.IsTilePassable({12.5f, 8.5f}, bof3::world::WorldVehicle::Walk));
    CHECK(wm.IsTilePassable({12.5f, 8.5f}, bof3::world::WorldVehicle::Air));

    // Ship and BlackShip pass water tiles and strictly reject dry land and mountains.
    for (const auto ship : {bof3::world::WorldVehicle::Ship, bof3::world::WorldVehicle::BlackShip}) {
        CHECK(wm.IsTilePassable({4.5f, 8.5f}, ship));
        CHECK_FALSE(wm.IsTilePassable({9.5f, 8.5f}, ship));
        CHECK_FALSE(wm.IsTilePassable({12.5f, 8.5f}, ship));
    }

    // Moving a ship stays on water and refuses to sail across the shoreline onto dry land.
    wm.SetVehicle(bof3::world::WorldVehicle::Ship);
    wm.SetPosition({6.5f, 8.5f});
    (void)wm.Step({.move_x = 1.0f, .encounter_rate_scale = 0.0f}, 0.1);
    CHECK(wm.LeaderPosition().x == doctest::Approx(7.5f));
    (void)wm.Step({.move_x = 1.0f, .encounter_rate_scale = 0.0f}, 0.1);
    CHECK(wm.LeaderPosition().x == doctest::Approx(7.5f));

    // Sea-crossing region (area 104): open water passable, blocked reefs and elevated islands rejected.
    FieldMap sea{};
    sea.width = kW;
    sea.height = kH;
    sea.corner_heights.assign(cells, {0.0f, 0.0f, 0.0f, 0.0f});
    sea.cell_flags.assign(cells, CellFlags::None);
    sea.cell_flags[usize{4u} * kW + 4u] = CellFlags::Blocked;           // reef
    sea.corner_heights[usize{6u} * kW + 6u] = {0.8f, 0.8f, 0.8f, 0.8f}; // dry island
    REQUIRE(wm.EnterRegion(104u, &sea, nullptr));
    CHECK(wm.IsTilePassable({2.5f, 2.5f}, bof3::world::WorldVehicle::BlackShip));
    CHECK_FALSE(wm.IsTilePassable({4.5f, 4.5f}, bof3::world::WorldVehicle::BlackShip));
    CHECK_FALSE(wm.IsTilePassable({6.5f, 6.5f}, bof3::world::WorldVehicle::BlackShip));
}

} // namespace
