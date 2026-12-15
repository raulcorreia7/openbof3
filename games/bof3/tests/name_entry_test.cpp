#include "../src/name_entry.hpp"
#include "../src/save_diary.hpp"
#include "../src/session.hpp"
#include "../src/sprite.hpp"

#include <doctest/doctest.h>

namespace {
using namespace bof3;
using namespace engine::sim;

entt::entity add_member(Session& game, Str name, bool active) {
    auto& registry = game.world.registry();
    const auto actor = registry.create();
    registry.emplace<MemberName>(actor, std::move(name));
    registry.emplace<ActorStats>(actor);
    party_add_member(game.world, game.roster, actor, active);
    return actor;
}

TEST_CASE("Name Entry previews edits and preserves the actor behind the display name") {
    Session game;
    game.area.area_id = "area002";
    const auto ryu = add_member(game, "Ryu", true);
    const auto nina = add_member(game, "Nina", false);
    auto& registry = game.world.registry();
    registry.get<ActorStats>(ryu).equipment.push_back({"weapon"_id, 3});
    NameEntry names;
    names.open(game);
    HostBridge host;
    const auto press = [&](u32 key) { REQUIRE(names.update(game, key)); };
    press(HostInputLeft);
    names.draw(game, host, 1);
    CHECK(host.frame.status_banner == "Nina");
    CHECK_FALSE(names.editing());
    press(HostInputRight);
    press(HostInputConfirm);
    REQUIRE(names.editing());
    press(HostInputConfirm);
    names.draw(game, host, 1);
    CHECK(host.frame.active_mode == "NameEntry");
    CHECK(host.frame.status_banner == "A");
    CHECK(hero_name(game) == "Ryu");
    press(HostInputCancel);
    CHECK_FALSE(names.editing());
    CHECK(hero_name(game) == "Ryu");
    press(HostInputConfirm);
    press(HostInputConfirm);
    press(HostInputRight);
    press(HostInputConfirm);
    press(HostInputUp);
    press(HostInputLeft);
    press(HostInputConfirm);
    CHECK_FALSE(names.editing());
    CHECK(hero_name(game) == "AB");
    CHECK(registry.get<MemberName>(nina).display() == "Nina");
    CHECK_FALSE(names.update(game, HostInputCancel));

    const auto save = write_diary(game);
    REQUIRE(read_diary(game, save));
    const auto lead = game.roster.active.front();
    const auto& member = registry.get<MemberName>(lead);
    CHECK(hero_name(game) == "AB");
    CHECK(member.display() == "AB");
    CHECK(member.name == "Ryu");
    CHECK(actor_index(member.name, 9) == 0);
    CHECK(registry.get<ActorStats>(lead).equipment.at(0).item_proto_id == 3);
    std::swap(game.roster.active.front(), game.roster.reserve.front());
    CHECK(hero_name(game) == "AB");
}

TEST_CASE("Name Entry removes a whole UTF-8 character and rejects empty names") {
    Session game;
    NameEntry names;
    names.open(game);
    CHECK_FALSE(names.update(game, HostInputConfirm));
    const auto hero = add_member(game, "Ryu", true);
    game.world.registry().get<MemberName>(hero).alias = "竜星";
    names.open(game);
    const auto press = [&](u32 key) { REQUIRE(names.update(game, key)); };
    press(HostInputConfirm);
    press(HostInputUp);
    press(HostInputRight);
    press(HostInputConfirm);
    HostBridge host;
    names.draw(game, host, 1);
    CHECK(host.frame.status_banner == "竜");
    press(HostInputConfirm);
    press(HostInputLeft);
    press(HostInputLeft);
    press(HostInputConfirm);
    CHECK(names.editing());
    CHECK(hero_name(game) == "竜星");
    press(HostInputLeft);
    press(HostInputConfirm);
    press(HostInputRight);
    press(HostInputConfirm);
    CHECK_FALSE(names.editing());
    CHECK(hero_name(game) == "Ryu");
}
} // namespace
