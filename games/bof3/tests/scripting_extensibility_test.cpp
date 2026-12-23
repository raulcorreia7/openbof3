#include <bof3/systems/inventory.hpp>
#include <bof3/systems/stats.hpp>

#include "../src/battle/combat_resolver.hpp"
#include "../src/battle/turn_scheduler.hpp"
#include "../src/character/character_growth.hpp"
#include "../src/dragon/dragon_system.hpp"
#include "../src/fairy_village/fairy_village.hpp"
#include "../src/fishing/fishing_game.hpp"
#include "../src/scripting/formula_bridge.hpp"
#include "../src/scripting/luau_runtime.hpp"
#include "../src/shop/shop_screen.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <iostream>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::scripting;
using namespace core::literals;

void Check(bool cond, cstr message) {
    if (!cond) {
        std::cerr << "FAIL: " << message << "\n";
        assert(cond);
        std::abort();
    }
}

GameContent MakeBaseContent() {
    GameContent content{};
    content.items.push_back(Item{
        .name = "Healing Herb",
        .id = 0u,
        .category = 0u,
        .price = 10,
        .pwr = 0,
        .def = 0,
        .agl = 0,
        .magnitude = 50u,
    });
    content.abilities.push_back(Ability{
        .name = "Flare",
        .id = 1u,
        .cost = 4u,
        .power = 20u,
        .elements = 1u,
        .type = 0u,
        .flags = 0u,
        .ability_flags = 0u,
        .description = "Basic fire spell",
    });
    Shop store{};
    store.slots.emplace_back(0u, 10u);
    content.stores.push_back(std::move(store));
    content.area_manifest.push_back(AreaEntry{"area024", "area024.emi", kDaunaMineAreaIndex});
    return content;
}

int RunDlcExtensibilityTest() {
    sim::SimWorld world;
    GameContent base = MakeBaseContent();
    GameContext ctx{};
    ctx.content = &base;

    u32 native_sys_runs = 0u;
    world.Scheduler().RegisterSystem(sim::SimPhase::Sim, "bof3.field_step"_id,
                                     [&](entt::registry&, f64) { ++native_sys_runs; });

    LuauRuntime runtime{world, ctx, &base};

    // All 16 formula RulePipelines must exist right after construction.
    for (const StrView name : LuauRuntime::kFormulaPipelines) {
        Check(world.Rules().find<sim::LuauRuleContext>(core::StrID{name}) != nullptr, "missing formula rule pipeline");
    }

    sim::ModScriptSet dlc{};
    dlc.mod_id = "sky_citadel_dlc";
    dlc.data_luau = R"luau(--!strict
        data.extend({
            {
                type = "character",
                id = "valkyrie_kestrel",
                name = "Kestrel",
                character_id = 101,
                level = 12,
                max_hp = 240,
                max_ap = 65,
                power = 38,
                defense = 24,
                agility = 31,
                intelligence = 22,
                luck = 14,
            },
            {
                type = "dragon_gene",
                id = "celestial_gene",
                name = "Celestial",
                power_bonus = 25,
                intelligence_bonus = 18,
            },
            {
                type = "item",
                id = "starsteel_blade",
                name = "Starsteel Blade",
                category = 1,
                price = 1200,
                pwr = 64,
                agl = 8,
            },
            {
                type = "ability",
                id = "nova_lance",
                name = "Nova Lance",
                cost = 14,
                power = 95,
                elements = 32,
                description = "Piercing solar beam",
            },
            {
                type = "chapter",
                id = "chapter_sky_citadel",
                name = "Echoes of the Sky Citadel",
                entry_area = "sky_citadel",
            },
            {
                type = "custom_area",
                id = "sky_citadel",
                name = "Sky Citadel Courtyard",
                index = 250,
                width = 24,
                height = 20,
                spawn_x = 12,
                spawn_y = 10,
                wall_border = true,
                safe_zone = true,
                bgm_area = "sky_citadel",
                bgm_track = 3,
            },
            {
                type = "custom_area_region",
                id = "citadel_dais",
                area = "sky_citadel",
                order = 1,
                x = 10,
                y = 8,
                w = 4,
                h = 4,
                height = 1.5,
            },
            {
                type = "custom_area_region",
                id = "citadel_ramp",
                area = "sky_citadel",
                order = 2,
                x = 10,
                y = 12,
                w = 4,
                h = 3,
                ramp_dir = "south",
                height_start = 1.5,
                height_end = 0.0,
            },
            {
                type = "custom_area_entity",
                id = "citadel_sentinel",
                area = "sky_citadel",
                kind = "npc",
                x = 12,
                y = 9,
                dialogue = "Welcome to the Sky Citadel, Dragon.",
                character_sprite = 7,
            },
            {
                type = "custom_area_trigger",
                id = "citadel_welcome",
                area = "sky_citadel",
                x = 11,
                y = 9,
                w = 3,
                h = 3,
                once = true,
                banner = "Sky Citadel Entered",
                event = "citadel_entered",
                payload = 250,
            },
        })
    )luau";

    dlc.data_updates_luau = R"luau(--!strict
        local herb = data.get("item", "item_0")
        assert(herb ~= nil and herb.price == 10)
        assert(data.patch("item", "item_0", { price = 5, magnitude = 120 }))
    )luau";

    dlc.data_final_fixes_luau = R"luau(--!strict
        local herb = data.get("item", "item_0")
        assert(herb ~= nil and herb.price == 5 and herb.magnitude == 120)
        assert(data.get("custom_area", "sky_citadel") ~= nil)
    )luau";

    dlc.control_luau = R"luau(--!strict
        -- Hook battle.damage rule pipeline
        rules.add("battle.damage", "dlc_solar_bonus", "before", 5, function(val: number, cancelled: boolean)
            local mult = rules.param("solar_mult") or 1.0
            return val * mult + 15, cancelled
        end)

        -- Wrap native C++ system
        assert(systems.wrap("bof3.field_step", function(dt: number, nextFn)
            local count = (tonumber(saves.get("wrap_count")) or 0) + 1
            saves.set("wrap_count", tostring(count))
            nextFn(dt)
        end))

        -- Subscribe to structured C++ events
        events.subscribe("damage_dealt", function(ev)
            if type(ev) == "table" then
                saves.set("last_damage", tostring(ev.amount))
                saves.set("last_crit", tostring(ev.critical))
            end
        end)

        events.subscribe("area_loaded", function(ev)
            if type(ev) == "table" then
                saves.set("last_area", tostring(ev.area_index) .. ":" .. tostring(ev.area_id))
            end
        end)

        events.subscribe("citadel_entered", function(ev)
            if type(ev) == "table" then
                saves.set("trigger_hit", tostring(ev.payload))
            end
        end)

        -- Exercise game.* domain API
        local hero = game.party_add("valkyrie_kestrel", true)
        assert(hero ~= nil)
        assert(game.give_item("starsteel_blade", 2) == 2)
        assert(game.item_count("starsteel_blade") == 2)
        assert(game.add_zenny(500) == 500)
        assert(game.zenny() == 500)
        assert(game.set_flag(137, true))
        assert(game.get_flag(137) == true)
        assert(game.unlock_gene("celestial_gene", hero))
        assert(game.set_chapter(9))
        assert(game.chapter() == 9)
        assert(game.warp("sky_citadel", 12, 10, true))
        assert(game.play_music("sky_citadel", 3))
        assert(game.play_sound("menu_confirm"))
        assert(game.notify("DLC Active"))
        saves.set("dlc_stage", "initialized")
    )luau";

    const std::vector<sim::ModScriptSet> mods{dlc};
    const auto load_res = runtime.LoadMods(mods);
    Check(load_res.has_value(), load_res ? "" : load_res.error().message.c_str());

    // Verify Stage-1 materialization into live GameContent overlay.
    Check(runtime.Content().items.size() == 2u, "expected patched retail item + new DLC item");
    Check(runtime.Content().items[0].price == 5, "retail item price patch missing");
    Check(runtime.Content().items[0].magnitude == 120u, "retail item magnitude patch missing");
    Check(runtime.Content().items[1].name == "Starsteel Blade", "DLC item missing");
    Check(runtime.Content().abilities.size() == 2u, "DLC spell missing");
    Check(runtime.Domains().FindChapter("chapter_sky_citadel") != nullptr, "DLC chapter missing");
    Check(runtime.Characters().find("valkyrie_kestrel") != runtime.Characters().end(), "DLC character missing");
    Check(runtime.Genes().find("celestial_gene") != runtime.Genes().end(), "DLC dragon gene missing");

    // Verify playable custom area #250 synthesized and warped to.
    const FieldMap* citadel = ctx.areas.Find(250u);
    Check(citadel != nullptr, "custom area #250 not loaded in AreaCache");
    Check(citadel->area_id == "sky_citadel", "custom area id mismatch");
    Check(citadel->width == 24u && citadel->height == 20u, "custom area size mismatch");
    Check(HasFlag(citadel->cell_flags[0], CellFlags::Blocked), "custom area wall border missing");
    Check(citadel->corner_heights[usize{8} * 24u + 10u][0] == 1.5f, "custom area dais height mismatch");
    Check(citadel->placements.size() == 1u && citadel->placements[0].message_index.has_value(),
          "custom area NPC placement missing");
    Check(ctx.session.current_area_index == 250u && ctx.session.current_area_id == "sky_citadel",
          "game.warp did not update session area");
    Check(ctx.party.ActiveCount() == 1u && ctx.party.leader != entt::null, "game.party_add failed");
    Check(ctx.inventory.currency == 500, "game.add_zenny failed");
    Check(systems::StackCount(ctx.inventory, "starsteel_blade"_id) == 2, "game.give_item failed");
    Check(runtime.LastMusicArea() == "sky_citadel" && runtime.LastMusicTrack() == 3, "game.play_music failed");
    Check(runtime.AudioCues().Contains(AudioCueKind::MenuConfirm), "game.play_sound failed");
    Check(ctx.session.status_banner == "DLC Active", "game.notify failed");

    // Step custom trigger at (12, 10) inside trigger [11..14, 9..12).
    Check(runtime.StepCustomTriggers(250u, {12.0f, 10.0f}) == 1u, "custom trigger did not fire");
    Check(runtime.StepCustomTriggers(250u, {12.0f, 10.0f}) == 0u, "once custom trigger re-fired");

    // Evaluate battle.damage pipeline: 100 * 1.5 + 15 = 165.
    const std::pair<StrView, f64> dmg_params[]{{"solar_mult", 1.5}};
    const auto [dmg, cancelled] = runtime.EvaluateRule("battle.damage"_id, 100.0, "solar", dmg_params);
    Check(!cancelled && std::abs(dmg - 165.0) < 1e-6, "battle.damage rule hook mismatch");

    // Emit C++ DamageDealt event + tick wrapped system + flush AreaLoaded.
    world.EventsBus().Emit<DamageDealt>(DamageDealt{ctx.party.leader, entt::null, 165, true, false, false});
    world.Tick(1.0 / 60.0);
    Check(native_sys_runs == 1u, "wrapped C++ system did not execute");

    // Verify all Luau saves and event observations.
    Check(runtime.Host()
              .EvalModChunk("sky_citadel_dlc", "verify", R"luau(
                  assert(saves.get("dlc_stage") == "initialized")
                  assert(saves.get("wrap_count") == "1")
                  assert(saves.get("last_damage") == "165")
                  assert(saves.get("last_crit") == "true")
                  assert(saves.get("last_area") == "250:sky_citadel")
                  assert(saves.get("trigger_hit") == "250")
              )luau")
              .has_value(),
          "script save/event assertions failed");

    // Failed hot-reload must roll back without losing live rule, wrapper, or saves.
    const auto bad_reload = runtime.ReloadMod("sky_citadel_dlc", R"luau(
        rules.add("battle.damage", "dlc_solar_bonus", "before", 5, function(val, cancelled)
            return val + 9999, cancelled
        end)
        error("broken update")
    )luau");
    Check(!bad_reload.has_value(), "broken reload must fail");
    const auto [dmg_after_fail, cancel_after_fail] =
        runtime.EvaluateRule("battle.damage"_id, 100.0, "solar", dmg_params);
    Check(!cancel_after_fail && std::abs(dmg_after_fail - 165.0) < 1e-6, "rollback did not restore rule");
    world.Tick(1.0 / 60.0);
    Check(native_sys_runs == 2u, "rollback broke wrapped system");
    Check(runtime.Host()
              .EvalModChunk("sky_citadel_dlc", "verify_rollback", R"luau(
                  assert(saves.get("dlc_stage") == "initialized")
                  assert(saves.get("wrap_count") == "2")
              )luau")
              .has_value(),
          "rollback did not preserve saves/wrapper");

    // Bidirectional check: Luau events.trigger emits C++ ShopOpened on SimWorld::EventsBus().
    u32 observed_shop = 999u;
    const auto shop_sub =
        world.EventsBus().Subscribe<ShopOpened>([&](const ShopOpened& ev) { observed_shop = ev.store_index; });
    Check(runtime.Host()
              .EvalModChunk("sky_citadel_dlc", "emit_shop", R"luau(
                  events.trigger("shop_opened", { store_index = 7 })
              )luau")
              .has_value(),
          "events.trigger shop_opened failed");
    Check(observed_shop == 7u, "script events.trigger did not reach C++ EventBus");
    (void)shop_sub;

    std::cout << "scripting_extensibility_test: ALL CHECKS PASSED\n";
    return 0;
}

struct MemoryVfs {
    StringMap<Str> files;
};

bool MemoryVfsStat(void* host, cstr path, openbof::FileStat* out) {
    if (host == nullptr || path == nullptr || out == nullptr) return false;
    const auto* fs = static_cast<const MemoryVfs*>(host);
    const auto it = fs->files.find(Str{path});
    if (it == fs->files.end()) {
        *out = openbof::FileStat{.size = 0u, .is_directory = false, .exists = false};
        return false;
    }
    *out = openbof::FileStat{.size = static_cast<u64>(it->second.size()), .is_directory = false, .exists = true};
    return true;
}

bool MemoryVfsRead(void* host, cstr path, u8* out, usize capacity, usize* out_size) {
    if (host == nullptr || path == nullptr || out_size == nullptr) return false;
    const auto* fs = static_cast<const MemoryVfs*>(host);
    const auto it = fs->files.find(Str{path});
    if (it == fs->files.end()) return false;
    const usize count = std::min(capacity, it->second.size());
    if (count > 0u && out != nullptr) {
        std::copy_n(it->second.data(), count, out);
    }
    *out_size = count;
    return true;
}

entt::entity SpawnCombatant(entt::registry& reg, bool is_ally, u32 slot, i64 hp, i64 ap, i64 power, i64 defense,
                            i64 agility, i64 intelligence = 10) {
    const entt::entity e = reg.create();
    reg.emplace<Combatant>(e, Combatant{.slot = slot, .is_ally = is_ally});
    reg.emplace<systems::BaseAttributes>(e, systems::BaseAttributes{
                                                .level = 10,
                                                .max_hp = hp,
                                                .max_ap = ap,
                                                .power = power,
                                                .defense = defense,
                                                .agility = agility,
                                                .intelligence = intelligence,
                                                .luck = 10,
                                            });
    reg.emplace<systems::Vitals>(e, systems::Vitals{hp, ap});
    systems::MarkStatsDirty(reg, e);
    (void)systems::ResolveDirtyStats(reg);
    return e;
}

} // namespace

TEST_CASE("scripting: unshackled DLC and mod extensibility") {
    CHECK(RunDlcExtensibilityTest() == 0);
}

TEST_CASE("scripting: live Luau formula pipelines transform all native gameplay systems") {
    constexpr i64 kInitialHp = 500;
    constexpr i64 kInitialAp = 100;
    constexpr i64 kHeroPower = 50;
    constexpr i64 kEnemyDefense = 20;
    constexpr i64 kHeroAgility = 20;
    constexpr i64 kEnemyAgility = 25;
    constexpr i64 kInitialZenny = 1000;
    constexpr i64 kItemPrice = 100;
    constexpr i64 kEnemyXp = 50;
    constexpr i64 kEnemyMoney = 40;
    constexpr f32 kReelDt = 0.25f;
    constexpr u64 kBattleSeed = 0x1234'5678ULL;
    constexpr u32 kFairyCount = 2u;
    constexpr u32 kFairyTicks = 2u;
    constexpr u32 kFishId = 56u;
    constexpr u32 kSpotIndex = 0u;
    constexpr u32 kRodId = 46u;
    constexpr u32 kLureId = 28u;
    constexpr f64 kEps = 1e-4;

    // Fast-path: nullptr registry and empty pipelines return base_value unchanged.
    CHECK(EvaluateBattleDamage(nullptr, 42.0) == doctest::Approx(42.0));
    CHECK(EvaluateBattleHit(nullptr, 75.0) == doctest::Approx(75.0));
    CHECK(EvaluateBattleCrit(nullptr, 12.0) == doctest::Approx(12.0));
    CHECK(EvaluateBattleTurnSpeed(nullptr, 88.0) == doctest::Approx(88.0));
    CHECK(EvaluateBattleExTurn(nullptr, 0.0) == doctest::Approx(0.0));
    CHECK(EvaluateBattleEscape(nullptr, 32.0) == doctest::Approx(32.0));
    CHECK(EvaluateBattleExp(nullptr, 120.0) == doctest::Approx(120.0));
    CHECK(EvaluateBattleZenny(nullptr, 90.0) == doctest::Approx(90.0));
    CHECK(EvaluateCharacterStat(nullptr, 7.0) == doctest::Approx(7.0));
    CHECK(EvaluateDragonApDrain(nullptr, 15.0) == doctest::Approx(15.0));
    CHECK(EvaluateFieldMoveSpeed(nullptr, 4.5) == doctest::Approx(4.5));
    CHECK(EvaluateFieldEncounterRate(nullptr, 0.2) == doctest::Approx(0.2));
    CHECK(EvaluateShopBuyPrice(nullptr, 100.0) == doctest::Approx(100.0));
    CHECK(EvaluateShopSellPrice(nullptr, 50.0) == doctest::Approx(50.0));
    CHECK(EvaluateFishingTension(nullptr, 0.6) == doctest::Approx(0.6));
    CHECK(EvaluateFairyGrowth(nullptr, 9.0) == doctest::Approx(9.0));

    sim::SimWorld world;
    GameContent content = MakeBaseContent();
    content.items[0].price = static_cast<i32>(kItemPrice);
    content.stores[0].slots.emplace_back(0u, 0u);
    GameContext ctx{};
    ctx.content = &content;
    LuauRuntime runtime{world, ctx, &content};

    // Unmodded pre-created pipelines must still preserve base values.
    CHECK(EvaluateFieldMoveSpeed(&world.Rules(), 4.5) == doctest::Approx(4.5));
    CHECK(EvaluateFieldEncounterRate(&world.Rules(), 0.2) == doctest::Approx(0.2));

    // Capture baseline unmodded measurements.
    auto make_fishing_catalog = []() {
        sim::PrototypeDb cat;
        sim::PrototypeRecord fish{};
        fish.category = "fish";
        fish.id = "56";
        fish.numbers["avg_cm"] = 20.0;
        fish.numbers["max_cm"] = 40.0;
        fish.numbers["points"] = 10.0;
        fish.numbers["lure_0"] = static_cast<f64>(kLureId);
        cat.Upsert(fish);

        sim::PrototypeRecord rod{};
        rod.category = "rod";
        rod.id = "46";
        rod.numbers["range"] = 24.0;
        rod.numbers["strength"] = 12.0;
        cat.Upsert(rod);

        sim::PrototypeRecord lure{};
        lure.category = "lure";
        lure.id = "28";
        lure.numbers["family"] = 0.0;
        lure.numbers["level"] = 1.0;
        cat.Upsert(lure);

        sim::PrototypeRecord spot{};
        spot.category = "fishing_spot";
        spot.id = "0";
        spot.numbers["fish_56"] = 2.0;
        cat.Upsert(spot);
        return cat;
    };
    const sim::PrototypeDb fish_catalog = make_fishing_catalog();

    fishing::FishingGame base_fish;
    base_fish.LoadFromCatalog(fish_catalog);
    REQUIRE(base_fish.EnterSpot(kSpotIndex));
    REQUIRE(base_fish.SelectTackle(kRodId, kLureId));
    REQUIRE(base_fish.BeginCast(0.5f));
    // Advance until strike using Step().
    for (u32 step = 0u; step < 200u && base_fish.State() != fishing::FishingState::HookedReel; ++step) {
        base_fish.Step(fishing::FishingInput{.tech = static_cast<u8>((step % 4u) + 1u)}, 0.1f);
    }
    REQUIRE(base_fish.State() == fishing::FishingState::HookedReel);
    const f32 base_initial_tension = base_fish.Tension();
    REQUIRE(base_fish.ReelStep(kReelDt, true, false, nullptr, nullptr, nullptr));
    const f32 base_tension_delta = base_fish.Tension() - base_initial_tension;
    REQUIRE(base_tension_delta > 0.0f);

    // Baseline fairy village growth.
    fairy_village::FairyVillage base_village;
    for (u32 i = 0u; i < kFairyCount; ++i) {
        base_village.RecruitFairy(fairy_village::FairyMember{
            .id = i + 1u, .name = "F", .hunting = 3u, .strength = 4u, .business = 2u, .intelligence = 2u});
    }
    REQUIRE(base_village.AssignJob(1u, fairy_village::FairyJob::Hunt));
    REQUIRE(base_village.AssignJob(2u, fairy_village::FairyJob::Build));
    const u32 base_food_before = base_village.FoodStock();
    const u32 base_build_before = base_village.BuildProgress();
    base_village.StepTicks(kFairyTicks, nullptr, nullptr, nullptr);
    const u32 base_food_delta = base_village.FoodStock() - base_food_before;
    const u32 base_build_delta = base_village.BuildProgress() - base_build_before;
    REQUIRE(base_food_delta > 0u);
    REQUIRE(base_build_delta > 0u);

    // Baseline physical attack & rewards & growth.
    sim::SimWorld base_world;
    const entt::entity base_hero =
        SpawnCombatant(base_world.Registry(), true, 0u, kInitialHp, kInitialAp, kHeroPower, 15, kHeroAgility);
    const entt::entity base_enemy =
        SpawnCombatant(base_world.Registry(), false, 0u, kInitialHp, kInitialAp, 10, kEnemyDefense, kEnemyAgility);
    CharacterGrowth base_growth;
    CombatResolver base_resolver{nullptr, nullptr, &base_growth};
    sim::DeterministicRng base_rng{kBattleSeed, sim::RngMode::Original};
    const entt::entity base_allies[]{base_hero};
    const entt::entity base_enemies[]{base_enemy};
    const ActionOutcome base_atk = base_resolver.ResolveAction(
        base_world.Registry(), &content, base_hero, CommandChoice{.kind = ActionKind::Attack, .target = base_enemy},
        base_allies, base_enemies, FormationId::Normal, 0u, false, CombatOptions{}, base_rng);
    REQUIRE(base_atk.hit);
    REQUIRE(base_atk.total_amount > 0);

    // Baseline character level-up.
    LevelUpSummary base_lvl_summary{};
    const auto base_hp_before = base_world.Registry().get<systems::BaseAttributes>(base_hero).max_hp;
    const auto base_pwr_before = base_world.Registry().get<systems::BaseAttributes>(base_hero).power;
    REQUIRE(base_growth.AdvanceOneLevel(base_world.Registry(), sim::PrototypeDb{}, base_hero, "ryu", GrowthConfig{},
                                        base_lvl_summary));
    const i64 base_hp_gain = base_world.Registry().get<systems::BaseAttributes>(base_hero).max_hp - base_hp_before;
    const i64 base_pwr_gain = base_world.Registry().get<systems::BaseAttributes>(base_hero).power - base_pwr_before;

    // Load a Luau mod hooking all 16 formula pipelines.
    sim::ModScriptSet formula_mod{};
    formula_mod.mod_id = "formula_overhaul";
    formula_mod.control_luau = R"luau(--!strict
        rules.add("battle.damage", "mod_dmg", "before", 1, function(v: number, c: boolean)
            return v * 2.0 + 10.0, c
        end)
        rules.add("battle.hit", "mod_hit", "before", 1, function(_v: number, c: boolean)
            return 100.0, c
        end)
        rules.add("battle.crit", "mod_crit", "before", 1, function(_v: number, c: boolean)
            return 100.0, c
        end)
        rules.add("battle.turn_speed", "mod_speed", "before", 1, function(v: number, c: boolean)
            if rules.param("is_ally") == 1.0 then
                return 0.0, c
            end
            return v + 5000.0, c
        end)
        rules.add("battle.ex_turn", "mod_ex", "before", 1, function(_v: number, c: boolean)
            return 1.0, c
        end)
        rules.add("battle.escape", "mod_esc", "before", 1, function(_v: number, c: boolean)
            return 64.0, c
        end)
        rules.add("battle.exp", "mod_exp", "before", 1, function(v: number, c: boolean)
            return v * 3.0, c
        end)
        rules.add("battle.zenny", "mod_zenny", "before", 1, function(v: number, c: boolean)
            return v * 4.0, c
        end)
        rules.add("character.stat", "mod_stat", "before", 1, function(v: number, c: boolean)
            if rules.tag() == "power" then return v * 2.0, c end
            if rules.tag() == "hp" then return v + 10.0, c end
            return v, c
        end)
        rules.add("dragon.ap_drain", "mod_dragon", "before", 1, function(_v: number, c: boolean)
            return 7.0, c
        end)
        rules.add("field.move_speed", "mod_move", "before", 1, function(v: number, c: boolean)
            return v * 1.5, c
        end)
        rules.add("field.encounter_rate", "mod_enc", "before", 1, function(v: number, c: boolean)
            return v * 0.25, c
        end)
        rules.add("shop.buy_price", "mod_buy", "before", 1, function(v: number, c: boolean)
            return v * 0.5, c
        end)
        rules.add("shop.sell_price", "mod_sell", "before", 1, function(v: number, c: boolean)
            return v * 2.0, c
        end)
        rules.add("fishing.tension", "mod_tension", "before", 1, function(v: number, c: boolean)
            return v * 0.25, c
        end)
        rules.add("fairy.growth", "mod_fairy", "before", 1, function(v: number, c: boolean)
            if rules.tag() == "food" then return v * 3.0, c end
            if rules.tag() == "build" then return v * 2.0, c end
            return v, c
        end)
    )luau";

    const auto loaded = runtime.LoadMods(Span<const sim::ModScriptSet>{&formula_mod, 1u});
    REQUIRE(loaded.has_value());

    // Field formula bridge helpers.
    CHECK(std::abs(EvaluateFieldMoveSpeed(&world.Rules(), 4.0) - 6.0) < kEps);
    CHECK(std::abs(EvaluateFieldEncounterRate(&world.Rules(), 0.4) - 0.1) < kEps);

    // CombatResolver: battle.hit, battle.crit, battle.damage, battle.escape, battle.exp, battle.zenny.
    const entt::entity mod_hero =
        SpawnCombatant(world.Registry(), true, 0u, kInitialHp, kInitialAp, kHeroPower, 15, kHeroAgility);
    const entt::entity mod_enemy =
        SpawnCombatant(world.Registry(), false, 0u, kInitialHp, kInitialAp, 10, kEnemyDefense, kEnemyAgility);
    CharacterGrowth mod_growth;
    CombatResolver mod_resolver{nullptr, nullptr, &mod_growth};
    sim::DeterministicRng mod_rng{kBattleSeed, sim::RngMode::Original};
    const entt::entity mod_allies[]{mod_hero};
    const entt::entity mod_enemies[]{mod_enemy};
    const ActionOutcome mod_atk = mod_resolver.ResolveAction(
        world.Registry(), &content, mod_hero, CommandChoice{.kind = ActionKind::Attack, .target = mod_enemy},
        mod_allies, mod_enemies, FormationId::Normal, 0u, false, CombatOptions{}, mod_rng, nullptr, nullptr,
        &world.Rules());
    CHECK(mod_atk.hit);
    CHECK(mod_atk.critical);
    CHECK(mod_atk.total_amount > base_atk.total_amount * 2);

    // Guaranteed escape via battle.escape == 64.
    sim::PityAccumulator esc_pity{};
    const EscapeOutcome esc = CombatResolver::AttemptEscape(world.Registry(), mod_allies, mod_enemies, 0u, false, false,
                                                            CombatOptions{}, mod_rng, esc_pity, &world.Rules());
    CHECK(esc.escaped);
    CHECK(esc.chance == 64u);

    // AwardVictory: battle.exp * 3, battle.zenny * 4.
    Enemy defeated{};
    defeated.xp = static_cast<i32>(kEnemyXp);
    defeated.money = static_cast<i32>(kEnemyMoney);
    const RewardSummary reward =
        mod_resolver.AwardVictory(world.Registry(), sim::PrototypeDb{}, Span<const Enemy>{&defeated, 1u}, mod_allies,
                                  Span<const StrView>{}, CombatOptions{}, mod_rng, nullptr, &world.Rules());
    CHECK(reward.total_xp == kEnemyXp * 3);
    CHECK(reward.total_zenny == kEnemyMoney * 4);

    // TurnScheduler: enemy boosted ahead of ally + forced EX turn for ally.
    TurnScheduler scheduler;
    const RoundCombatantInput turn_inputs[]{
        {.entity = mod_hero, .is_ally = true, .alive = true, .level = 10, .agility = kHeroAgility},
        {.entity = mod_enemy, .is_ally = false, .alive = true, .level = 10, .agility = kEnemyAgility},
    };
    sim::DeterministicRng turn_rng{kBattleSeed, sim::RngMode::Original};
    scheduler.BuildRoundOrder(turn_inputs, TurnOrderOptions{}, turn_rng, &world.Rules());
    REQUIRE(scheduler.Queue().size() == 3u);
    CHECK(scheduler.Queue()[0].actor == mod_enemy);
    CHECK(scheduler.Queue()[1].actor == mod_hero);
    CHECK(!scheduler.Queue()[1].extra_turn);
    CHECK(scheduler.Queue()[2].actor == mod_hero);
    CHECK(scheduler.Queue()[2].extra_turn);

    // CharacterGrowth: power gain * 2, hp gain + 10.
    const entt::entity growth_hero = SpawnCombatant(world.Registry(), true, 0u, kInitialHp, kInitialAp, 10, 10, 10);
    LevelUpSummary mod_lvl_summary{};
    const i64 mod_hp_before = world.Registry().get<systems::BaseAttributes>(growth_hero).max_hp;
    const i64 mod_pwr_before = world.Registry().get<systems::BaseAttributes>(growth_hero).power;
    REQUIRE(mod_growth.AdvanceOneLevel(world.Registry(), sim::PrototypeDb{}, growth_hero, "ryu", GrowthConfig{},
                                       mod_lvl_summary, nullptr, &world.Rules()));
    CHECK(world.Registry().get<systems::BaseAttributes>(growth_hero).max_hp - mod_hp_before == base_hp_gain + 10);
    CHECK(world.Registry().get<systems::BaseAttributes>(growth_hero).power - mod_pwr_before == base_pwr_gain * 2);

    // DragonSystem: forced 7 AP drain per turn.
    DragonSystem dragons;
    const entt::entity ryu = SpawnCombatant(world.Registry(), true, 0u, kInitialHp, kInitialAp, 20, 20, 20);
    const GeneId flame_gene[]{GeneId::Flame};
    (void)dragons.EnterDragonForm(world.Registry(), ryu, flame_gene);
    const DragonUpkeepOutcome upkeep = DragonSystem::StepUpkeep(world.Registry(), ryu, nullptr, &world.Rules());
    CHECK(upkeep.drained);
    CHECK(upkeep.ap_spent == 7);
    CHECK(upkeep.remaining_ap == kInitialAp - 7);

    // ShopScreen: buy at 0.5x, sell at 2.0x.
    ShopScreen shop;
    shop.Open(0u, content, ShopConfig{}, nullptr, &world.Rules());
    REQUIRE(!shop.Listings().empty());
    CHECK(shop.Listings()[0].unit_price == kItemPrice / 2);
    systems::Inventory inv{};
    inv.currency = kInitialZenny;
    CHECK(shop.BuyItem(0u, 1u, content, inv, &world.Rules()));
    CHECK(inv.currency == kInitialZenny - kItemPrice / 2);
    const i64 base_resale =
        ShopSellPrice(content.items[0].price, content.items[0].category, content.items[0].id, false);
    const i64 zenny_before_sell = inv.currency;
    CHECK(shop.SellItem(0u, 1u, content, inv, &world.Rules()));
    CHECK(inv.currency == zenny_before_sell + base_resale * 2);

    // FishingGame: tension builds at 0.25x baseline rate.
    fishing::FishingGame mod_fish;
    mod_fish.LoadFromCatalog(fish_catalog);
    REQUIRE(mod_fish.EnterSpot(kSpotIndex));
    REQUIRE(mod_fish.SelectTackle(kRodId, kLureId));
    REQUIRE(mod_fish.BeginCast(0.5f));
    for (u32 step = 0u; step < 200u && mod_fish.State() != fishing::FishingState::HookedReel; ++step) {
        mod_fish.Step(fishing::FishingInput{.tech = static_cast<u8>((step % 4u) + 1u)}, 0.1f);
    }
    REQUIRE(mod_fish.State() == fishing::FishingState::HookedReel);
    const f32 mod_initial_tension = mod_fish.Tension();
    REQUIRE(mod_fish.ReelStep(kReelDt, true, false, nullptr, nullptr, &world.Rules()));
    const f32 mod_tension_delta = mod_fish.Tension() - mod_initial_tension;
    CHECK(mod_tension_delta == doctest::Approx(base_tension_delta * 0.25f).epsilon(0.01f));

    // FairyVillage: food * 3, build * 2.
    fairy_village::FairyVillage mod_village;
    for (u32 i = 0u; i < kFairyCount; ++i) {
        mod_village.RecruitFairy(fairy_village::FairyMember{
            .id = i + 1u, .name = "F", .hunting = 3u, .strength = 4u, .business = 2u, .intelligence = 2u});
    }
    REQUIRE(mod_village.AssignJob(1u, fairy_village::FairyJob::Hunt));
    REQUIRE(mod_village.AssignJob(2u, fairy_village::FairyJob::Build));
    const u32 mod_food_before = mod_village.FoodStock();
    const u32 mod_build_before = mod_village.BuildProgress();
    mod_village.StepTicks(kFairyTicks, nullptr, nullptr, &world.Rules());
    CHECK(mod_village.FoodStock() - mod_food_before == base_food_delta * 3u);
    CHECK(mod_village.BuildProgress() - mod_build_before == base_build_delta * 2u);

    // Confirm battle.hit == 0 forces guaranteed miss.
    REQUIRE(runtime
                .ReloadMod("formula_overhaul", R"luau(
                    rules.add("battle.hit", "mod_hit_zero", "before", 1, function(_v: number, c: boolean)
                        return 0.0, c
                    end)
                )luau")
                .has_value());
    const ActionOutcome miss_atk = mod_resolver.ResolveAction(
        world.Registry(), &content, mod_hero, CommandChoice{.kind = ActionKind::Attack, .target = mod_enemy},
        mod_allies, mod_enemies, FormationId::Normal, 0u, false, CombatOptions{}, mod_rng, nullptr, nullptr,
        &world.Rules());
    CHECK(!miss_atk.hit);
    CHECK(miss_atk.total_amount == 0);
    (void)kFishId;
}

TEST_CASE("scripting: VFS pack loader, rich game.* API, and saves round-trip") {
    constexpr i64 kDamagedHp = 12;
    constexpr i64 kDamagedAp = 3;
    constexpr i64 kMaxHp = 150;
    constexpr i64 kMaxAp = 40;
    constexpr u32 kFlagId = 204u;
    constexpr i64 kZennyGrant = 750;
    constexpr u32 kBattleSlot = 5u;

    sim::SimWorld world;
    GameContent base = MakeBaseContent();
    GameContext ctx{};
    ctx.content = &base;

    LuauRuntime runtime{world, ctx, &base};

    // Missing VFS fails cleanly without crashing.
    const auto no_vfs_res = runtime.LoadPackFromVFS(openbof::HostServices{nullptr}.VFS(), "missing", "mods/missing");
    CHECK(!no_vfs_res.has_value());

    // Add a damaged party member so game.heal_party() can be verified.
    const entt::entity hero = SpawnCombatant(world.Registry(), true, 0u, kMaxHp, kMaxAp, 20, 15, 15);
    world.Registry().get<systems::Vitals>(hero).hp = kDamagedHp;
    world.Registry().get<systems::Vitals>(hero).ap = kDamagedAp;
    REQUIRE(systems::AddPartyMember(ctx.party, hero, true));
    ctx.leader = hero;

    Str observed_weather;
    f32 observed_intensity = 0.0f;
    u32 observed_battle_area = 0u;
    u32 observed_battle_slot = 0u;
    bool observed_battle_scripted = false;
    Str observed_notice;
    RuntimeHooks hooks{};
    hooks.on_start_battle = [&](u32 area, u32 slot, bool scripted) {
        observed_battle_area = area;
        observed_battle_slot = slot;
        observed_battle_scripted = scripted;
    };
    hooks.on_notify = [&](StrView message) { observed_notice = Str{message}; };
    hooks.on_set_weather = [&](StrView weather, f32 intensity) {
        observed_weather = Str{weather};
        observed_intensity = intensity;
    };
    runtime.SetHooks(std::move(hooks));

    MemoryVfs fake_fs{};
    fake_fs.files["mods/vfs_pack/data.luau"] = R"luau(--!strict
        data.extend({
            {
                type = "item",
                id = "vfs_elixir",
                name = "VFS Elixir",
                price = 300,
                magnitude = 250,
            },
        })
    )luau";
    fake_fs.files["mods/vfs_pack/data-updates.luau"] = R"luau(--!strict
        assert(data.patch("item", "vfs_elixir", { price = 150 }))
    )luau";
    fake_fs.files["mods/vfs_pack/control.luau"] = R"luau(--!strict
        assert(game.give_item("vfs_elixir", 3) == 3)
        assert(game.add_zenny(750) == 750)
        assert(game.zenny() == 750)
        assert(game.set_flag(204, true))
        assert(game.get_flag(204) == true)
        assert(game.heal_party() == 1)
        assert(game.set_weather("rain", 0.75))
        assert(game.notify("VFS Pack Ready"))
        local idx = game.register_custom_area("astral_shrine", 20, 18, 10, 9, "Astral Shrine", true)
        assert(idx ~= nil and idx >= 250)
        local areas = { game.custom_areas() }
        assert(#areas == 1 and areas[1] == "astral_shrine")
        assert(game.trigger_battle(5, idx, true))
        saves.set("pack_token", "vfs_ok_v1")
    )luau";

    openbof::VFSServiceTable vfs_table{};
    vfs_table.abi_version = openbof::kContractABIVersion;
    vfs_table.struct_size = static_cast<u32>(sizeof(openbof::VFSServiceTable));
    vfs_table.stat_file = &MemoryVfsStat;
    vfs_table.read_file = &MemoryVfsRead;

    openbof::HostServiceTable host_table{};
    host_table.abi_version = openbof::kContractABIVersion;
    host_table.struct_size = static_cast<u32>(sizeof(openbof::HostServiceTable));
    host_table.capability_flags = openbof::kServiceCapVFS;
    host_table.host = &fake_fs;
    host_table.vfs = &vfs_table;

    const auto vfs_view = openbof::HostServices{&host_table}.VFS();
    const auto load_res = runtime.LoadPackFromVFS(vfs_view, "vfs_pack", "mods/vfs_pack");
    REQUIRE(load_res.has_value());

    CHECK(runtime.Content().items.size() == 2u);
    CHECK(runtime.Content().items[1].name == "VFS Elixir");
    CHECK(runtime.Content().items[1].price == 150);
    CHECK(systems::StackCount(ctx.inventory, "vfs_elixir"_id) == 3);
    CHECK(ctx.inventory.currency == kZennyGrant);
    CHECK((ctx.flags[kFlagId / 64u] & (u64{1} << (kFlagId % 64u))) != 0u);
    CHECK(world.Registry().get<systems::Vitals>(hero).hp == kMaxHp);
    CHECK(world.Registry().get<systems::Vitals>(hero).ap == kMaxAp);
    CHECK(runtime.WeatherKind() == "rain");
    CHECK(runtime.WeatherIntensity() == doctest::Approx(0.75f));
    CHECK(observed_weather == "rain");
    CHECK(observed_intensity == doctest::Approx(0.75f));
    CHECK(observed_notice == "VFS Pack Ready");
    CHECK(ctx.session.status_banner == "VFS Pack Ready");

    const auto custom_indices = runtime.CustomAreaIndices();
    REQUIRE(custom_indices.size() == 1u);
    const FieldMap* shrine = ctx.areas.GetOrLoad(runtime.Content(), custom_indices[0]);
    REQUIRE(shrine != nullptr);
    CHECK(shrine->area_id == "astral_shrine");
    CHECK(shrine->width == 20u);
    CHECK(shrine->height == 18u);
    CHECK(observed_battle_area == custom_indices[0]);
    CHECK(observed_battle_slot == kBattleSlot);
    CHECK(observed_battle_scripted);

    // Verify saves.* persist/restore round-trip across a SimWorld::ModSaves() snapshot restore.
    runtime.PersistModSaves();
    const auto snapshot = world.ModSaves().get("vfs_pack");
    REQUIRE(snapshot.has_value());
    const std::vector<byte> saved_bytes(snapshot->begin(), snapshot->end());
    REQUIRE(runtime.Host()
                .EvalModChunk("vfs_pack", "mutate_save", R"luau(
                    saves.set("pack_token", "dirty_value")
                    assert(saves.get("pack_token") == "dirty_value")
                )luau")
                .has_value());
    world.ModSaves().Set("vfs_pack", ByteSpan{saved_bytes});
    runtime.RestoreModSaves();
    CHECK(runtime.Host()
              .EvalModChunk("vfs_pack", "verify_save", R"luau(
                  assert(saves.get("pack_token") == "vfs_ok_v1")
              )luau")
              .has_value());
}
