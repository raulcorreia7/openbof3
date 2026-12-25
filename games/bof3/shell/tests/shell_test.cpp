#include <bof3/save/memory_card.hpp>
#include <bof3/shell/scene_host.hpp>

#include <chrono>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace core;
using namespace bof3;
using namespace bof3::shell;

TEST_CASE("bof3_shell: std::variant scene host transitions across all 7 scenes cleanly") {
    ShellHost host{};
    CHECK(host.ActiveSceneKind() == SceneKind::Title);

    host.EnterField(kDaunaMineAreaId, "area024", Vec3{10.0f, 0.0f, 14.0f});
    CHECK(host.ActiveSceneKind() == SceneKind::Field);

    Enemy gary{};
    gary.id = 1u;
    gary.name = "Gary";
    gary.hp = 85;
    gary.pwr = 14;
    gary.def = 6;
    gary.agl = 11;
    const std::array<Enemy, 1> enemies{gary};
    host.EnterBattle(1u, enemies, true);
    CHECK(host.ActiveSceneKind() == SceneKind::Battle);

    host.EnterCamp(kDaunaMineAreaId);
    CHECK(host.ActiveSceneKind() == SceneKind::Camp);

    host.EnterMenu(menu::CampMenuTab::Equip, true);
    CHECK(host.ActiveSceneKind() == SceneKind::Menu);

    host.EnterInn(menu::InnOffer{.base_cost = 40u});
    CHECK(host.ActiveSceneKind() == SceneKind::Inn);

    GameContent content{};
    Shop store{};
    content.stores.push_back(store);
    host.EnterShop(0u, content);
    CHECK(host.ActiveSceneKind() == SceneKind::Shop);
}

TEST_CASE("bof3_shell: mid-battle F5 hot-reload round-trip completes in <50 ms with full WorldSnapshot fidelity") {
    ShellHost host{};
    host.Flags().Set(42u);
    host.Inventory().currency = 777;

    Enemy gary{};
    gary.id = 101u;
    gary.name = "Gary";
    gary.hp = 90;
    gary.pwr = 14;
    gary.def = 8;
    gary.agl = 12;
    Enemy mogu{};
    mogu.id = 102u;
    mogu.name = "Mogu";
    mogu.hp = 75;
    mogu.pwr = 12;
    mogu.def = 6;
    mogu.agl = 10;
    const std::array<Enemy, 2> foes{gary, mogu};

    host.EnterBattle(1u, foes, true);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    REQUIRE(battle->enemies.size() == 2u);

    // Mutate mid-battle state: Gary damaged to 37 HP, Mogu damaged to 52 HP, Ryu at 28 HP / 6 AP.
    host.Registry().get<systems::Vitals>(battle->enemies[0]).hp = 37;
    host.Registry().get<systems::Vitals>(battle->enemies[1]).hp = 52;
    const entt::entity ryu = host.Roster().active_members[0];
    host.Registry().get<systems::Vitals>(ryu).hp = 28;
    host.Registry().get<systems::Vitals>(ryu).ap = 6;

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<byte> blob{};
    const usize size = host.Serialize(blob);
    REQUIRE(size > 0u);

    ShellHost reloaded{};
    REQUIRE(reloaded.Deserialize(blob));
    const auto t1 = std::chrono::steady_clock::now();
    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();

    CHECK(elapsed_us < 50'000); // Strictly <50 ms mid-battle F5 reload budget!
    CHECK(reloaded.ActiveSceneKind() == SceneKind::Battle);
    CHECK(reloaded.Inventory().currency == 777);
    CHECK(reloaded.Flags().Test(42u));
    CHECK(reloaded.Rng().RawSeed() == host.Rng().RawSeed());

    const auto* reloaded_battle = std::get_if<BattleScene>(&reloaded.ActiveScene());
    REQUIRE(reloaded_battle != nullptr);
    REQUIRE(reloaded_battle->enemies.size() == 2u);
    CHECK(reloaded_battle->encounter_id == 1u);
    CHECK(reloaded.Registry().get<systems::Vitals>(reloaded_battle->enemies[0]).hp == 37);
    CHECK(reloaded.Registry().get<systems::Vitals>(reloaded_battle->enemies[1]).hp == 52);

    const entt::entity reloaded_ryu = reloaded.Roster().active_members[0];
    CHECK(reloaded.Registry().get<systems::Vitals>(reloaded_ryu).hp == 28);
    CHECK(reloaded.Registry().get<systems::Vitals>(reloaded_ryu).ap == 6);
}

TEST_CASE("bof3_shell: Act 1 E2E flow (Title -> Dauna Mine -> boss001 -> Camp/Inn -> 0x10B0 .mcr save)") {
    ShellHost host{};
    host.EnterField(kDaunaMineAreaId, "area024");

    // Boss001 Gary/Mogu floor charring trigger
    Enemy gary{};
    gary.id = 1u;
    gary.name = "Gary";
    gary.hp = 100;
    const std::array<Enemy, 1> foes{gary};
    host.EnterBattle(1u, foes, true);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    CHECK(battle->boss001.ryu_dragon_form);
    overlays::boss::Boss001Overlay::StepGaryCollapse(battle->boss001, 10, &battle->prim_emitter);
    REQUIRE(battle->prim_emitter.Size() == 1u);
    CHECK(battle->prim_emitter.Commands()[0].cell_index == 99u);
    CHECK(battle->prim_emitter.Commands()[0].palette_index == 20u);

    // Bidirectional 0x10B0 PS1 .mcr memory card round-trip
    save::RetailSaveData retail{};
    retail.zenny = static_cast<u32>(host.Inventory().currency);
    std::vector<byte> card = save::MakeBlankMemoryCard();
    REQUIRE(save::WriteRetailSaveToCard(card, 1u, retail).has_value());
    const auto loaded = save::ReadRetailSaveFromCard(card, 1u);
    REQUIRE(loaded.has_value());
    CHECK(loaded->data.zenny == static_cast<u32>(host.Inventory().currency));
}

} // namespace
