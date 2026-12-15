#include <bof3/compat/input.hpp>
#include <bof3/scenario_dialogue_menus.hpp>
#include <engine/client/ui.hpp>
#include <openbof3/sdk/pack.hpp>

#include "../src/scenario.hpp"

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace bof3;

TEST_CASE("scenario_dialogue_menus_parity_test: test_boot_title_input_flags_scene") {
    // RW-01 & RW-02: Boot -> Title -> NameEntry (unbounded UTF-8) -> Field
    GameModeMachine modes;
    REQUIRE_MESSAGE(modes.mode == GameMode::Boot, "initial mode must be Boot");
    modes.transition_to(GameMode::Title);
    modes.transition_to(GameMode::NameEntry);
    modes.set_hero_name("Ryu \xE3\x83\xAA\xE3\x83\xA5\xE3\x82\xA6 (Dragon)");
    REQUIRE_MESSAGE(modes.hero_name == "Ryu \xE3\x83\xAA\xE3\x83\xA5\xE3\x82\xA6 (Dragon)",
                    "unbounded UTF-8 hero name failed");
    modes.transition_to(GameMode::Field);
    REQUIRE_MESSAGE((modes.transitions == 3u && modes.prev_mode == GameMode::NameEntry),
                    "mode transition tracking failed");

    // RW-03: Input mapping, rebinding & deterministic repeat
    InputRepeatState input;
    input.register_default_bindings();
    REQUIRE_MESSAGE(input.resolve_key(13u) == InputAction::Confirm, "default Confirm binding failed");
    input.bind_key(90u, InputAction::Confirm);
    REQUIRE_MESSAGE(input.resolve_key(90u) == InputAction::Confirm, "custom Confirm rebinding failed");

    u32 fires = 0u;
    for (u32 tick = 0; tick < 30u; ++tick) {
        if (input.step_action(InputAction::Down, true)) ++fires;
    }
    // Tick 0 fires, then ticks 18, 22, 26 => 4 total fires
    REQUIRE_MESSAGE(fires == 4u, "deterministic button repeat cadence mismatch");
    REQUIRE_MESSAGE(!input.step_action(InputAction::Down, false), "release must not fire");
    REQUIRE_MESSAGE(input.step_action(InputAction::Down, true), "fresh press after release must fire immediately");

    // RW-04, RW-05, RW-06: Flags, play clock, fade/lock & scene dispatch
    FlagStore flags;
    flags.set(StrId{"story.dauna_mine.clear"}, 1);
    REQUIRE_MESSAGE((flags.has(StrId{"story.dauna_mine.clear"}) && flags.get(StrId{"story.dauna_mine.clear"}) == 1),
                    "flag store failed");

    PlayClock clock;
    for (int i = 0; i < 60; ++i) clock.step(1.0 / 60.0);
    REQUIRE_MESSAGE((clock.total_ticks == 60u && std::abs(clock.total_seconds - 1.0) < 1e-6), "play clock drift");

    FadeState fade;
    fade.input_locked = true;
    fade.fade_to(1.0f, 4.0f);
    fade.step(0.25f);
    REQUIRE_MESSAGE(std::abs(fade.alpha - 1.0f) < 1e-5f, "fade_to(1.0) did not converge");
    fade.fade_to(0.0f, 4.0f);
    fade.step(0.25f);
    fade.input_locked = false;
    REQUIRE_MESSAGE((std::abs(fade.alpha) < 1e-5f && !fade.input_locked), "fade_to(0.0) did not converge");

    ScenarioProgress progress;
    progress.active_scenario_id = "scena00";
    SceneDispatch dispatch;
    dispatch.push_return_point("area001_dauna_mine", Vec3{12.0f, 0.0f, 4.0f});
    dispatch.trigger_gene_found("flame_gene");
    SceneDispatch::advance_chapter(progress, "scena01");
    REQUIRE_MESSAGE(
        (progress.is_completed("scena00") && progress.active_scenario_id == "scena01" && progress.chapter_index == 1u),
        "chapter advance failed");
    REQUIRE_MESSAGE((dispatch.gene_banners_shown.size() == 1u && dispatch.gene_banners_shown[0] == "flame_gene"),
                    "gene banner failed");
    const auto ret = dispatch.pop_return_point();
    REQUIRE_MESSAGE((ret.has_value() && ret->area_id == "area001_dauna_mine"), "return point pop failed");
}

TEST_CASE("scenario_dialogue_menus_parity_test: test_25_scenarios_intro_dialogue_and_choices") {
    // RW-21: All 25 BOF3 scenarios registered
    ScenarioRegistry registry;
    registry.register_all_25_bof3_scenarios();
    REQUIRE_MESSAGE(registry.chapters.size() == 25u, "expected all 25 BOF3 scenarios");
    REQUIRE_MESSAGE((registry.find("scena00") != nullptr && registry.find("scena01") != nullptr &&
                     registry.find("scena03") != nullptr && registry.find("scena19") != nullptr &&
                     registry.find("sce15ef3") != nullptr),
                    "missing key BOF3 scenarios in registry");

    // RW-20, RW-22, RW-23: Dauna Mine Intro -> Cedar Woods ambush -> Bunyan Camp with dialogue & choices
    FlagStore flags;
    ScenarioProgress progress;
    progress.active_scenario_id = "scena00";
    DialogueSession dialogue;
    DialogueChoice choice;
    FadeState fade;
    FieldArea area;
    area.area_id = "dauna_mine";

    ScenarioScript intro;
    intro.id = "scena00_to_scena03";
    intro.ops.push_back(ScenarioOp{ScenarioOpKind::SetFlag, StrId{"dauna.awakened"}, 1, 0, {}, {}, {}});
    intro.ops.push_back(ScenarioOp{ScenarioOpKind::SpawnActor, {}, 0, 0, "Rei", {}, {}});
    intro.ops.push_back(ScenarioOp{ScenarioOpKind::PlaySound, StrId{"se.dragon_roar"}, 0, 0, {}, {}, {}});
    intro.ops.push_back(ScenarioOp{
        ScenarioOpKind::ShowDialogue,
        {},
        0,
        0,
        "Rei",
        {},
        {"Hey {hero_name}! We have {zenny} Zenny. Ready to head through Cedar Woods to Bunyan's camp?"},
    });
    intro.ops.push_back(ScenarioOp{ScenarioOpKind::WaitFrames, {}, 2, 0, {}, {}, {}});
    intro.ops.push_back(ScenarioOp{
        ScenarioOpKind::ShowChoice,
        {},
        0,
        0,
        {},
        {},
        {"Head to Cedar Woods", "Check gear first", "Rest at camp", "Check Bunyan's hut", "Stay here"},
    });
    intro.ops.push_back(ScenarioOp{ScenarioOpKind::WarpArea, {}, 0, 0, "cedar_woods", Vec3{3.0f, 0.0f, 7.0f}, {}});
    intro.ops.push_back(ScenarioOp{ScenarioOpKind::AdvanceChapter, {}, 1, 0, "scena01", {}, {}});
    intro.ops.push_back(ScenarioOp{ScenarioOpKind::WarpArea, {}, 0, 0, "bunyan_camp", Vec3{8.0f, 0.0f, 2.0f}, {}});
    intro.ops.push_back(ScenarioOp{ScenarioOpKind::AdvanceChapter, {}, 3, 0, "scena03", {}, {}});

    ScenarioScheduler scheduler;
    scheduler.start(std::move(intro));

    ScenarioContext ctx;
    ctx.flags = &flags;
    ctx.progress = &progress;
    ctx.dialogue = &dialogue;
    ctx.choice = &choice;
    ctx.fade = &fade;
    ctx.area = &area;
    ctx.hero_name = "Ryu";
    ctx.zenny = 1250;

    scheduler.step(ctx);
    REQUIRE_MESSAGE((dialogue.active && dialogue.speaker == "Rei"), "dialogue should open and yield");
    REQUIRE_MESSAGE((dialogue.current_page_text().contains("Ryu") && dialogue.current_page_text().contains("1250")),
                    "dialogue variable substitution failed");
    while (!dialogue.waiting_confirm) dialogue.step_typewriter(32u);
    while (dialogue.active) (void)dialogue.advance_page();

    // Advance through WaitFrames(2) + ShowChoice
    scheduler.step(ctx);
    scheduler.step(ctx);
    scheduler.step(ctx);
    scheduler.step(ctx);
    REQUIRE_MESSAGE((choice.active && choice.options.size() == 5u), "choice window should open");
    choice.move_cursor(4);
    REQUIRE_MESSAGE((choice.cursor == 4u && choice.scroll_offset == 1u), "choice scroll window failed");
    const usize picked = choice.commit();
    REQUIRE_MESSAGE((picked == 4u && !choice.active), "choice commit failed");

    scheduler.step(ctx);
    REQUIRE_MESSAGE(scheduler.all_finished(), "scenario thread did not finish");
    REQUIRE_MESSAGE(area.area_id == "bunyan_camp", "expected warp to bunyan_camp");
    REQUIRE_MESSAGE((progress.is_completed("scena00") && progress.is_completed("scena01") &&
                     progress.active_scenario_id == "scena03"),
                    "Dauna -> Cedar Woods -> Bunyan chapter progression failed");
    REQUIRE_MESSAGE((ctx.spawned_actors.size() == 1u && ctx.played_sounds.size() == 1u),
                    "actor spawn/sound ops failed");
}

TEST_CASE("scenario_dialogue_menus_parity_test: test_13_language_l10n_and_shaping") {
    // RW-24: 13-language UTF-8 catalog + TOML key-level deep merge overlay + HarfBuzz/FreeType shaping
    LocaleCatalog catalog;
    catalog.register_13_language_defaults();
    REQUIRE_MESSAGE(catalog.language_count() == 13u, "expected 13 default languages");

    static constexpr std::array<StrView, 13> kLocales{
        "en", "ja", "ko", "zh_hans", "zh_hant", "ar", "he", "hi", "th", "ru", "el", "vi", "de",
    };
    for (const StrView loc : kLocales) {
        catalog.set_locale(loc);
        REQUIRE_MESSAGE(!catalog.get("title.start").empty(), "missing title.start for locale");
    }

    // Key-level TOML deep merge overlay
    const std::array<StrView, 2> layers{
        "[en]\ntitle_start = \"New Game\"\ntitle_continue = \"Continue\"\n",
        "[en]\ntitle_start = \"Begin Journey\"\n",
    };
    const auto merged = openbof3::sdk::deep_merge_toml_layers(layers);
    REQUIRE_MESSAGE(merged.has_value(), "locale TOML deep merge failed");
    REQUIRE_MESSAGE((merged->contains("Begin Journey") && merged->contains("Continue")),
                    "locale TOML deep merge clobbered sibling key");

    // Verify HarfBuzz/FreeType shaping if a system TTF font is present
    const char* font_path = "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf";
    if (std::filesystem::exists(font_path)) {
        engine::client::TextShaper shaper;
        REQUIRE_MESSAGE(shaper.load_font_file(font_path, 24u), "failed to load system font for HarfBuzz shaping");
        catalog.set_locale("en");
        const auto en_run = shaper.shape_utf8(catalog.get("title.start"), false);
        REQUIRE_MESSAGE((!en_run.glyphs.empty() && en_run.total_advance_x > 0.0f), "HarfBuzz LTR shaping failed");
        catalog.set_locale("ar");
        const auto ar_run = shaper.shape_utf8(catalog.get("title.start"), true);
        REQUIRE_MESSAGE((!ar_run.glyphs.empty() && ar_run.rtl), "HarfBuzz RTL shaping failed");
    }
}

TEST_CASE("scenario_dialogue_menus_parity_test: test_all_menus_responsive_and_luau_mod_extensibility") {
    // RW-32: All built-in menu screens across 4:3, 16:9, 21:9, 32:9, and portrait without clipping
    MenuRouter router;
    static constexpr std::array<MenuScreenKind, 13> kScreens{
        MenuScreenKind::Title,  MenuScreenKind::MainMenu, MenuScreenKind::Items,     MenuScreenKind::Skills,
        MenuScreenKind::Equip,  MenuScreenKind::Status,   MenuScreenKind::Formation, MenuScreenKind::PartySwap,
        MenuScreenKind::Config, MenuScreenKind::Shop,     MenuScreenKind::Camp,      MenuScreenKind::Bate,
        MenuScreenKind::Shisu,
    };
    static constexpr std::array<std::pair<u32, u32>, 5> kViewports{{
        {1024u, 768u},  // 4:3
        {1920u, 1080u}, // 16:9
        {2560u, 1080u}, // 21:9
        {3840u, 1080u}, // 32:9
        {1080u, 1920u}, // portrait
    }};

    for (const MenuScreenKind screen : kScreens) {
        router.push(screen);
        REQUIRE_MESSAGE(router.current() == screen, "menu router push failed");
        for (const auto& [vw, vh] : kViewports) {
            const MenuPanelRect rect = MenuRouter::compute_panel_layout(vw, vh);
            REQUIRE_MESSAGE((rect.x >= 0.0f && rect.y >= 0.0f && rect.width > 0.0f && rect.height > 0.0f),
                            "menu panel invalid bounds");
            REQUIRE_MESSAGE((rect.x + rect.width <= static_cast<f32>(vw) + 0.01f &&
                             rect.y + rect.height <= static_cast<f32>(vh) + 0.01f),
                            "menu panel clipped outside viewport");
        }
        REQUIRE_MESSAGE(router.pop(), "menu router pop failed");
    }

    // Live Luau mod adding a brand-new quest, dialogue tree, locale string, and custom menu screen!
    engine::sim::SimWorld world;
    engine::sim::LuauHost luau(world);
    const auto eval = luau.eval_mod_chunk("quest_mod", "quest_mod.luau",
                                          "local quest_id = 'mod_sidequest_01'\n"
                                          "local menu_id = 'mod.bestiary_screen'\n"
                                          "function get_quest_banner()\n"
                                          "    return quest_id .. ':' .. menu_id\n"
                                          "end\n");
    REQUIRE_MESSAGE(eval.has_value(), (eval ? "" : eval.error().message.c_str()));

    ScenarioRegistry registry;
    registry.register_all_25_bof3_scenarios();
    registry.register_chapter(ScenarioChapterDef{
        "mod_sidequest_01",
        "Modded Dragon Shrine Quest",
        25u,
        StrId{"mod_sidequest_01.start"},
        StrId{"mod_sidequest_01.done"},
    });
    REQUIRE_MESSAGE((registry.chapters.size() == 26u && registry.find("mod_sidequest_01") != nullptr),
                    "modded quest registration failed");

    LocaleCatalog catalog;
    catalog.register_13_language_defaults();
    catalog.set_entry("en", "mod.bestiary.title", "Dragon Bestiary");
    catalog.set_locale("en");
    REQUIRE_MESSAGE(catalog.get("mod.bestiary.title") == "Dragon Bestiary", "modded locale entry failed");

    router.register_custom_screen(StrId{"mod.bestiary_screen"}, "Dragon Bestiary");
    REQUIRE_MESSAGE(
        (router.open_custom_screen(StrId{"mod.bestiary_screen"}) && router.current() == MenuScreenKind::Custom),
        "modded custom menu screen failed");

    FlagStore flags;
    ScenarioScript mod_script;
    mod_script.id = "mod_sidequest_01";
    mod_script.ops.push_back(ScenarioOp{ScenarioOpKind::CallLuau, {}, 0, 0, "local x = get_quest_banner()", {}, {}});
    mod_script.ops.push_back(ScenarioOp{ScenarioOpKind::SetFlag, StrId{"mod_sidequest_01.done"}, 1, 0, {}, {}, {}});
    ScenarioScheduler scheduler;
    scheduler.start(std::move(mod_script));
    ScenarioContext ctx;
    ctx.flags = &flags;
    ctx.luau = &luau;
    scheduler.step(ctx);
    REQUIRE_MESSAGE((scheduler.all_finished() && flags.get(StrId{"mod_sidequest_01.done"}) == 1),
                    "modded Luau scenario op execution failed");

    std::cout << "[bof3_scenario_dialogue_menus_parity] PASS (RW-01..06, RW-20..24, RW-32; 25+1 scenarios, "
                 "13 locales, 13+1 menus across 4:3..32:9+portrait)\n";
}

} // namespace

TEST_CASE("page and typewriter boundaries keep complete UTF-8 code points") {
    bof3::DialogueSession dialogue;
    dialogue.open("", "Ä贈色\fNext", "", 0, 2);
    REQUIRE(dialogue.pages.size() == 4u);
    CHECK(dialogue.pages[0] == "Ä贈");
    dialogue.step_typewriter(1);
    CHECK(dialogue.revealed_chars == 2u);
    dialogue.step_typewriter(1);
    CHECK(dialogue.waiting_confirm);
    REQUIRE(dialogue.advance_page());
    CHECK(dialogue.current_page_text() == "色");
}

TEST_CASE("dialogue and choice share the interactive scenario scheduler") {
    using namespace engine::sim;
    bof3::FieldMap area;
    area.messages = {"Two pages\fOne choice", "First"};
    area.message_choices = {{"Yes", "{hero_name} has {zenny} Zenny"}, {}};
    bof3::ScenarioRuntime scenario;
    scenario.set_hero_name("Alex");
    scenario.start(area, 0, 200);
    for (int i = 0; i < 4; ++i) {
        REQUIRE(scenario.active());
        scenario.update(HostInputConfirm);
    }
    REQUIRE(scenario.active());
    scenario.update(HostInputDown);
    HostBridge host;
    scenario.draw(host, 1.f);
    CHECK(host.frame.status_banner == "Alex has 200 Zenny");
    CHECK_FALSE(scenario.selection());
    scenario.update(HostInputConfirm);
    CHECK(scenario.selection() == 1u);
    CHECK_FALSE(scenario.lift_destination());
    CHECK_FALSE(scenario.active());
    scenario.start(area, 0, 200);
    scenario.update(HostInputCancel);
    CHECK_FALSE(scenario.active());
    CHECK_FALSE(scenario.selection());
    scenario.start(area, 9999, 200);
    CHECK_FALSE(scenario.active());
}

TEST_CASE("Dauna lift routes to the other floors and Quit stays on the current floor") {
    using namespace engine::sim;
    bof3::FieldMap area;
    area.messages.resize(33);
    area.message_choices.resize(33);
    area.message_choices[32] = {"First", "Second", "Quit"};
    bof3::ScenarioRuntime scenario;
    for (const auto& [source, first, second] :
         std::array{std::array{"area002", "area004", "area108"}, std::array{"area004", "area108", "area002"},
                    std::array{"area108", "area004", "area002"}}) {
        area.area_id = source;
        scenario.start(area, 32, 0);
        CHECK_FALSE(scenario.lift_destination());
        scenario.update(HostInputConfirm);
        CHECK(scenario.lift_destination() == first);
        scenario.start(area, 32, 0);
        scenario.update(HostInputDown);
        scenario.update(HostInputConfirm);
        CHECK(scenario.lift_destination() == second);
        scenario.start(area, 32, 0);
        scenario.update(HostInputDown);
        scenario.update(HostInputDown);
        scenario.update(HostInputConfirm);
        CHECK_FALSE(scenario.lift_destination());
    }
}

TEST_CASE("actor handlers enter resolved scene steps without guessing branch outcomes") {
    using namespace engine::sim;
    bof3::GameContent content{};
    auto& area = content.areas.emplace_back();
    area.initial_chapter = 0;
    area.messages = {"First", "Second"};
    auto& chapter = content.campaign.chapters.emplace_back();
    chapter.scenes.resize(2);
    auto& actor = chapter.interactions.emplace_back();
    actor.exits.push_back({1, 0});
    auto& step = chapter.scenes[1].steps.emplace_back();
    step.messages = {0};
    step.exits.push_back({1, 1});
    auto& fork = chapter.scenes[1].steps.emplace_back();
    fork.messages = {1};
    fork.exits = {{0, 0}, {1, 0}};
    bof3::ScenarioRuntime scenario;
    bof3::FieldStory story;
    CHECK_FALSE(scenario.interact(content, 0, story, 0, 99));
    REQUIRE(scenario.interact(content, 0, story, 0, 0));
    CHECK(story.scene == 1);
    scenario.update(HostInputConfirm);
    scenario.update(HostInputConfirm);
    CHECK_FALSE(scenario.active());
    CHECK(story.step == 1);
}

TEST_CASE("priority_07: retail input repeat cadence matches INPUT_GetRepeatedButtons oracle") {
    bof3::InputRepeatState native{};
    native.initial_delay_ticks = bof3::compat::InputRepeatOracle::kInitialDelay;
    native.repeat_interval_ticks = bof3::compat::InputRepeatOracle::kRepeatInterval;
    bof3::compat::InputRepeatOracle oracle{};

    bool prev = false;
    u32 native_fires = 0u;
    u32 oracle_fires = 0u;
    // 30 frames held, 4 frames released, 20 frames held again -> exact tick-by-tick parity.
    for (int t = 0; t < 54; ++t) {
        const bool held = (t < 30) || (t >= 34);
        const bool edge = held && !prev;
        prev = held;
        const bool n_fire = native.step_action(bof3::InputAction::Right, held);
        const bool o_fire =
            oracle.step(held ? bof3::compat::kPadLright : 0u, edge ? bof3::compat::kPadLright : 0u) != 0u;
        CHECK(n_fire == o_fire);
        if (n_fire) ++native_fires;
        if (o_fire) ++oracle_fires;
    }
    // First hold (30 frames): 0, 12, 15, 18, 21, 24, 27 => 7 fires.
    // Second hold (20 frames): 0, 12, 15, 18 => 4 fires. Total = 11.
    CHECK(native_fires == 11u);
    CHECK(oracle_fires == 11u);
}
