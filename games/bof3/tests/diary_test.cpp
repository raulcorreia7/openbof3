#include <bof3/enhanced_services.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>

#include "../src/diary.hpp"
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
