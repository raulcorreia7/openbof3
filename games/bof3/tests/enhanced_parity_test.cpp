#include <bof3/enhanced_services.hpp>

#include "../src/activities.hpp"
#include "../src/mod_menu.hpp"
#include "../src/session.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <iostream>
#include <string>

namespace {

using namespace bof3;

TEST_CASE("enhanced_parity_test: AREA030 fish records score in tenths and promote at the threshold") {
    using namespace engine::sim;
    Session game;
    PrototypeDb db;
    PrototypeRecord species;
    species.category = "fish";
    species.id = "56";
    species.numbers["max_cm"] = 30;
    species.numbers["points"] = 100;
    db.upsert(std::move(species));
    game.prototypes = &db;
    const std::vector<Item> catalog{{.name = "Jellyfish",
                                     .id = 56,
                                     .category = 0,
                                     .price = 10,
                                     .pwr = 0,
                                     .def = 0,
                                     .agl = 0,
                                     .effect = 416,
                                     .magnitude = 20}};
    game.catalog = catalog;
    Activities panel;
    const auto records = [&](StrView length, StrView expected) {
        game.world.mod_saves().set("bof3.fishing.56", std::as_bytes(std::span{length}));
        panel.open(game, Activity::Fishing);
        REQUIRE_FALSE(panel.update(game, HostInputDown, 0.01f));
        REQUIRE_FALSE(panel.update(game, HostInputConfirm, 0.01f));
        RenderFrameOutput frame;
        panel.draw(game, frame);
        CHECK(std::ranges::count(frame.labels, expected, &RenderLabel::text) == 1);
    };
    records("0", "Fish records    0 points    Rank 0");
    records("29", "Fish records    90 points    Rank 0");
    records("30", "Fish records    100 points    Rank 1");
    records("31", "Fish records    100 points    Rank 1");
}

TEST_CASE("enhanced_parity_test: COMMU00 stock uses hunter aptitude and feeds each worker twice") {
    using namespace engine::sim;
    Session game;
    PrototypeDb db;
    PrototypeRecord hunter;
    hunter.category = "fairy";
    hunter.id = "0";
    hunter.numbers["hunting"] = 3;
    db.upsert(std::move(hunter));
    game.prototypes = &db;
    Activities panel;
    const auto advance = [&](StrView state, StrView expected) {
        game.world.mod_saves().set("bof3.village", std::as_bytes(std::span{state}));
        panel.open(game, Activity::FairyVillage);
        REQUIRE_FALSE(panel.update(game, HostInputConfirm, 0.01f));
        RenderFrameOutput frame;
        panel.draw(game, frame);
        CHECK(std::ranges::any_of(frame.labels, [&](const auto& label) { return label.text.starts_with(expected); }));
    };
    advance("0 10 1 3 2 0 0 0 0 0 0", "Day 1    Food 10    ");
    advance("0 5 0 0 0 0 0 0 0 0 0", "Day 1    Food 0    ");
    advance("0 98 1 1 1 0 0 0 0 0 0", "Day 1    Food 104    ");
    auto& food_cap = game.world.rules().get_or_create<LuauRuleContext>("bof3.village_food_limit"_id);
    food_cap.add_rule("vanilla_caps_village_food"_id, RuleStage::After, 100,
                      [](LuauRuleContext& ctx, bool&) { ctx.value = std::min(ctx.value, 99.0); });
    advance("0 98 1 1 1 0 0 0 0 0 0", "Day 1    Food 99    ");
}

TEST_CASE("enhanced_parity_test: Shisu_ScoreDish requires 51 points and caps kneading at eight rounds") {
    ShisuRecipe recipe{{9, 5, 2, 5}, 2};
    CHECK_FALSE(recipe.balanced()); // 50
    recipe.portions[3] = 6;
    CHECK(recipe.balanced()); // 51
    recipe = {{9, 1, 0, 0}, 0};
    for (u32 round = 0; round < 8; ++round) REQUIRE(recipe.knead());
    CHECK_FALSE(recipe.knead());
    CHECK(recipe.portions[1] == 1);
    CHECK_FALSE(recipe.balanced());

    // Shisu_End spends the fish and seed even on a failed dish with no seasonings.
    using namespace engine::sim;
    Session game;
    game.inventory.items = {{item_id(0, 77), 1}, {item_id(0, 35), 1}};
    Activities panel;
    panel.open(game, Activity::Minigame);
    auto press = [&](u32 key) { REQUIRE_FALSE(panel.update(game, key, 0.01f)); };
    press(HostInputConfirm);
    press(HostInputConfirm);
    press(HostInputDown);
    press(HostInputConfirm);
    for (u32 i = 0; i < 3; ++i) press(HostInputDown);
    press(HostInputConfirm);
    press(HostInputDown);
    press(HostInputConfirm);
    CHECK(game.inventory.items.empty());
}

TEST_CASE("enhanced_parity_test: test_bounded_lz4_rewind_and_quick_save") {
    constexpr usize kTightCapBytes = 16u * 1024u;
    QuickSaveRewindService service(kTightCapBytes);

    SaveDiary last_diary;
    u64 expected_last_checksum = 0;
    for (u64 tick = 1u; tick <= 240u; ++tick) {
        SaveDiary diary;
        diary.slice.area_id = "area001_dauna_mine";
        diary.slice.area_width = 64u;
        diary.slice.area_height = 64u;
        diary.slice.player_pos = Vec3{static_cast<f32>(tick) * 0.25f, 0.0f, 4.0f};
        diary.slice.zenny = 1000 + static_cast<i64>(tick) * 25;
        diary.slice.inventory_items.emplace_back(1u, 10 + static_cast<i64>(tick % 50u));
        diary.skill_notes = {101u, 102u, 103u, 104u};
        diary.dragon_genes = {"flame", "frost", "thunder", "radiance"};
        // Realistic repetitive ECS snapshot JSON payload that LZ4 compresses strongly
        diary.slice.ecs_snapshot_json =
            "{\"tick\":" + std::to_string(tick) +
            ",\"entities\":[{\"id\":1,\"hp\":500,\"ap\":120},{\"id\":2,\"hp\":480,\"ap\":200},"
            "{\"id\":3,\"hp\":620,\"ap\":80},{\"id\":4,\"hp\":440,\"ap\":140}],"
            "\"flags\":\"dauna_mine_clear_cedar_woods_clear_bunyan_camp_clear\"}";
        diary.checksum = compute_save_diary_checksum(diary);

        REQUIRE_MESSAGE(service.record_diary_snapshot(tick, diary), "RewindBuffer push_frame failed");
        REQUIRE_MESSAGE(service.rewind.compressed_bytes() <= kTightCapBytes, "RewindBuffer exceeded max_bytes cap!");

        if (tick == 240u) {
            last_diary = diary;
            expected_last_checksum = diary.checksum;
            service.quick_save(1u, diary);
        }
    }

    const f64 ratio = service.rewind.compression_ratio();
    const usize frames_kept = service.rewind.frame_count();
    const usize bytes_used = service.rewind.compressed_bytes();
    REQUIRE_MESSAGE((ratio > 1.2 && frames_kept > 10u && bytes_used <= kTightCapBytes),
                    "RewindBuffer compression or eviction sanity failed");

    // Rewind newest frame and verify bit-exact checksum & state restoration
    SaveDiary rewound;
    u64 rewound_tick = 0;
    REQUIRE_MESSAGE(service.rewind_diary(rewound, &rewound_tick), "RewindBuffer step_back failed");
    REQUIRE_MESSAGE(rewound_tick == 240u, "rewound tick mismatch");
    REQUIRE_MESSAGE(compute_save_diary_checksum(rewound) == expected_last_checksum,
                    "rewound SaveDiary checksum mismatch!");
    REQUIRE_MESSAGE(
        (rewound.slice.zenny == last_diary.slice.zenny && rewound.slice.area_id == last_diary.slice.area_id),
        "rewound SaveDiary payload mismatch");

    // Quick-load verification
    SaveDiary loaded;
    REQUIRE_MESSAGE(service.quick_load(1u, loaded), "quick_load failed");
    REQUIRE_MESSAGE(compute_save_diary_checksum(loaded) == expected_last_checksum,
                    "quick_load SaveDiary checksum mismatch!");

    std::cout << "[bof3_enhanced_parity] rewind_frames=" << frames_kept << " compressed_bytes=" << bytes_used << "/"
              << kTightCapBytes << " ratio=" << ratio << "x\n";
}

TEST_CASE("enhanced_parity_test: test_qol_settings_themes_and_hud") {
    EnhancedSettings settings;
    settings.register_default_themes();
    REQUIRE_MESSAGE((settings.themes.size() >= 4u && settings.active_theme() != nullptr), "default themes missing");

    settings.qol.set_speed(8.0f);
    REQUIRE_MESSAGE(std::abs(settings.qol.sim_speed_multiplier - 8.0f) < 1e-5f, "8x fast-forward failed");
    settings.qol.set_speed(99.0f);
    REQUIRE_MESSAGE(std::abs(settings.qol.sim_speed_multiplier - 8.0f) < 1e-5f, "fast-forward clamp failed");
    settings.qol.instant_dialogue = true;
    settings.qol.turbo_advance = true;
    settings.qol.fast_battle_anim = true;
    settings.qol.auto_dash = true;

    settings.display_profile = DisplayProfile::Superwide32x9;
    settings.glyph_style = GlyphStyle::Keyboard;
    settings.rng_mode = RngMode::ClassicTable;
    settings.input.register_default_bindings();
    settings.input.bind_key(88u, InputAction::Dash);
    REQUIRE_MESSAGE(settings.input.resolve_key(88u) == InputAction::Dash, "input remap failed");

    const PerfHudSnapshot hud{120.0f, 8.33f, 0u, 24576u, 8192u, 19u};
    REQUIRE_MESSAGE((hud.fps >= 120.0f && hud.steady_allocs == 0u && hud.active_packs == 19u),
                    "PerfHudSnapshot failed");
}

TEST_CASE("enhanced_parity_test: test_19_rung1_packs_and_13_languages_offline") {
    ModManager mods;
    mods.register_all_19_rung1_packs();
    REQUIRE_MESSAGE(mods.packs.size() == 19u, "expected all 19 optional Rung-1 Luau packs");

    engine::sim::SimWorld world;
    engine::sim::LuauHost luau(world);
    const foundation::io::version sdk_ver{0, 1, 0};

    // Enable all 19/19 packs, resolve load order, and apply to LuauHost offline!
    for (const auto& p : mods.packs) {
        REQUIRE_MESSAGE(mods.set_enabled(p.id, true), "failed to enable Rung-1 pack");
    }
    REQUIRE_MESSAGE(mods.enabled_count() == 19u, "expected 19/19 packs enabled");
    const auto applied_all = mods.apply_active_packs_to_luau(luau, sdk_ver);
    REQUIRE_MESSAGE((applied_all.has_value() && *applied_all == 19u),
                    (applied_all ? "expected 19/19 packs applied" : applied_all.error().c_str()));

    // Toggle all 19/19 packs cleanly back off
    for (const auto& p : mods.packs) {
        REQUIRE_MESSAGE(mods.set_enabled(p.id, false), "failed to disable Rung-1 pack");
    }
    REQUIRE_MESSAGE(mods.enabled_count() == 0u, "expected 0/19 packs enabled after toggle off");

    // Toggle all 13/13 languages offline
    LocaleCatalog locales;
    locales.register_13_language_defaults();
    REQUIRE_MESSAGE(locales.language_count() == 13u, "expected 13 languages");
    static constexpr std::array<StrView, 13> kLocales{
        "en", "ja", "ko", "zh_hans", "zh_hant", "ar", "he", "hi", "th", "ru", "el", "vi", "de",
    };
    for (const StrView loc : kLocales) {
        locales.set_locale(loc);
        REQUIRE_MESSAGE(!locales.get("title.start").empty(), "locale toggle returned empty string");
    }

    std::cout << "[bof3_enhanced_parity] PASS (rung1_packs=19/19 toggled offline, languages=13/13 toggled offline)\n";
}

TEST_CASE("enhanced_parity_test: test_select_to_edit_overlays") {
    EnhancedSettings settings;
    settings.register_default_themes();
    ModManager mods;
    mods.register_all_19_rung1_packs();
    u32 party_leader = 0u;
    FormationKind formation = FormationKind::Default;

    EnhancedOverlayController overlay;
    overlay.sync_from_state(settings, mods, party_leader, formation);

    // 1. Settings tab: stray Left/Right on every row while browsing MUST cause 0 mutations!
    overlay.active_tab = EnhancedOverlayTab::Settings;
    for (usize i = 0; i < overlay.active_menu().rows.size(); ++i) {
        REQUIRE_MESSAGE(!overlay.adjust_horizontal(1), "browse Right in Settings must be no-op");
        REQUIRE_MESSAGE(!overlay.adjust_horizontal(-1), "browse Left in Settings must be no-op");
        (void)overlay.move_vertical(1);
    }
    REQUIRE_MESSAGE(std::abs(settings.qol.sim_speed_multiplier - 1.0f) < 1e-5f, "browse mutated sim_speed!");

    // Select sim_speed (row 0), adjust draft to 4x, verify live settings STILL 1x, Cancel reverts!
    overlay.active_menu().cursor = 0u;
    REQUIRE_MESSAGE(!overlay.confirm_and_apply(settings, mods, party_leader, formation),
                    "Confirm in Browse enters Editing");
    REQUIRE_MESSAGE((overlay.active_menu().is_editing() && overlay.active_menu().rows[0].active_edit_indicator),
                    "Settings row 0 edit indicator not active");
    REQUIRE_MESSAGE(overlay.active_menu().rows[0].format_value_display().contains("[EDIT]"), "missing [EDIT] marker");
    REQUIRE_MESSAGE(!overlay.move_vertical(1), "vertical move must be locked while editing Settings");
    REQUIRE_MESSAGE(overlay.adjust_horizontal(3), "draft adjust failed");
    REQUIRE_MESSAGE(std::abs(settings.qol.sim_speed_multiplier - 1.0f) < 1e-5f,
                    "draft mutated live settings before Confirm!");
    REQUIRE_MESSAGE((overlay.cancel() && !overlay.active_menu().is_editing()), "Cancel did not exit Editing");
    REQUIRE_MESSAGE(overlay.active_menu().rows[0].value == 1, "Cancel did not revert draft");

    // Re-enter Editing, adjust to 4x, Confirm commits to EnhancedSettings!
    (void)overlay.confirm_and_apply(settings, mods, party_leader, formation);
    REQUIRE_MESSAGE(overlay.adjust_horizontal(3), "draft adjust 2 failed");
    REQUIRE_MESSAGE(overlay.confirm_and_apply(settings, mods, party_leader, formation),
                    "Confirm in Editing should commit");
    REQUIRE_MESSAGE(std::abs(settings.qol.sim_speed_multiplier - 4.0f) < 1e-5f, "committed sim_speed did not apply!");

    // 2. Party/Cheats tab: browse Left/Right = 0 mutations; Select -> toggle -> Confirm commits!
    overlay.active_tab = EnhancedOverlayTab::PartyCheats;
    REQUIRE_MESSAGE((!overlay.adjust_horizontal(1) && !settings.qol.instant_dialogue), "browse mutated Party/Cheats!");
    (void)overlay.confirm_and_apply(settings, mods, party_leader, formation);
    REQUIRE_MESSAGE((overlay.adjust_horizontal(1) && !settings.qol.instant_dialogue),
                    "draft mutated instant_dialogue early!");
    REQUIRE_MESSAGE(
        (overlay.confirm_and_apply(settings, mods, party_leader, formation) && settings.qol.instant_dialogue),
        "Confirm did not commit instant_dialogue");

    // 3. Mod Manager tab: browse Left/Right = 0 mutations; Select -> toggle -> Cancel reverts; Select -> toggle ->
    // Confirm commits!
    overlay.active_tab = EnhancedOverlayTab::ModManager;
    REQUIRE_MESSAGE((!overlay.adjust_horizontal(1) && mods.enabled_count() == 0u), "browse mutated ModManager!");
    (void)overlay.confirm_and_apply(settings, mods, party_leader, formation);
    REQUIRE_MESSAGE((overlay.adjust_horizontal(1) && mods.enabled_count() == 0u), "draft mutated ModManager early!");
    REQUIRE_MESSAGE((overlay.cancel() && mods.enabled_count() == 0u), "Cancel in ModManager failed");
    (void)overlay.confirm_and_apply(settings, mods, party_leader, formation);
    REQUIRE_MESSAGE(overlay.adjust_horizontal(1), "ModManager toggle failed");
    REQUIRE_MESSAGE((overlay.confirm_and_apply(settings, mods, party_leader, formation) && mods.enabled_count() == 1u),
                    "Confirm in ModManager did not commit pack toggle");

    std::cout << "[bof3_enhanced_parity] PASS (select_to_edit: Settings+PartyCheats+ModManager browse=0 mutations, "
                 "cancel=revert, confirm=commit)\n";
}

TEST_CASE("enhanced_parity_test: mod settings change gameplay after confirm and persist across sessions") {
    namespace fs = std::filesystem;
    using namespace engine::sim;
    const auto pack = fs::path{__FILE__}.parent_path().parent_path() / "packs/astral";
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto profile = fs::temp_directory_path() / ("astral-" + std::to_string(nonce));
    REQUIRE(fs::create_directory(profile));
    struct Cleanup {
        fs::path path;
        ~Cleanup() {
            std::error_code error;
            fs::remove_all(path, error);
        }
    } cleanup{profile};

    for (const bool restart : {false, true}) {
        SimWorld world;
        register_rpg_pipelines(world);
        ModMenu menu(world);
        REQUIRE_MESSAGE(menu.load(pack.string(), profile.string()), menu.status());
        const auto damage = [&] { return evaluate_cap_rule(world, "bof3.luau_damage_mod"_id, 12); };
        if (restart) {
            CHECK(damage() == 36);
            continue;
        }
        PartyRoster roster;
        MasterCatalog masters;
        DragonGeneBank genes;
        menu.apply_party(roster, masters, genes);
        REQUIRE(roster.active.size() == 6);
        const auto actor = roster.active.front();
        CHECK(world.registry().get<ActorStats>(actor).level == 500);
        CHECK(world.registry().get<Apprenticeship>(actor).master_id == "astral");
        CHECK(has_ability(world.registry().get<AbilityBook>(actor), 9001));
        REQUIRE(genes.has("aurora"));
        const std::array<StrView, 1> fusion{"aurora"};
        CHECK(fuse_dragon_genes(world, &menu.host().prototypes(), fusion).custom_mod_form);

        REQUIRE(menu.input(HostInputDown));
        REQUIRE(menu.input(HostInputRight));
        CHECK(damage() == 24);
        for (const auto finish : {HostInputCancel, HostInputConfirm}) {
            REQUIRE(menu.input(HostInputConfirm));
            REQUIRE(menu.editing());
            REQUIRE(menu.input(HostInputRight));
            CHECK(damage() == 24);
            REQUIRE(menu.input(finish));
            CHECK_FALSE(menu.editing());
            CHECK(damage() == (finish == HostInputCancel ? 24 : 36));
        }
        REQUIRE_MESSAGE(menu.reload(), menu.status());
        CHECK(damage() == 36);
    }
}

} // namespace
