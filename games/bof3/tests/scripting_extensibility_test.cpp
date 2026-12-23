#include <bof3/systems/inventory.hpp>
#include <bof3/systems/stats.hpp>

#include "../src/scripting/luau_runtime.hpp"

#include <cassert>
#include <cmath>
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

} // namespace

TEST_CASE("scripting: unshackled DLC and mod extensibility") {
    CHECK(RunDlcExtensibilityTest() == 0);
}
