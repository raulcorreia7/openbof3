#include <bof3/enhanced_services.hpp>
#include <engine/sim/rewind.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>

#include "../src/save_diary.hpp"
#include "../src/session.hpp"

#include <array>
#include <doctest/doctest.h>
#include <limits>

namespace {

using namespace bof3;

void populate(Session& game) {
    game.area = {"cedar_woods", 20, 32, {4.25f, -0.5f, 9.0f}};
    game.roster.formation = FormationKind::Chain;
    game.shop = ShopStock{"market"_id, {{kHerb, 9, 17}, {9001, 25, 0}}};
    game.inventory.zenny = 8'000'000'000;
    game.inventory.items[9001] = 10000;
    game.inventory.items[kHerb] = 2;
    game.notes.stored_skills.insert(1024);
    game.genes.unlock("aurora");

    auto& registry = game.world.registry();
    for (u32 slot = 0; slot < 7; ++slot) {
        const auto member = registry.create();
        auto& stats = registry.emplace<ActorStats>(member);
        stats.level = 500 + slot;
        stats.hp = stats.max_hp = 8'000'000'000 + slot;
        registry.emplace<MemberName>(member, MemberName{"Hero " + std::to_string(slot)});
        registry.emplace<CharacterProgression>(member, CharacterProgression{900'000'000, true, false});
        registry.emplace<AbilityBook>(member, AbilityBook{{10, 90 + static_cast<u64>(slot)}});
        party_add_member(game.world, game.roster, member, slot < 6);
    }
    const auto actor = game.roster.active.at(2);
    registry.emplace<Apprenticeship>(actor, Apprenticeship{"astral", 5, {10}});
    registry.get<ActorStats>(actor).equipment.push_back({"charm"_id, 3002});
    const std::array data{byte{1}, byte{0}, byte{3}};
    game.world.mod_saves().set("story", data);
    game.world.mod_saves().set("bof3.chest.cedar_woods", {});
}

TEST_CASE("SaveDiary preserves uncapped party and stable bytes across world replacement") {
    Session game;
    populate(game);
    const auto saved = write_diary(game);
    REQUIRE_FALSE(saved.empty());

    const auto transient = game.world.registry().create();
    game.world.registry().emplace<engine::sim::Transform>(transient);
    game.inventory.items.clear();
    game.inventory.items[kHerb] = 2;
    game.inventory.items[9001] = 10000;
    CHECK(write_diary(game) == saved);

    Session loaded;
    WorldMapGraph routes;
    CHECK_FALSE(read_diary(loaded, saved, &routes));
    CHECK(loaded.roster.active.empty());
    routes.add_node({"cedar_woods", "Cedar Woods"});
    REQUIRE(read_diary(loaded, saved, &routes));
    REQUIRE(loaded.roster.active.size() == 6);
    REQUIRE(loaded.roster.reserve.size() == 1);
    auto& registry = loaded.world.registry();
    const auto actor = loaded.roster.active.at(2);
    const auto reserve = loaded.roster.reserve.front();
    CHECK(registry.get<MemberName>(reserve).name == "Hero 6");
    CHECK(registry.get<ActorStats>(reserve).level == 506);
    CHECK(registry.get<ActorStats>(reserve).hp == 8'000'000'006);
    CHECK(registry.get<CharacterProgression>(actor).poisoned);
    CHECK(has_ability(registry.get<AbilityBook>(actor), 92));
    CHECK_FALSE(registry.all_of<Apprenticeship>(loaded.roster.active.front()));
    CHECK(registry.get<Apprenticeship>(actor).master_id == "astral");
    CHECK(registry.valid(loaded.world.relations().get_exclusive(actor, kRelApprenticeOf)));
    CHECK(registry.valid(loaded.world.relations().get_exclusive(actor, kRelEquippedIn, "charm"_id)));
    CHECK(loaded.notes.stored_skills.contains(1024));
    CHECK(loaded.genes.has("aurora"));
    CHECK(loaded.shop.entries.at(1).stock == 0);
    CHECK(loaded.world.mod_saves().blobs == game.world.mod_saves().blobs);
    CHECK(write_diary(loaded) == saved);
    REQUIRE(read_diary(loaded, saved));
    CHECK_FALSE(registry.valid(actor));
    CHECK(write_diary(loaded) == saved);
}

TEST_CASE("Campaign progress survives reload and rewind, including field conditions and nested returns") {
    Session game;
    populate(game);
    game.flags.set("ore"_id, 0);
    game.flags.set("debt"_id, -270);
    game.progress.active_scenario_id = "scena00";
    SceneDispatch::advance_chapter(game.progress, "scena01");
    game.set_chapter(7);
    game.story.scene = 19;
    game.story.step = 3;
    game.story.scenario = 0;
    for (u16 i = 0; i < 1024; ++i) game.story.conditions.push_back(i);
    game.dispatch.push_return_point("mine", {12.25f, -1.0f, 4.0f});
    game.dispatch.push_return_point("inn", {3.0f, 0.0f, 7.0f});
    game.dispatch.trigger_gene_found("aurora");
    game.dispatch.inn_rests = 4;
    game.clock.total_ticks = 5'000'000'000;
    game.clock.step(0.1);
    const auto saved = write_diary(game);
    REQUIRE_FALSE(saved.empty());
    game.flags.values.clear();
    game.flags.set("debt"_id, -270);
    game.flags.set("ore"_id, 0);
    CHECK(write_diary(game) == saved);

    Session loaded;
    populate(loaded);
    loaded.flags.set("other"_id, 1);
    WorldMapGraph routes;
    routes.add_node({"cedar_woods", "Cedar Woods"});
    routes.add_node({"mine", "Mine"});
    const auto lead = loaded.roster.active.front();
    CHECK_FALSE(read_diary(loaded, saved, &routes));
    CHECK(loaded.world.registry().valid(lead));
    CHECK(loaded.flags.has("other"_id));
    routes.add_node({"inn", "Inn"});
    engine::sim::RewindBuffer history(65536);
    REQUIRE(history.push_frame(game.clock.total_ticks, saved));
    std::vector<byte> snapshot;
    REQUIRE(history.step_back(snapshot));
    REQUIRE(read_diary(loaded, snapshot, &routes));
    CHECK_FALSE(loaded.flags.has("other"_id));
    CHECK(loaded.flags.has("ore"_id));
    CHECK(loaded.flags.get("debt"_id) == -270);
    CHECK(loaded.progress.chapter_index == 7);
    CHECK(loaded.progress.active_scenario_id == "scena01");
    CHECK(loaded.progress.is_completed("scena00"));
    CHECK(loaded.clock.total_seconds == 0.1);
    CHECK(loaded.clock.total_ticks == 5'000'000'001);
    CHECK(loaded.story == game.story);
    CHECK(loaded.dispatch.gene_banners_shown == game.dispatch.gene_banners_shown);
    CHECK(loaded.dispatch.inn_rests == 4);
    CHECK(write_diary(loaded) == saved);
    const auto inn = loaded.dispatch.pop_return_point();
    REQUIRE(inn);
    CHECK(inn->area_id == "inn");
    const auto mine = loaded.dispatch.pop_return_point();
    REQUIRE(mine);
    CHECK(mine->area_id == "mine");
    CHECK(mine->position == Vec3(12.25f, -1.0f, 4.0f));
    loaded.clock.total_seconds = std::numeric_limits<f64>::infinity();
    CHECK(write_diary(loaded).empty());
    loaded.reset_campaign();
    CHECK(loaded.story == FieldStory{});
    CHECK(loaded.clock.total_ticks == 0);
    CHECK(loaded.progress.completed_scenarios.empty());
    CHECK(loaded.dispatch.gene_banners_shown.empty());
    CHECK(loaded.flags.values.empty());
}

TEST_CASE("Earlier diaries preserve party identity without a display alias") {
    Session game;
    populate(game);
    game.roster.active.resize(1);
    game.roster.reserve.clear();
    const auto diary = capture_save_diary(game.world, game.area, game.roster, game.inventory, game.notes, game.genes);

    // Original session header, one unnamed character with no skills, and an empty shop.
    using foundation::base::append_le;
    std::vector<byte> old;
    for (const u32 word : {0x52414944u, 1u, 1u, 1u, 0u}) append_le(old, word);
    append_le(old, u64{250});
    append_le(old, u8{1});
    append_le(old, u8{0});
    append_le(old, u32{0});
    append_le(old, u64{0});
    append_le(old, u32{0});
    u64 ticks = 0;
    SUBCASE("Version one has no campaign data") {}
    SUBCASE("Versions two and three have a clock") {
        SUBCASE("Version two has no aliases") {
            foundation::base::store_le(old.data() + sizeof(u32), u32{2});
        }
        SUBCASE("Version three has aliases without alternate field appearances") {
            foundation::base::store_le(old.data() + sizeof(u32), u32{3});
            old.insert(old.begin() + 5 * sizeof(u32), sizeof(u32), byte{});
        }
        SUBCASE("Version four has alternate field appearances without saved camera state") {
            foundation::base::store_le(old.data() + sizeof(u32), u32{4});
            old.insert(old.begin() + 5 * sizeof(u32), sizeof(u32) + sizeof(u8), byte{});
        }
        ticks = 412;
        append_le(old, u64{0});
        append_le(old, ticks);
        // Empty flags, chapter, scenario, completed list, returns, banners and inn count.
        for (u32 i = 0; i < 7; ++i) append_le(old, u32{0});
        append_le(old, u8{0});
        append_le(old, u32{0});
        append_le(old, u32{0});
        append_le(old, u8{0});
        append_le(old, u32{0});
    }
    old.append_range(serialize_save_diary_bytes(diary));
    append_le(old, foundation::base::fnv1a64(ByteSpan{old}));

    game.flags.set("opened"_id, 1);
    game.set_chapter(8);
    game.clock.step(2.0);
    game.dispatch.push_return_point("elsewhere", {});
    REQUIRE(read_diary(game, old));
    CHECK(game.flags.values.empty());
    CHECK(game.progress.chapter_index == 0);
    CHECK(game.story == FieldStory{});
    CHECK(game.clock.total_seconds == 0);
    CHECK(game.clock.total_ticks == ticks);
    CHECK(game.dispatch.return_stack.empty());
    CHECK(game.world.registry().get<MemberName>(game.roster.active.at(0)).alias.empty());
    CHECK_FALSE(game.world.registry().all_of<FieldAppearance>(game.roster.active.at(0)));
    const auto& member = game.world.registry().get<CharacterProgression>(game.roster.active.at(0));
    CHECK(member.exp == 250);
    CHECK(member.poisoned);
    const auto current = write_diary(game);
    REQUIRE_FALSE(current.empty());
    CHECK(foundation::base::load_le<u32>(current.data() + sizeof(u32)) == 6u);
    CHECK_FALSE(game.area.camera_yaw.has_value());
    CHECK_FALSE(game.area.camera_distance.has_value());
}

TEST_CASE("SaveDiary v5 preserves field camera orbit, zoom distance, and facing") {
    Session game;
    populate(game);
    game.area.camera_yaw = -0.5f;
    game.area.camera_distance = 14.25f;
    game.area.facing = {-1.0f, 0.0f, 0.0f};
    const auto saved = write_diary(game);
    REQUIRE_FALSE(saved.empty());

    Session loaded;
    REQUIRE(read_diary(loaded, saved));
    REQUIRE(loaded.area.camera_yaw.has_value());
    REQUIRE(loaded.area.camera_distance.has_value());
    CHECK(*loaded.area.camera_yaw == doctest::Approx(-0.5f));
    CHECK(*loaded.area.camera_distance == doctest::Approx(14.25f));
    CHECK(loaded.area.facing == Vec3{-1.0f, 0.0f, 0.0f});
}

TEST_CASE("SaveDiary v6 preserves script vars, RngHub streams, and diary summary metadata") {
    Session game;
    populate(game);
    game.world.registry().get<MemberName>(game.roster.active.front()).alias = "Kuro";
    game.set_chapter(4);
    game.clock.step(125.0);
    game.story.set_script_var(0u, 7);
    game.story.set_script_var(1u, -3);
    game.story.inc_script_var(2u, 42);
    CHECK(game.story.test(0x0307, 4, 0));
    CHECK_FALSE(game.story.test(0x0300, 4, 0));
    game.rng.reseed(0x1234'5678'9ABC'DEF0ULL);
    for (int i = 0; i < 11; ++i) (void)game.rng.battle().next_u64();
    for (int i = 0; i < 5; ++i) (void)game.rng.stream("weather"_id).next_u64();
    const auto saved = write_diary(game);
    REQUIRE_FALSE(saved.empty());
    const u64 expected_battle = game.rng.battle().next_u64();
    const u64 expected_weather = game.rng.stream("weather"_id).next_u64();

    const auto summary = peek_diary_summary(saved);
    REQUIRE(summary.has_value());
    CHECK(summary->leader_name == "Kuro");
    CHECK(summary->leader_level == 500u);
    CHECK(summary->chapter == 4u);
    CHECK(summary->area_id == "cedar_woods");
    CHECK(summary->zenny == 8'000'000'000);
    CHECK(summary->play_seconds == doctest::Approx(125.0));
    CHECK(summary->party_count == 7u);
    CHECK_FALSE(peek_diary_summary(ByteSpan{saved}.first(12)).has_value());

    Session loaded;
    REQUIRE(read_diary(loaded, saved));
    CHECK(loaded.story.script_vars == std::array<i32, 4>{7, -3, 42, 0});
    CHECK(loaded.rng.master_seed() == 0x1234'5678'9ABC'DEF0ULL);
    CHECK(loaded.rng.battle().next_u64() == expected_battle);
    CHECK(loaded.rng.stream("weather"_id).next_u64() == expected_weather);
    CHECK(write_diary(loaded) == write_diary(game));
}

TEST_CASE("Damaged SaveDiary cannot partially replace a running party") {
    Session game;
    populate(game);
    const auto saved = write_diary(game);
    REQUIRE(saved.size() > 24);
    const auto lead = game.roster.active.front();
    for (usize size = 0; size < saved.size(); ++size) {
        REQUIRE_FALSE(read_diary(game, ByteSpan{saved}.first(size)));
    }

    auto damaged = saved;
    damaged.at(18) ^= byte{1};
    CHECK_FALSE(read_diary(game, damaged));

    // Recompute the outer digest to exercise collection bounds and version checks independently.
    for (usize offset : {4u, 8u, 12u, 16u}) {
        damaged = saved;
        foundation::base::store_le(damaged.data() + offset, std::numeric_limits<u32>::max());
        const usize trailer = damaged.size() - sizeof(u64);
        foundation::base::store_le(damaged.data() + trailer,
                                   foundation::base::fnv1a64(ByteSpan{damaged}.first(trailer)));
        CHECK_FALSE(read_diary(game, damaged));
    }
    CHECK(game.world.registry().valid(lead));
    CHECK(write_diary(game) == saved);
}

TEST_CASE("Quick save and rewind retain party stats and apprenticeship slots") {
    Session game;
    populate(game);
    const auto diary = capture_save_diary(game.world, game.area, game.roster, game.inventory, game.notes, game.genes);
    QuickSaveRewindService service;
    REQUIRE(service.record_diary_snapshot(7, diary));
    service.quick_save(10, diary);
    SaveDiary restored;
    REQUIRE(service.quick_load(10, restored));
    REQUIRE(restored.slice.party_stats.size() == 6);
    CHECK(restored.slice.party_stats.at(2).equipment.front().item_proto_id == 3002);
    REQUIRE(service.rewind_diary(restored));
    REQUIRE(restored.apprenticeships.size() == 6);
    CHECK(restored.apprenticeships.at(2).claimed_skills.at(0) == 10);
    CHECK(restored.slice.mod_saves == diary.slice.mod_saves);
}

} // namespace
