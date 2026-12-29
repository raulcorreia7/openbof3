#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/rpg_formulas.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/core/scenario_state.hpp>
#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/party/personal_actions.hpp>
#include <bof3/systems/party/progression_rules.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include <array>
#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using namespace bof3;

TEST_CASE("Script compatibility rules accept control callbacks and preserve signed damage") {
    sim::SimRuntime runtime;
    auto& rules = runtime.Rules();
    bof3::core::RegisterLuauRulePipelines(rules);
    constexpr ::core::StrID damage{"bof3.damage_limit"};
    REQUIRE(rules.find<sim::LuauRuleContext>(damage) != nullptr);
    sim::LuauHost vm{runtime};
    std::array<sim::ModScriptSet, 1u> mods{};
    mods.front().mod_id = "damage_policy";
    mods.front().control_luau = R"(
        rules.add("bof3.damage_limit", "signed", "after", 10, function(value, cancelled)
            return math.clamp(value, -42, 42), cancelled
        end)
    )";
    REQUIRE(vm.RunStage1Data(mods).has_value());
    REQUIRE(vm.RunStage2Control(mods).has_value());
    CHECK(bof3::core::EvaluateLuauRule(&rules, damage, -80.0).value == -42.0);
    CHECK(bof3::core::EvaluateLuauRule(&rules, damage, 80.0).value == 42.0);
    CHECK(bof3::core::EvaluateLuauRule(&rules, damage, 7.0).value == 7.0);
    // EvaluateArenaRule bridges to LuauRuleContext when no C++ ArenaRuleContext callback is registered.
    bof3::core::FrameArena arena{4096u};
    CHECK(bof3::core::EvaluateArenaRule(rules, arena, damage, 80.0).value == 42.0);
}

TEST_CASE("RPG formulas: EXP, clamping, affinity, elemental/mental/holy tables, heal, and dragon slots") {
    constexpr std::array<u16, 4u> kInt{10u, 25u, 40u, 60u};
    CHECK((ExpForLevel(kInt, 0u) == 0 && ExpForLevel(kInt, 3u) == 75 && ExpForLevel(kInt, 99u) == 135 &&
           ExpForLevel(kInt, 100u) == -1));
    CHECK((ExpForLevelUnlocked(kInt, 4) == 135 && ExpForLevelUnlocked(kInt, 100) > ExpForLevelUnlocked(kInt, 99) &&
           ExpForLevelUnlocked(kInt, 999) > ExpForLevelUnlocked(kInt, 250)));

    u8 rank = 2u;
    CHECK((ApplyResistanceDelta(rank, 10) == 1 && rank == 6u && ApplyResistanceDelta(rank, 1) == 0 &&
           ApplyResistanceDelta(rank, -1) == 0));
    rank = 1u;
    CHECK((ApplyResistanceDelta(rank, -5) == 1 && rank == 0u && ApplyResistanceDelta(rank, 0) == 1 && rank == 7u &&
           ApplyResistanceDelta(rank, 0) == 0));

    u8 pct = 50u;
    CHECK((ApplyPercentDelta(pct, 20u) == 1u && pct == 70u && ApplyPercentDelta(pct, 60u) == 1u && pct == 0u));
    pct = 95u;
    CHECK((ApplyPercentDelta(pct, 10u) == 1u && pct == 100u && ApplyPercentDelta(pct, 5u) == 0u));

    CHECK((LevelUpStatDelta(5, 2) == 7 && LevelUpStatDelta(2, -5) == 0));
    CHECK((DragonAffinityBonus(-10) == -5 && DragonAffinityBonus(-1) == -2 && DragonAffinityBonus(0) == 0 &&
           DragonAffinityBonus(1) == 3 && DragonAffinityBonus(9) == 6));

    const std::array<u8, kElementRankCount> pri{0u, 2u, 6u, 7u, 99u, 2u, 2u, 2u, 2u};
    CHECK((ElementDamagePercent(pri, kElementFire) == 300 &&
           ElementDamagePercent(pri, kElementFrost | kElementEarth) == 0 &&
           ElementDamagePercent(pri, kElementEarth) == -100 && ElementDamagePercent(pri, kElementWind) == 100 &&
           ElementDamagePercent(pri, kElementHoly | kElementPsionic) == 0));

    const std::array<u8, kElementRankCount> men{2u, 2u, 2u, 2u, 2u, 2u, 1u, 3u, 7u};
    CHECK((ElementStatusHitPercent(men, kElementFire) == -1 &&
           ElementStatusHitPercent(men, kElementPsionic | kElementStatus) == 75 &&
           ElementStatusHitPercent(men, kElementPsionic | kElementDeath) == 0 &&
           ElementMentalDamagePercent(men, kElementPsionic) == 200 &&
           ElementMentalDamagePercent(men, kElementPsionic | kElementDeath) == -100));

    std::array<u8, kElementRankCount> ranks{};
    ranks.fill(2u);
    ranks[kRankIndexHoly] = 1u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == 200);
    ranks[kRankIndexHoly] = 0u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == -1);
    ranks[kRankIndexHoly] = 99u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == 0);

    CHECK((CalculateHealAmount(50u, 100u, 5u) == -100 && CalculateHealAmount(50u, 100u, 6u) == -200 &&
           CalculateHealAmount(50u, 100u, 3u) == 0 && CalculateHealAmount(50u, 100u, 2u) == 100 &&
           CalculateHealAmount(50u, 100u, 42u) == -100));

    CHECK((DragonSpriteSlot("whelp", "") == kSlotWhelp && DragonSpriteSlot("kaiser_controlled", "") == kSlotKaiser &&
           DragonSpriteSlot("whelp", "frost_tiamat") == kSlotTiamatAlt &&
           DragonSpriteSlot("frost_pygmy", "") == kSlotPygmyAlt &&
           DragonSpriteSlot("frost_custom", "") == kSlotDragonAlt &&
           DragonSpriteSlot("thunder_custom", "") == kSlotPygmyAlt &&
           DragonSpriteSlot("unknown_form", "") == kNoDragonSpriteSlot));
}

TEST_CASE("Cooked content round-trips header, catalog, images, animation shards, and FieldMap") {
    const auto hdr_b = EncodeCookedHeader(CookedContentHeader{.area_count = 3u, .enemy_anim_shard_count = 2u});
    const auto hdr = DecodeCookedHeader(hdr_b);
    CHECK((hdr.has_value() && hdr->schema == GameContent::kSchema && hdr->area_count == 3u &&
           hdr->enemy_anim_shard_count == 2u));
    CHECK_FALSE(DecodeCookedHeader(ByteSpan{hdr_b.data(), 4u}).has_value());

    GameContent src{};
    src.system_messages = {"", "Found {item}!", "{zenny} zenny"};
    src.items.push_back(Item{.name = "Herb", .id = 1u, .category = 0u, .price = 10, .pwr = 0, .def = 0, .agl = 0});
    src.abilities.push_back(Ability{.name = "Flare",
                                    .id = 7u,
                                    .cost = 6u,
                                    .power = 20u,
                                    .elements = 0u,
                                    .type = 0u,
                                    .flags = 0u,
                                    .ability_flags = 0u});
    src.stores.push_back(Shop{.slots = {{0u, 1u}, {1u, 3u}}});
    src.enemy_catalog.push_back(Enemy{
        .name = "Eye Goo", .id = 12u, .hp = 24, .pwr = 6, .def = 2, .agl = 4, .xp = 8, .money = 5, .sprite_id = 12u});
    src.area_manifest.push_back(AreaEntry{.area_id = "area024", .emi_path = "AREA024.EMI", .index = 24u});
    src.scores = {"bgm01"};
    src.score_media_ids = {11u};
    src.battle_packages = {"btl01"};
    src.battle_media_ids = {21u};
    src.xa_media_ids = {31u, 32u};
    GameContent dst{};
    REQUIRE(DecodeCookedCatalog(EncodeCookedCatalog(src), dst).has_value());
    CHECK((dst.system_messages == src.system_messages && dst.items.size() == 1u && dst.items[0].name == "Herb" &&
           dst.enemy_catalog[0].id == 12u && dst.score_media_ids == std::vector<u32>{11u} &&
           dst.battle_media_ids == std::vector<u32>{21u} && dst.xa_media_ids == std::vector<u32>{31u, 32u}));

    sim::RenderImage img{};
    img.width = 1u;
    img.height = 1u;
    img.rgba = {byte{255}, byte{128}, byte{64}, byte{255}};
    const auto img_out = DecodeRenderImageTable(EncodeRenderImageTable(std::vector<sim::RenderImage>{{}, img}, true));
    CHECK(
        (img_out.has_value() && img_out->size() == 2u && (*img_out)[0].width == 0u && (*img_out)[1].rgba == img.rgba));

    BattleAnimation anim{};
    anim.idle.frames.push_back(img);
    anim.idle.steps.push_back(BattleStep{.end_tick = 8u, .frame = 0u});
    const auto shards = EncodeBattleAnimationShards(std::vector<BattleAnimation>{{}, anim}, 1u);
    std::vector<BattleAnimation> da;
    REQUIRE((shards.size() == 1u && DecodeBattleAnimationShard(shards[0], da).has_value()));
    CHECK((da.size() == 2u && da[1].idle.steps.size() == 1u));

    FieldMap area{};
    area.area_id = "area024";
    area.display_name = "Dauna Mine";
    area.width = 2u;
    area.height = 1u;
    area.tiles = {0u, 0x10u};
    area.cell_codes = {0x01u, 0x21u};
    area.setup_lists = {{0x01u, 0xFFu}};
    area.corner_heights = {{0, 0, 0, 0}, {0.5f, 0.5f, 0.5f, 0.5f}};
    area.lifted_corner_heights = {{1, 1, 1, 1}, {1.5f, 1.5f, 1.5f, 1.5f}};
    area.cell_flags = {CellFlags::None, CellFlags::Blocked};
    area.grid = {1u, 2u};
    area.cell_patches.push_back(CellPatch{.x = 1u,
                                          .y = 0u,
                                          .gate = 0xFC01u,
                                          .grid = 3u,
                                          .code = 0u,
                                          .flags = CellFlags::None,
                                          .corners = {0.25f, 0.25f, 0.25f, 0.25f},
                                          .has_corners = true,
                                          .has_false_branch = true,
                                          .false_grid = 4u,
                                          .false_code = 0x10u,
                                          .false_flags = CellFlags::Blocked,
                                          .false_corners = {0.75f, 0.75f, 0.75f, 0.75f},
                                          .false_has_corners = true});
    area.animations.push_back(TileAnimation{.slot = 1u,
                                            .period = 4u,
                                            .frames = {{1u, 2u}, {3u, 3u}},
                                            .gate_kind = TileAnimGate::LookOrShop,
                                            .gate_flag = 0xFC01u});
    Placement npc{};
    npc.id = 9u;
    npc.talk_ref = 0x8000u;
    npc.script_program = {0x10u, 0x03u};
    area.placements.push_back(npc);
    const auto dec = DecodeFieldMap(EncodeFieldMap(area));
    REQUIRE(dec.has_value());
    CHECK((dec->cell_codes == area.cell_codes && dec->setup_lists == area.setup_lists &&
           dec->cell_patches[0].has_false_branch && dec->cell_patches[0].false_grid == 4u &&
           dec->cell_patches[0].false_code == 0x10u && dec->cell_patches[0].false_flags == CellFlags::Blocked &&
           dec->cell_patches[0].false_corners[0] == doctest::Approx(0.75f) &&
           dec->animations[0].gate_kind == TileAnimGate::LookOrShop && dec->animations[0].gate_flag == 0xFC01u &&
           dec->placements[0].talk_ref == 0x8000u &&
           dec->placements[0].script_program == std::vector<u8>{0x10u, 0x03u}));
}

TEST_CASE("CharacterStats, saturating math, LevelUp, Progression caps, and PersonalActionRules") {
    constexpr auto kMax = std::numeric_limits<i64>::max();
    constexpr auto kMin = std::numeric_limits<i64>::min();
    static_assert(SaturatingAdd(kMax, 1) == kMax && SaturatingAdd(kMin, -1) == kMin && SaturatingMul(kMax, 2) == kMax &&
                  SaturatingMul(kMin, -1) == kMax);
    CHECK((SaturatingAdd(kMax, kMax) == kMax && SaturatingAdd(kMin, kMin) == kMin && SaturatingAdd(kMax, kMin) == -1 &&
           SaturatingMul(kMax, -1) == -kMax && SaturatingMul(-2, kMin) == kMax && SaturatingMul(kMin, kMin) == kMax &&
           SaturatingMul(0, kMin) == 0 && SaturatingMul(-3, -7) == 21 && SaturatingMul(-3, 7) == -21));

    const CharacterStats wide{.hp = 5000,
                              .ap = 5000,
                              .strength = 5000,
                              .defense = 5000,
                              .agility = 5000,
                              .intelligence = 5000,
                              .level = 500,
                              .experience = 1'000'000};
    CHECK((CharacterStats{}.Valid() && StatCaps{}.Apply(wide).hp == 5000 && !StatCaps{.hp = -1}.Valid() &&
           !StatCaps{.experience = -1}.Valid()));
    const auto capped = StatCaps{.hp = 999, .strength = 999, .level = 99}.Apply(wide);
    CHECK((capped.hp == 999 && capped.strength == 999 && capped.level == 99 && capped.ap == 5000));
    const auto norm = StatCaps{.hp = 40,
                               .ap = 20,
                               .strength = 30,
                               .defense = 25,
                               .agility = 15,
                               .intelligence = 10,
                               .level = 5,
                               .experience = 200}
                          .Apply({.hp = -5,
                                  .ap = 100,
                                  .strength = 30,
                                  .defense = 26,
                                  .agility = 0,
                                  .intelligence = -1,
                                  .level = 0,
                                  .experience = 500});
    CHECK((norm.Valid() && norm.hp == 0 && norm.ap == 20 && norm.defense == 25 && norm.intelligence == 0 &&
           norm.level == 1 && norm.experience == 200));

    CharacterStats st{.hp = 100, .ap = 20, .strength = 10, .defense = 8, .agility = 12, .intelligence = 14, .level = 1};
    CHECK((AddExperience(st, -10) == 0 && AddExperience(st, 150) == 150 &&
           AddExperience(st, 100, {.experience = 200}) == 50 && AddExperience(st, 100, {.experience = 200}) == 0));
    CharacterStats near{.hp = kMax - 2, .experience = kMax - 5};
    CHECK((AddExperience(near, 100) == 5 && near.experience == kMax && ApplyGain(near, {.hp = 10}).hp == 2 &&
           ApplyGain(near, {.hp = -1}).hp == 0));
    const auto app = ApplyGain(st, {.hp = 100, .ap = 5, .strength = 5, .defense = 50, .agility = 1, .intelligence = 1},
                               {.hp = 150, .ap = 30, .strength = 15, .defense = 20, .agility = 12, .intelligence = 14});
    CHECK((app.hp == 50 && app.defense == 12 && app.agility == 0 && st.hp == 150 && st.defense == 20));
    CharacterStats lv{.hp = 40, .ap = 8, .strength = 5, .defense = 4, .agility = 6, .intelligence = 3};
    const StatGain gain{.hp = 7, .ap = 2, .strength = 1, .defense = 2, .agility = 1, .intelligence = 2};
    CHECK((LevelUp(lv, gain) && lv.level == 2 && lv.hp == 47 && !LevelUp(lv, gain, {.level = 2}) &&
           !LevelUp(lv, {.strength = -1})));
    CharacterStats max_lv{.level = kMax};
    CHECK_FALSE(LevelUp(max_lv, gain));

    // Progression caps.
    const Progression van{};
    const Progression wid{.hp_limit = 0, .ap_limit = 0, .stat_limit = 0};
    CHECK((van.Valid() && van.HpCap(999) == 999 && wid.HpCap(999) == 65535 &&
           Progression{.hp_limit = 5000, .ap_limit = 4000, .stat_limit = 3000}.StatCap(999) == 3000 &&
           !Progression{.hp_limit = 65536}.Valid() && Progression{.stat_limit = 65535}.Valid()));
    u16 v = 998;
    CHECK((van.AddCappedStat(v, 500, 999) == 1 && v == 999 && van.AddCappedStat(v, 1, 999) == 0));
    v = 60000;
    CHECK((wid.AddCappedStat(v, 10000, 999) == 1 && v == 65535));
    v = 100;
    CHECK((wid.AddCappedStat(v, -200, 999) == 1 && v == 0));
    v = 998;
    CHECK((van.AddStat(v, 2, 999) == 1 && v == 999));
    v = 5;
    CHECK((van.AddStat(v, -10, 999) == -5 && v == 0));
    v = 60000;
    CHECK((wid.AddStat(v, 10000, 999) == 5535 && v == 65535));
    CHECK((van.GainHp(900, 200, 999) == 999 && van.GainStat(5000, 0, 999) == 999 &&
           wid.GainStat(5000, 100, 999) == 5100 && van.ScaleStat(600, 200, 999) == 999 &&
           van.ScaleStat(-5, 100, 999) == 0 && wid.ScaleStat(600, 200, 999) == 1200 &&
           wid.ScaleStat(40000, 200, 999) == 65535 && van.ClampStat(1200, 999) == 999 &&
           wid.ClampStat(70000u, 999) == 65535));

    // Personal actions.
    const auto nc = PersonalActionRules::RouteProfile(CharacterForm::NinaChild);
    CHECK((nc.kind == FieldTurnKind::Turn && nc.facing_back == PersonalActionRules::kFacingUp &&
           nc.facing_away == PersonalActionRules::kFacingLeft && nc.finish == FieldTurnFinish::EndRoute &&
           PersonalActionRules::RouteProfile(CharacterForm::Peco).finish == FieldTurnFinish::LoopAnimation));
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuAdult, 3, PersonalActionRules::kScenarioMyriaStation,
                                              false, 3, false)
              .clear_mode);
    const auto sr = PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, true, 1, false);
    CHECK((sr.target_facing == PersonalActionRules::kFacingRight && sr.arrival_script == 0x50 &&
           PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, false).arrival_script == 0x52 &&
           PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, true).arrival_script == 0x40 &&
           PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, false, 1, false).arrival_script == 0x41));
    CHECK((PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 3, 3, 2, 1, 0x50).action ==
               PersonalActionRules::TurnAction::BeginScript &&
           PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 5, 5, 2, 1, 0x52).action ==
               PersonalActionRules::TurnAction::SelectScript &&
           PersonalActionRules::AdvanceRouteTurn(CharacterForm::Garr, 0, 3, 1, -1, 0).direction == 7));
    CHECK((PersonalActionRules::ActionProfile(CharacterForm::RyuChild).cue_scale == 10 &&
           PersonalActionRules::ActionProfile(CharacterForm::RyuAdult).adult_height_check &&
           PersonalActionRules::ActionProfile(CharacterForm::Teepo).windup_ticks == 8 &&
           PersonalActionRules::ActionProfile(CharacterForm::Peco).has_clearance_check));
    for (i32 c = 0; c < 256; ++c) {
        const bool deb = c == 0xF0 || c == 0xF1 || c == 0xF4;
        const bool tree = c == 0xF6 || c == 0xF7;
        PersonalActionRules::KickCellKind exp = PersonalActionRules::KickCellKind::None;
        if (deb) {
            exp = PersonalActionRules::KickCellKind::Debris;
        } else if (tree) {
            exp = PersonalActionRules::KickCellKind::BerryTree;
        }
        CHECK((PersonalActionRules::ClassifyKickCell(c) == exp &&
               PersonalActionRules::CellBlocksKick(c) == (deb || tree)));
    }
    for (u32 r = 0; r < 16; ++r) {
        PersonalActionRules::BerryOutcome exp = PersonalActionRules::BerryOutcome::Caterpillar;
        if (r < 7) {
            exp = PersonalActionRules::BerryOutcome::Berries;
        } else if (r < 12) {
            exp = PersonalActionRules::BerryOutcome::Empty;
        }
        CHECK(PersonalActionRules::KickBerryOutcome(r) == exp);
    }
    CHECK((!PersonalActionRules::KickDebrisBonus(5) && PersonalActionRules::KickDebrisBonus(6) &&
           PersonalActionRules::MakeSpawnParams(false).z_offset == 0x100 &&
           PersonalActionRules::MakeSpawnParams(true).link == 1));
}

} // namespace
