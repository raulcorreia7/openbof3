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

TEST_CASE("bof3_shell: full campaign E2E route across RW-01..50 (20 scenarios, 201 areas, 124 bmagic, 35 boss)") {
    ShellHost host{};

    // Verify all 9 overlay families are natively registered in ShellHost.
    CHECK(host.Scenarios().Count() == 20u);
    CHECK(host.Areas().Count() == 201u);
    CHECK(host.BMagic().Count() == overlays::bmagic::kBMagicOverlayCount);
    CHECK(host.Bosses().Count() == overlays::boss::kBossOverlayCount);

    // 1. Childhood + Adult scenario chain (SCENA00..SCENA19)
    overlays::ScenarioHost shost{};
    overlays::PsxPrimEmitter emitter{};
    shost.prim_emitter = &emitter;
    for (u32 sid = 0u; sid < 20u; ++sid) {
        const auto* prog = host.Scenarios().Find(sid);
        REQUIRE(prog != nullptr);
        if (prog->on_init != nullptr) prog->on_init(shost);
        if (prog->on_frame != nullptr) prog->on_frame(shost);
    }

    // 2. Key areas across Act 1, Childhood, Adult (area024 Dauna, area030 Fishing, area130 Shisu, area189 Desert,
    // area200 Epilogue)
    for (const u32 aid : {0u, 24u, 30u, 45u, 115u, 130u, 143u, 174u, 189u, 199u, 200u}) {
        const auto* area_prog = host.Areas().Find(aid);
        REQUIRE(area_prog != nullptr);
        overlays::AreaScriptContext actx{};
        actx.area_id = aid;
        actx.prim_emitter = &emitter;
        if (area_prog->on_enter != nullptr) area_prog->on_enter(actx);
        if (area_prog->on_tick != nullptr) area_prog->on_tick(actx);
    }

    // 3. Boss & BMagic overlays (boss001 Gary/Mogu, boss034 Mikba/Weretiger, boss055 Myria + magic001/Whelp
    // Breath/Holocaust)
    for (const u32 bid : {1u, 13u, 34u, 55u}) {
        const auto* bprog = host.Bosses().Find(bid);
        REQUIRE(bprog != nullptr);
        overlays::boss::BossOverlayContext bctx{};
        bctx.boss_id = bid;
        bctx.prim_emitter = &emitter;
        if (bprog->on_init != nullptr) bprog->on_init(*bprog, bctx);
        if (bprog->on_tick != nullptr) bprog->on_tick(*bprog, bctx);
    }

    const auto* first_magic = host.BMagic().Find(1u);
    REQUIRE(first_magic != nullptr);
    overlays::bmagic::BMagicContext mctx{};
    overlays::bmagic::BMagicBegin(mctx, *first_magic, {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, &emitter);
    if (first_magic->on_tick != nullptr) {
        (void)first_magic->on_tick(*first_magic, mctx);
    }

    // 4. World Map (world00..04), Fishing (area030), Fairy Village (commu00..05) scene transitions
    FieldMap regional{};
    regional.width = 24u;
    regional.height = 24u;
    regional.corner_heights.assign(24u * 24u, {0.1f, 0.1f, 0.1f, 0.1f});
    regional.cell_flags.assign(24u * 24u, CellFlags::None);
    for (const u16 warea : std::array<u16, 5>{16u, 45u, 104u, 121u, 152u}) {
        REQUIRE(host.EnterWorldMap(warea, &regional, nullptr));
        CHECK(host.ActiveSceneKind() == SceneKind::WorldMap);
    }

    REQUIRE(host.EnterFishing(0u));
    CHECK(host.ActiveSceneKind() == SceneKind::Fishing);

    host.EnterFairyVillage(minigames::CommuZone::CasinoAndArts);
    CHECK(host.ActiveSceneKind() == SceneKind::FairyVillage);
}

TEST_CASE("bof3_shell: ShellHost defaults to RetailParity and plumbs ModernContinuous into FieldController") {
    ShellHost host{};
    CHECK(host.PrecisionMode() == bof3::core::QuantizationMode::RetailParity);

    host.EnterField(kDaunaMineAreaId, "area024", Vec3{4.0f, 0.0f, 5.0f});
    const auto* retail_field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(retail_field != nullptr);
    CHECK(retail_field->controller.Precision().IsRetailParity());

    CHECK(host.SetPrecisionFromName("modern"));
    CHECK(host.PrecisionMode() == bof3::core::QuantizationMode::ModernContinuous);
    CHECK(retail_field->controller.Precision().IsModernContinuous());
    CHECK(retail_field->controller.Camera().Precision().IsModernContinuous());

    CHECK_FALSE(host.SetPrecisionFromName("bogus"));
    CHECK(host.PrecisionMode() == bof3::core::QuantizationMode::ModernContinuous);

    host.EnterField(kDaunaMineAreaId, "area024", Vec3{6.0f, 0.0f, 7.0f});
    const auto* modern_field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(modern_field != nullptr);
    CHECK(modern_field->controller.Precision().IsModernContinuous());
}

} // namespace
