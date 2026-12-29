#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/rpg_formulas.hpp>
#include <bof3/systems/core/scenario_state.hpp>
#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/party/personal_actions.hpp>
#include <bof3/systems/party/progression_rules.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <vector>

namespace core_rules_test_section {

namespace {

using namespace bof3;

// --- RPG formulas ---

TEST_CASE("RPG formulas cover EXP curves, resistance/percent clamping, level delta, and dragon affinity") {
    constexpr std::array<u16, 4u> kIntervals{10u, 25u, 40u, 60u};
    CHECK(ExpForLevel(kIntervals, 0u) == 0);
    CHECK(ExpForLevel(kIntervals, 3u) == 75);
    CHECK(ExpForLevel(kIntervals, 99u) == 135);
    CHECK(ExpForLevel(kIntervals, 100u) == -1);
    CHECK(ExpForLevelUnlocked(kIntervals, 4) == 135);
    CHECK(ExpForLevelUnlocked(kIntervals, 100) > ExpForLevelUnlocked(kIntervals, 99));
    CHECK(ExpForLevelUnlocked(kIntervals, 999) > ExpForLevelUnlocked(kIntervals, 250));

    u8 rank = 2u;
    CHECK(ApplyResistanceDelta(rank, 10) == 1);
    CHECK(rank == 6u);
    CHECK(ApplyResistanceDelta(rank, 1) == 0);
    CHECK(ApplyResistanceDelta(rank, -1) == 0);
    rank = 1u;
    CHECK(ApplyResistanceDelta(rank, -5) == 1);
    CHECK(rank == 0u);
    CHECK(ApplyResistanceDelta(rank, 0) == 1);
    CHECK(rank == 7u);
    CHECK(ApplyResistanceDelta(rank, 0) == 0);

    u8 pct = 50u;
    CHECK(ApplyPercentDelta(pct, 20u) == 1u);
    CHECK(pct == 70u);
    CHECK(ApplyPercentDelta(pct, 60u) == 1u); // wraps negative as i8 -> 0
    CHECK(pct == 0u);
    pct = 95u;
    CHECK(ApplyPercentDelta(pct, 10u) == 1u);
    CHECK(pct == 100u);
    CHECK(ApplyPercentDelta(pct, 5u) == 0u);

    CHECK(LevelUpStatDelta(5, 2) == 7);
    CHECK(LevelUpStatDelta(2, -5) == 0);
    CHECK(DragonAffinityBonus(-10) == -5);
    CHECK(DragonAffinityBonus(-1) == -2);
    CHECK(DragonAffinityBonus(0) == 0);
    CHECK(DragonAffinityBonus(1) == 3);
    CHECK(DragonAffinityBonus(9) == 6);
}

TEST_CASE("RPG formulas resolve elemental damage, mental precedence, holy healing, and dragon sprite slots") {
    const std::array<u8, kElementRankCount> primary{0u, 2u, 6u, 7u, 99u, 2u, 2u, 2u, 2u};
    CHECK(ElementDamagePercent(primary, kElementFire) == 300);
    CHECK(ElementDamagePercent(primary, kElementFrost | kElementEarth) == 0);
    CHECK(ElementDamagePercent(primary, kElementEarth) == -100);
    CHECK(ElementDamagePercent(primary, kElementWind) == 100);
    CHECK(ElementDamagePercent(primary, kElementHoly | kElementPsionic) == 0);

    const std::array<u8, kElementRankCount> mental{2u, 2u, 2u, 2u, 2u, 2u, 1u, 3u, 7u};
    CHECK(ElementStatusHitPercent(mental, kElementFire) == -1);
    CHECK(ElementStatusHitPercent(mental, kElementPsionic | kElementStatus) == 75);
    CHECK(ElementStatusHitPercent(mental, kElementPsionic | kElementDeath) == 0);
    CHECK(ElementMentalDamagePercent(mental, kElementPsionic) == 200);
    CHECK(ElementMentalDamagePercent(mental, kElementPsionic | kElementDeath) == -100);

    std::array<u8, kElementRankCount> ranks{};
    ranks.fill(2u);
    ranks[kRankIndexHoly] = 1u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == 200);
    ranks[kRankIndexHoly] = 0u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == -1);
    ranks[kRankIndexHoly] = 99u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == 0);

    CHECK(CalculateHealAmount(50u, 100u, 5u) == -100);
    CHECK(CalculateHealAmount(50u, 100u, 6u) == -200);
    CHECK(CalculateHealAmount(50u, 100u, 3u) == 0);
    CHECK(CalculateHealAmount(50u, 100u, 2u) == 100);
    CHECK(CalculateHealAmount(50u, 100u, 42u) == -100);

    CHECK(DragonSpriteSlot("whelp", "") == kSlotWhelp);
    CHECK(DragonSpriteSlot("kaiser_controlled", "") == kSlotKaiser);
    CHECK(DragonSpriteSlot("whelp", "frost_tiamat") == kSlotTiamatAlt);
    CHECK(DragonSpriteSlot("frost_pygmy", "") == kSlotPygmyAlt);
    CHECK(DragonSpriteSlot("frost_custom", "") == kSlotDragonAlt);
    CHECK(DragonSpriteSlot("thunder_custom", "") == kSlotPygmyAlt);
    CHECK(DragonSpriteSlot("unknown_form", "") == kNoDragonSpriteSlot);
}

// --- Cooked content ---

TEST_CASE("Cooked content round-trips header, catalog, images, and animation shards") {
    CookedContentHeader hdr{};
    hdr.area_count = 3u;
    hdr.enemy_anim_shard_count = 2u;
    const auto hdr_bytes = EncodeCookedHeader(hdr);
    const auto decoded_hdr = DecodeCookedHeader(hdr_bytes);
    REQUIRE(decoded_hdr.has_value());
    CHECK(decoded_hdr->schema == GameContent::kSchema);
    CHECK(decoded_hdr->area_count == 3u);
    CHECK(decoded_hdr->enemy_anim_shard_count == 2u);
    CHECK_FALSE(DecodeCookedHeader(ByteSpan{hdr_bytes.data(), 4u}).has_value());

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
    CHECK(dst.system_messages == src.system_messages);
    REQUIRE(dst.items.size() == 1u);
    CHECK(dst.items[0].name == "Herb");
    REQUIRE(dst.enemy_catalog.size() == 1u);
    CHECK(dst.enemy_catalog[0].id == 12u);
    CHECK(dst.score_media_ids == std::vector<u32>{11u});
    CHECK(dst.battle_media_ids == std::vector<u32>{21u});
    CHECK(dst.xa_media_ids == std::vector<u32>{31u, 32u});

    sim::RenderImage img{};
    img.width = 1u;
    img.height = 1u;
    img.rgba = {byte{255}, byte{128}, byte{64}, byte{255}};
    const auto img_out = DecodeRenderImageTable(EncodeRenderImageTable(std::vector<sim::RenderImage>{{}, img}, true));
    REQUIRE(img_out.has_value());
    REQUIRE(img_out->size() == 2u);
    CHECK((*img_out)[0].width == 0u);
    CHECK((*img_out)[1].rgba == img.rgba);

    BattleAnimation anim{};
    anim.idle.frames.push_back(img);
    anim.idle.steps.push_back(BattleStep{.end_tick = 8u, .frame = 0u});
    const auto shards = EncodeBattleAnimationShards(std::vector<BattleAnimation>{{}, anim}, 1u);
    REQUIRE(shards.size() == 1u);
    std::vector<BattleAnimation> decoded_anims;
    REQUIRE(DecodeBattleAnimationShard(shards[0], decoded_anims).has_value());
    REQUIRE(decoded_anims.size() == 2u);
    CHECK(decoded_anims[1].idle.steps.size() == 1u);
}

TEST_CASE("Cooked content round-trips FieldMap with false-branch patches, tile anims, and placements") {
    FieldMap area{};
    area.area_id = "area024";
    area.display_name = "Dauna Mine";
    area.width = 2u;
    area.height = 1u;
    area.tiles = {0u, 0x10u};
    area.cell_codes = {0x01u, 0x21u};
    area.setup_lists = {{0x01u, 0xFFu}};
    area.corner_heights = {{0.0f, 0.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.5f, 0.5f}};
    area.lifted_corner_heights = {{1.0f, 1.0f, 1.0f, 1.0f}, {1.5f, 1.5f, 1.5f, 1.5f}};
    area.cell_flags = {CellFlags::None, CellFlags::Blocked};
    area.grid = {1u, 2u};
    area.cell_patches.push_back(CellPatch{
        .x = 1u,
        .y = 0u,
        .gate = 0xFC01u,
        .grid = 3u,
        .code = 0x00u,
        .flags = CellFlags::None,
        .corners = {0.25f, 0.25f, 0.25f, 0.25f},
        .has_corners = true,
        .has_false_branch = true,
        .false_grid = 4u,
        .false_code = 0x10u,
        .false_flags = CellFlags::Blocked,
        .false_corners = {0.75f, 0.75f, 0.75f, 0.75f},
        .false_has_corners = true,
    });
    area.animations.push_back(TileAnimation{
        .slot = 1u,
        .period = 4u,
        .frames = {{1u, 2u}, {3u, 3u}},
        .gate_kind = TileAnimGate::LookOrShop,
        .gate_flag = 0xFC01u,
    });
    Placement npc{};
    npc.id = 9u;
    npc.talk_ref = 0x8000u;
    npc.script_program = {0x10u, 0x03u};
    area.placements.push_back(npc);

    const auto decoded = DecodeFieldMap(EncodeFieldMap(area));
    REQUIRE(decoded.has_value());
    CHECK(decoded->cell_codes == area.cell_codes);
    CHECK(decoded->setup_lists == area.setup_lists);
    REQUIRE(decoded->cell_patches.size() == 1u);
    CHECK(decoded->cell_patches[0].has_false_branch);
    CHECK(decoded->cell_patches[0].false_grid == 4u);
    CHECK(decoded->cell_patches[0].false_code == 0x10u);
    CHECK(decoded->cell_patches[0].false_flags == CellFlags::Blocked);
    CHECK(decoded->cell_patches[0].false_has_corners);
    CHECK(decoded->cell_patches[0].false_corners[0] == doctest::Approx(0.75f));
    REQUIRE(decoded->animations.size() == 1u);
    CHECK(decoded->animations[0].gate_kind == TileAnimGate::LookOrShop);
    CHECK(decoded->animations[0].gate_flag == 0xFC01u);
    REQUIRE(decoded->placements.size() == 1u);
    CHECK(decoded->placements[0].talk_ref == 0x8000u);
    CHECK(decoded->placements[0].script_program == std::vector<u8>{0x10u, 0x03u});
}

} // namespace

} // namespace core_rules_test_section

namespace party_rules_test_section {

namespace {

using namespace bof3;

// --- Character stats & saturating arithmetic ---

TEST_CASE("CharacterStats defaults, StatCaps normalization, and Classic ceilings") {
    const CharacterStats wide{
        .hp = 5000,
        .ap = 5000,
        .strength = 5000,
        .defense = 5000,
        .agility = 5000,
        .intelligence = 5000,
        .level = 500,
        .experience = 1'000'000,
    };
    CHECK(CharacterStats{}.Valid());
    const auto preserved = StatCaps{}.Apply(wide);
    CHECK(preserved.hp == 5000);
    CHECK(preserved.level == 500);
    CHECK(preserved.experience == 1'000'000);

    const StatCaps classic{.hp = 999, .strength = 999, .level = 99};
    REQUIRE(classic.Valid());
    const auto capped = classic.Apply(wide);
    CHECK(capped.hp == 999);
    CHECK(capped.strength == 999);
    CHECK(capped.level == 99);
    CHECK(capped.ap == 5000);
    CHECK(capped.defense == 5000);

    CHECK_FALSE(StatCaps{.hp = -1}.Valid());
    CHECK_FALSE(StatCaps{.experience = -1}.Valid());

    const StatCaps caps{.hp = 40,
                        .ap = 20,
                        .strength = 30,
                        .defense = 25,
                        .agility = 15,
                        .intelligence = 10,
                        .level = 5,
                        .experience = 200};
    const auto norm = caps.Apply(CharacterStats{.hp = -5,
                                                .ap = 100,
                                                .strength = 30,
                                                .defense = 26,
                                                .agility = 0,
                                                .intelligence = -1,
                                                .level = 0,
                                                .experience = 500});
    CHECK(norm.Valid());
    CHECK(norm.hp == 0);
    CHECK(norm.ap == 20);
    CHECK(norm.defense == 25);
    CHECK(norm.intelligence == 0);
    CHECK(norm.level == 1);
    CHECK(norm.experience == 200);
}

TEST_CASE("Saturating arithmetic covers overflow boundaries") {
    constexpr auto kMax = std::numeric_limits<i64>::max();
    constexpr auto kMin = std::numeric_limits<i64>::min();
    static_assert(SaturatingAdd(kMax, 1) == kMax);
    static_assert(SaturatingAdd(kMin, -1) == kMin);
    static_assert(SaturatingMul(kMax, 2) == kMax);
    static_assert(SaturatingMul(kMin, -1) == kMax);

    CHECK(SaturatingAdd(kMax, kMax) == kMax);
    CHECK(SaturatingAdd(kMin, kMin) == kMin);
    CHECK(SaturatingAdd(kMax, kMin) == -1);
    CHECK(SaturatingMul(kMax, -1) == -kMax);
    CHECK(SaturatingMul(-2, kMin) == kMax);
    CHECK(SaturatingMul(kMin, kMin) == kMax);
    CHECK(SaturatingMul(0, kMin) == 0);
    CHECK(SaturatingMul(-3, -7) == 21);
    CHECK(SaturatingMul(-3, 7) == -21);
}

TEST_CASE("Experience, stat gains, and atomic LevelUp enforce caps and reject invalid updates") {
    constexpr auto kMax = std::numeric_limits<i64>::max();
    CharacterStats stats{
        .hp = 100, .ap = 20, .strength = 10, .defense = 8, .agility = 12, .intelligence = 14, .level = 1};

    CHECK(AddExperience(stats, -10) == 0);
    CHECK(AddExperience(stats, 150) == 150);
    CHECK(AddExperience(stats, 100, StatCaps{.experience = 200}) == 50);
    CHECK(AddExperience(stats, 100, StatCaps{.experience = 200}) == 0);

    CharacterStats near_limit{.experience = kMax - 5};
    CHECK(AddExperience(near_limit, 100) == 5);
    CHECK(near_limit.experience == kMax);

    const StatCaps caps{.hp = 150, .ap = 30, .strength = 15, .defense = 20, .agility = 12, .intelligence = 14};
    const auto applied = ApplyGain(
        stats, StatGain{.hp = 100, .ap = 5, .strength = 5, .defense = 50, .agility = 1, .intelligence = 1}, caps);
    CHECK(applied.hp == 50);
    CHECK(applied.defense == 12);
    CHECK(applied.agility == 0);
    CHECK(stats.hp == 150);
    CHECK(stats.defense == 20);

    CharacterStats near_max{.hp = kMax - 2};
    CHECK(ApplyGain(near_max, StatGain{.hp = 10}).hp == 2);
    CHECK(near_max.hp == kMax);
    CHECK(ApplyGain(near_max, StatGain{.hp = -1}).hp == 0);
    CHECK(near_max.hp == kMax);

    CharacterStats lv{.hp = 40, .ap = 8, .strength = 5, .defense = 4, .agility = 6, .intelligence = 3};
    const StatGain gain{.hp = 7, .ap = 2, .strength = 1, .defense = 2, .agility = 1, .intelligence = 2};
    CHECK(LevelUp(lv, gain));
    CHECK(lv.level == 2);
    CHECK(lv.hp == 47);
    CHECK_FALSE(LevelUp(lv, gain, StatCaps{.level = 2}));
    CHECK(lv.level == 2);
    CHECK(lv.hp == 47);
    CHECK_FALSE(LevelUp(lv, StatGain{.strength = -1}));
    CharacterStats max_lv{.level = kMax};
    CHECK_FALSE(LevelUp(max_lv, gain));
}

// --- Progression caps ---

TEST_CASE("Progression inherits caps, widens on opt-in, and preserves signed/scaled boundaries") {
    const Progression vanilla{};
    CHECK(vanilla.Valid());
    CHECK(vanilla.HpCap(999) == 999);

    const Progression widened{.hp_limit = 0, .ap_limit = 0, .stat_limit = 0};
    CHECK(widened.Valid());
    CHECK(widened.HpCap(999) == 65535);
    CHECK(Progression{.hp_limit = 5000, .ap_limit = 4000, .stat_limit = 3000}.StatCap(999) == 3000);
    CHECK_FALSE(Progression{.hp_limit = 65536}.Valid());
    CHECK(Progression{.stat_limit = 65535}.Valid());

    u16 value = 998;
    CHECK(vanilla.AddCappedStat(value, 500, 999) == 1);
    CHECK(value == 999);
    CHECK(vanilla.AddCappedStat(value, 1, 999) == 0);
    value = 60000;
    CHECK(widened.AddCappedStat(value, 10000, 999) == 1);
    CHECK(value == 65535);
    value = 100;
    CHECK(widened.AddCappedStat(value, -200, 999) == 1);
    CHECK(value == 0);

    value = 998;
    CHECK(vanilla.AddStat(value, 2, 999) == 1);
    CHECK(value == 999);
    value = 5;
    CHECK(vanilla.AddStat(value, -10, 999) == -5);
    CHECK(value == 0);
    value = 60000;
    CHECK(widened.AddStat(value, 10000, 999) == 5535);
    CHECK(value == 65535);

    CHECK(vanilla.GainHp(900, 200, 999) == 999);
    CHECK(vanilla.GainStat(5000, 0, 999) == 999);
    CHECK(widened.GainStat(5000, 100, 999) == 5100);
    CHECK(vanilla.ScaleStat(600, 200, 999) == 999);
    CHECK(vanilla.ScaleStat(-5, 100, 999) == 0);
    CHECK(widened.ScaleStat(600, 200, 999) == 1200);
    CHECK(widened.ScaleStat(40000, 200, 999) == 65535);
    CHECK(vanilla.ClampStat(1200, 999) == 999);
    CHECK(widened.ClampStat(70000u, 999) == 65535);
}

// --- Personal actions ---

TEST_CASE("PersonalActionRules route profiles, turns, action specs, and kick classifiers") {
    const auto nina_child = PersonalActionRules::RouteProfile(CharacterForm::NinaChild);
    CHECK(nina_child.kind == FieldTurnKind::Turn);
    CHECK(nina_child.facing_back == PersonalActionRules::kFacingUp);
    CHECK(nina_child.facing_away == PersonalActionRules::kFacingLeft);
    CHECK(nina_child.finish == FieldTurnFinish::EndRoute);
    CHECK(PersonalActionRules::RouteProfile(CharacterForm::Peco).finish == FieldTurnFinish::LoopAnimation);

    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuAdult, 3, PersonalActionRules::kScenarioMyriaStation,
                                              false, 3, false)
              .clear_mode);
    const auto solo_right = PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, true, 1, false);
    CHECK(solo_right.target_facing == PersonalActionRules::kFacingRight);
    CHECK(solo_right.arrival_script == 0x50);
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, false).arrival_script == 0x52);
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, true).arrival_script == 0x40);
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, false, 1, false).arrival_script == 0x41);

    const auto begin50 = PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 3, 3, 2, 1, 0x50);
    CHECK(begin50.action == PersonalActionRules::TurnAction::BeginScript);
    CHECK(begin50.begin_code == 2);
    const auto select52 = PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 5, 5, 2, 1, 0x52);
    CHECK(select52.action == PersonalActionRules::TurnAction::SelectScript);
    const auto rot = PersonalActionRules::AdvanceRouteTurn(CharacterForm::Garr, 0, 3, 1, -1, 0);
    CHECK(rot.action == PersonalActionRules::TurnAction::Rotate);
    CHECK(rot.direction == 7);

    CHECK(PersonalActionRules::ActionProfile(CharacterForm::RyuChild).cue_scale == 10);
    CHECK(PersonalActionRules::ActionProfile(CharacterForm::RyuAdult).adult_height_check);
    const auto teepo = PersonalActionRules::ActionProfile(CharacterForm::Teepo);
    CHECK(teepo.kind == PersonalActionKind::PersonalKick);
    CHECK(teepo.windup_ticks == 8);
    CHECK_FALSE(teepo.has_cue);
    const auto peco = PersonalActionRules::ActionProfile(CharacterForm::Peco);
    CHECK(peco.windup_ticks == 11);
    CHECK(peco.has_clearance_check);

    for (i32 cell = 0; cell < 256; ++cell) {
        const auto kind = PersonalActionRules::ClassifyKickCell(cell);
        const bool is_debris = cell == 0xF0 || cell == 0xF1 || cell == 0xF4;
        const bool is_tree = cell == 0xF6 || cell == 0xF7;
        auto expected_kind = PersonalActionRules::KickCellKind::None;
        if (is_debris) {
            expected_kind = PersonalActionRules::KickCellKind::Debris;
        } else if (is_tree) {
            expected_kind = PersonalActionRules::KickCellKind::BerryTree;
        }
        CHECK(kind == expected_kind);
        CHECK(PersonalActionRules::CellBlocksKick(cell) == (is_debris || is_tree));
    }
    for (u32 roll = 0; roll < 16; ++roll) {
        auto expected = PersonalActionRules::BerryOutcome::Caterpillar;
        if (roll < 7) {
            expected = PersonalActionRules::BerryOutcome::Berries;
        } else if (roll < 12) {
            expected = PersonalActionRules::BerryOutcome::Empty;
        }
        CHECK(PersonalActionRules::KickBerryOutcome(roll) == expected);
    }
    CHECK_FALSE(PersonalActionRules::KickDebrisBonus(5));
    CHECK(PersonalActionRules::KickDebrisBonus(6));
    CHECK(PersonalActionRules::MakeSpawnParams(false).z_offset == 0x100);
    CHECK(PersonalActionRules::MakeSpawnParams(true).link == 1);
}

} // namespace

} // namespace party_rules_test_section
