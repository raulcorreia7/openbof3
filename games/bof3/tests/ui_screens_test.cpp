#include <bof3/ui/bof3_ui_system.hpp>
#include <bof3/ui/ui_screen_validator.hpp>
#include <engine/base/arena.hpp>

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace {

using namespace bof3::ui;
using namespace core;

namespace fs = std::filesystem;

[[nodiscard]] Str read_file_text(const fs::path& path) {
    std::ifstream in(path);
    REQUIRE_MESSAGE(in.good(), path.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

struct UIAssetBundle {
    std::vector<Str> all_rel_paths;
    std::vector<std::pair<Str, Str>> styles;
    std::vector<std::pair<Str, Str>> components;
    std::vector<std::pair<Str, Str>> screens;
};

[[nodiscard]] UIAssetBundle load_ui_bundle() {
    UIAssetBundle bundle;
    const fs::path root{BOF3_UI_DIR};
    for (const auto& subdir : {"styles", "components", "screens"}) {
        const fs::path dir = root / subdir;
        REQUIRE(fs::is_directory(dir));
        for (const auto& entry : fs::directory_iterator(dir)) {
            if (!entry.is_regular_file()) continue;
            const Str rel = Str{subdir} + "/" + entry.path().filename().string();
            const Str text = read_file_text(entry.path());
            bundle.all_rel_paths.push_back(rel);
            if (StrView{subdir} == "styles") bundle.styles.emplace_back(rel, text);
            if (StrView{subdir} == "components") bundle.components.emplace_back(rel, text);
            if (StrView{subdir} == "screens") bundle.screens.emplace_back(rel, text);
        }
    }
    return bundle;
}

TEST_CASE("bof3_ui_screens: validates all RCSS stylesheets, components, and screens") {
    const UIAssetBundle bundle = load_ui_bundle();
    CHECK(bundle.styles.size() == 4u);
    CHECK(bundle.components.size() == 8u);
    CHECK(bundle.screens.size() == 7u);

    for (const auto& [path, text] : bundle.styles) {
        const bool token_only = path.ends_with("components.rcss");
        const UIValidationReport report = UIScreenValidator::validate_rcss(path, text, token_only);
        CHECK_MESSAGE(report.ok(), path, ": ", report.errors.empty() ? "" : report.errors[0]);
    }
    for (const auto& [path, text] : bundle.components) {
        const UIValidationReport report = UIScreenValidator::validate_rml(path, text, bundle.all_rel_paths, false);
        CHECK_MESSAGE(report.ok(), path, ": ", report.errors.empty() ? "" : report.errors[0]);
    }
    for (const auto& [path, text] : bundle.screens) {
        const UIValidationReport report = UIScreenValidator::validate_rml(path, text, bundle.all_rel_paths, true);
        CHECK_MESSAGE(report.ok(), path, ": ", report.errors.empty() ? "" : report.errors[0]);
    }
}

TEST_CASE("bof3_ui_screens: validator rejects malformed RML, bad href, and raw tokens") {
    const std::vector<Str> empty_assets;
    const UIValidationReport bad_xml =
        UIScreenValidator::validate_rml("screens/bad.rml", "<rml><body><div></span></body></rml>", empty_assets, true);
    CHECK(!bad_xml.ok());

    const UIValidationReport bad_href = UIScreenValidator::validate_rml(
        "screens/bad.rml",
        "<rml><head><link type=\"text/rcss\" href=\"../styles/missing.rcss\" /></head>"
        "<body data-model=\"bof3_ui\" nav-up=\"a\" nav-down=\"a\" nav-left=\"a\" nav-right=\"a\"></body></rml>",
        empty_assets, true);
    CHECK(!bad_href.ok());

    const UIValidationReport bad_rcss =
        UIScreenValidator::validate_rcss("styles/components.rcss", ".x { color: #ff0000; width: 10px; }", true);
    CHECK(!bad_rcss.ok());
    CHECK(bad_rcss.errors.size() >= 3u);
}

TEST_CASE("bof3_ui_screens: unbounded rosters and dirty-only ViewModel syncing") {
    Bof3UIViewModel vm;
    std::vector<PartyMemberView> party;
    party.reserve(12u);
    for (u32 i = 0u; i < 12u; ++i) {
        party.push_back(
            PartyMemberView{.name = "Member", .portrait_tag = "P", .level = i + 1u, .hp = 500, .max_hp = 1000});
    }
    std::vector<EnemyView> enemies;
    enemies.reserve(10u);
    for (u32 i = 0u; i < 10u; ++i) {
        enemies.push_back(EnemyView{.name = "Foe", .hp = 300, .max_hp = 600, .affixes = {"Armored", "Swift"}});
    }
    std::vector<DragonGeneSlotView> genes;
    genes.reserve(8u);
    for (u32 i = 0u; i < 8u; ++i) {
        genes.push_back(DragonGeneSlotView{.name = "Gene", .ap_cost = static_cast<i64>(i + 1u), .equipped = i < 2u});
    }
    vm.set_party(std::move(party));
    vm.set_enemies(std::move(enemies));
    vm.set_boss(
        BossPhaseBarView{.active = true, .name = "Archon", .phase = 2u, .phase_total = 4u, .hp = 2500, .max_hp = 5000});
    vm.set_dragon_genes(std::move(genes));
    vm.set_save_slots({SaveSlotDiffView{.index = 1u, .label = "Slot A", .area_name = "Plains", .mod_diff_count = 3u}});
    vm.set_mods({ModEntryView{.name = "Textures", .version = "1.0.0", .enabled = true}});
    CHECK(vm.party_count() == 12u);
    CHECK(vm.enemy_count() == 10u);
    CHECK(vm.dragon_gene_count() == 8u);

    client::RmlUiBackend backend;
    const usize first_sync = vm.sync_dirty_to(backend);
    CHECK(first_sync > 0u);
    CHECK(!vm.is_dirty());
    CHECK(vm.sync_dirty_to(backend) == 0u);

    vm.set_theme(Bof3UITheme::Classic);
    CHECK(vm.sync_dirty_to(backend) == 2u);
    CHECK(vm.sync_dirty_to(backend) == 0u);
}

TEST_CASE("bof3_ui_screens: live theme switching and RmlUi/NativeOverlay hot-swap") {
    const UIAssetBundle bundle = load_ui_bundle();
    const auto find_screen_text = [&bundle](StrView filename) -> Str {
        for (const auto& [path, text] : bundle.screens) {
            if (path.ends_with(filename)) return text;
        }
        return {};
    };

    Bof3UISystem ui;
    ui.register_screen(
        UIScreenSource{.screen = Bof3UIScreen::BattleHud, .rml_markup = find_screen_text("battle_hud.rml")});
    ui.register_screen(UIScreenSource{.screen = Bof3UIScreen::SettingsAndMods,
                                      .rml_markup = find_screen_text("settings_and_mods.rml")});
    REQUIRE(ui.set_active_screen(Bof3UIScreen::BattleHud));

    client::RmlUiBackend rml;
    client::NativeOverlayBackend overlay;
    core::VirtualArena arena;
    client::ArenaUIDrawList draw_list(arena, 256u);

    ui.attach_backend(&rml);
    CHECK(ui.push_notification(client::NotificationRequest{
              .severity = client::NotificationSeverity::Achievement,
              .title = "Phase Clear",
              .ttl_sec = 5.0f,
          }) != 0u);
    (void)ui.sync_and_update(1.0f / 60.0f);
    draw_list.reset();
    CHECK(ui.render(client::UIRenderTarget{.draw_list = &draw_list}) >= 2u);

    ui.set_theme(Bof3UITheme::Classic);
    CHECK(ui.theme() == Bof3UITheme::Classic);
    CHECK(bof3_theme_label(ui.theme()) == "bof3.classic");

    // Hot-swap live to NativeOverlayBackend and verify notifications/theme remain coherent.
    ui.attach_backend(&overlay);
    CHECK(ui.active_screen() == Bof3UIScreen::BattleHud);
    CHECK(overlay.mounted_count() == 1u);
    CHECK(ui.set_active_screen(Bof3UIScreen::SettingsAndMods));
    draw_list.reset();
    CHECK(ui.render(client::UIRenderTarget{.draw_list = &draw_list}) >= 1u);

    CHECK(ui.handle_input(client::UIInputEvent::gamepad_button(1u, true)));
    CHECK(ui.notifications().empty());
}

} // namespace
