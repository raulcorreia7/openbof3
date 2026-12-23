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

[[nodiscard]] Str ReadFileText(const fs::path& path) {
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

[[nodiscard]] UIAssetBundle LoadUiBundle() {
    UIAssetBundle bundle;
    const fs::path root{BOF3_UI_DIR};
    for (const auto& subdir : {"styles", "components", "screens"}) {
        const fs::path dir = root / subdir;
        REQUIRE(fs::is_directory(dir));
        for (const auto& entry : fs::directory_iterator(dir)) {
            if (!entry.is_regular_file()) continue;
            const Str rel = Str{subdir} + "/" + entry.path().filename().string();
            const Str text = ReadFileText(entry.path());
            bundle.all_rel_paths.push_back(rel);
            if (StrView{subdir} == "styles") bundle.styles.emplace_back(rel, text);
            if (StrView{subdir} == "components") bundle.components.emplace_back(rel, text);
            if (StrView{subdir} == "screens") bundle.screens.emplace_back(rel, text);
        }
    }
    return bundle;
}

TEST_CASE("bof3_ui_screens: validates all RCSS stylesheets, components, and screens") {
    const UIAssetBundle bundle = LoadUiBundle();
    CHECK(bundle.styles.size() == 4u);
    CHECK(bundle.components.size() == 8u);
    CHECK(bundle.screens.size() == 7u);

    for (const auto& [path, text] : bundle.styles) {
        const bool token_only = path.ends_with("components.rcss");
        const UIValidationReport report = UIScreenValidator::ValidateRcss(path, text, token_only);
        CHECK_MESSAGE(report.Ok(), path, ": ", report.errors.empty() ? "" : report.errors[0]);
    }
    for (const auto& [path, text] : bundle.components) {
        const UIValidationReport report = UIScreenValidator::ValidateRml(path, text, bundle.all_rel_paths, false);
        CHECK_MESSAGE(report.Ok(), path, ": ", report.errors.empty() ? "" : report.errors[0]);
    }
    for (const auto& [path, text] : bundle.screens) {
        const UIValidationReport report = UIScreenValidator::ValidateRml(path, text, bundle.all_rel_paths, true);
        CHECK_MESSAGE(report.Ok(), path, ": ", report.errors.empty() ? "" : report.errors[0]);
    }
}

TEST_CASE("bof3_ui_screens: validator rejects malformed RML, bad href, and raw tokens") {
    const std::vector<Str> empty_assets;
    const UIValidationReport bad_xml =
        UIScreenValidator::ValidateRml("screens/bad.rml", "<rml><body><div></span></body></rml>", empty_assets, true);
    CHECK(!bad_xml.Ok());

    const UIValidationReport bad_href = UIScreenValidator::ValidateRml(
        "screens/bad.rml",
        "<rml><head><link type=\"text/rcss\" href=\"../styles/missing.rcss\" /></head>"
        "<body data-model=\"bof3_ui\" nav-up=\"a\" nav-down=\"a\" nav-left=\"a\" nav-right=\"a\"></body></rml>",
        empty_assets, true);
    CHECK(!bad_href.Ok());

    const UIValidationReport bad_rcss =
        UIScreenValidator::ValidateRcss("styles/components.rcss", ".x { color: #ff0000; width: 10px; }", true);
    CHECK(!bad_rcss.Ok());
    CHECK(bad_rcss.errors.size() >= 3u);

    const UIValidationReport bad_hierarchy = UIScreenValidator::ValidateRml(
        "screens/bad.rml",
        "<rml><head></head><body data-model=\"bof3_ui\" nav-up=\"a\" nav-down=\"a\" nav-left=\"a\" nav-right=\"a\">"
        "<div class=\"ui-panel\">"
        "<button class=\"ui-cta-focal\">One</button>"
        "<button class=\"ui-cta-focal\">Two</button>"
        "</div></body></rml>",
        empty_assets, false);
    CHECK(!bad_hierarchy.Ok());

    const UIValidationReport low_contrast = UIScreenValidator::ValidateRcss(
        "styles/theme_modern.rcss", "body.theme-modern { --color-surface: #222222ff; --color-text: #333333ff; }",
        false);
    CHECK(!low_contrast.Ok());

    const UIValidationReport missing_tokens =
        UIScreenValidator::ValidateRcss("styles/tokens.rcss", ":root { --touch-min-size: 48dp; }", false);
    CHECK(!missing_tokens.Ok());
}

TEST_CASE("bof3_ui_screens: WCAG AA contrast math and alpha compositing") {
    constexpr f64 kMaxContrastRatio = 21.0;
    constexpr f64 kWcagAaMinRatio = 4.5;
    constexpr f64 kContrastEps = 0.01;
    CHECK(UIScreenValidator::ComputeContrastRatio("#ffffffff", "#000000ff") ==
          doctest::Approx(kMaxContrastRatio).epsilon(kContrastEps));
    CHECK(UIScreenValidator::ComputeContrastRatio("#777777ff", "#777777ff") ==
          doctest::Approx(1.0).epsilon(kContrastEps));
    CHECK(UIScreenValidator::ComputeContrastRatio("invalid", "#000000ff") == 0.0);
    CHECK(UIScreenValidator::ComputeContrastRatio("#0b1020ff", "#e5b84bff") >= kWcagAaMinRatio);
    CHECK(UIScreenValidator::ComputeContrastRatio("#f5f7fbff", "#111521e0", "#07090fcc") >= kWcagAaMinRatio);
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
    vm.SetParty(std::move(party));
    vm.SetEnemies(std::move(enemies));
    vm.SetBoss(
        BossPhaseBarView{.active = true, .name = "Archon", .phase = 2u, .phase_total = 4u, .hp = 2500, .max_hp = 5000});
    vm.SetDragonGenes(std::move(genes));
    vm.SetSaveSlots({SaveSlotDiffView{.index = 1u, .label = "Slot A", .area_name = "Plains", .mod_diff_count = 3u}});
    vm.SetMods({ModEntryView{.name = "Textures", .version = "1.0.0", .enabled = true}});
    CHECK(vm.PartyCount() == 12u);
    CHECK(vm.EnemyCount() == 10u);
    CHECK(vm.DragonGeneCount() == 8u);

    client::RmlUiBackend backend;
    const usize first_sync = vm.SyncDirtyTo(backend);
    CHECK(first_sync > 0u);
    CHECK(!vm.IsDirty());
    CHECK(vm.SyncDirtyTo(backend) == 0u);

    vm.SetTheme(Bof3UITheme::Classic);
    CHECK(vm.SyncDirtyTo(backend) == 2u);
    CHECK(vm.SyncDirtyTo(backend) == 0u);
}

TEST_CASE("bof3_ui_screens: live theme switching and RmlUi/NativeOverlay hot-swap") {
    const UIAssetBundle bundle = LoadUiBundle();
    const auto find_screen_text = [&bundle](StrView filename) -> Str {
        for (const auto& [path, text] : bundle.screens) {
            if (path.ends_with(filename)) return text;
        }
        return {};
    };

    Bof3UISystem ui;
    ui.RegisterScreen(
        UIScreenSource{.screen = Bof3UIScreen::BattleHud, .rml_markup = find_screen_text("battle_hud.rml")});
    ui.RegisterScreen(UIScreenSource{.screen = Bof3UIScreen::SettingsAndMods,
                                     .rml_markup = find_screen_text("settings_and_mods.rml")});
    REQUIRE(ui.SetActiveScreen(Bof3UIScreen::BattleHud));

    client::RmlUiBackend rml;
    client::NativeOverlayBackend overlay;
    core::VirtualArena arena;
    client::ArenaUIDrawList draw_list(arena, 256u);

    ui.AttachBackend(&rml);
    CHECK(ui.PushNotification(client::NotificationRequest{
              .severity = client::NotificationSeverity::Achievement,
              .title = "Phase Clear",
              .ttl_sec = 5.0f,
          }) != 0u);
    (void)ui.SyncAndUpdate(1.0f / 60.0f);
    draw_list.Reset();
    CHECK(ui.Render(client::UIRenderTarget{.draw_list = &draw_list}) >= 2u);

    ui.SetTheme(Bof3UITheme::Classic);
    CHECK(ui.Theme() == Bof3UITheme::Classic);
    CHECK(Bof3ThemeLabel(ui.Theme()) == "bof3.classic");

    // Hot-swap live to NativeOverlayBackend and verify notifications/theme remain coherent.
    ui.AttachBackend(&overlay);
    CHECK(ui.ActiveScreen() == Bof3UIScreen::BattleHud);
    CHECK(overlay.MountedCount() == 1u);
    CHECK(ui.SetActiveScreen(Bof3UIScreen::SettingsAndMods));
    draw_list.Reset();
    CHECK(ui.Render(client::UIRenderTarget{.draw_list = &draw_list}) >= 1u);

    CHECK(ui.HandleInput(client::UIInputEvent::GamepadButton(1u, true)));
    CHECK(ui.Notifications().empty());
}

TEST_CASE("bof3_ui_screens: settings overlay aligns to 6 top-level tabs with Accessibility first in System") {
    const UIAssetBundle bundle = LoadUiBundle();
    Str settings_rml;
    for (const auto& [path, text] : bundle.screens) {
        if (path.ends_with("settings_and_mods.rml")) settings_rml = text;
    }
    REQUIRE(!settings_rml.empty());

    const usize p_play = settings_rml.find(">Play</button>");
    const usize p_gameplay = settings_rml.find(">Gameplay</button>");
    const usize p_display = settings_rml.find(">Display</button>");
    const usize p_audio = settings_rml.find(">Audio</button>");
    const usize p_controls = settings_rml.find(">Controls</button>");
    const usize p_system = settings_rml.find(">System</button>");
    REQUIRE(p_play != Str::npos);
    CHECK(p_play < p_gameplay);
    CHECK(p_gameplay < p_display);
    CHECK(p_display < p_audio);
    CHECK(p_audio < p_controls);
    CHECK(p_controls < p_system);

    const usize sec_system = settings_rml.find("id=\"section-system\"");
    const usize acc = settings_rml.find("id=\"system-accessibility\"");
    const usize backend = settings_rml.find("id=\"settings-backend-switch\"");
    REQUIRE(sec_system != Str::npos);
    CHECK(sec_system < acc);
    CHECK(acc < backend);
}

} // namespace
