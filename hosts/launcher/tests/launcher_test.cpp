#include "config.hpp"

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

TEST_CASE("launcher: TOML config round-trip preserves all gamer-first fields") {
    const auto tmp = std::filesystem::temp_directory_path() / "engine_launcher_cfg_test.toml";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);

    launcher::LauncherConfig cfg{};
    cfg.disc = "/media/game.cue";
    cfg.save_dir = "/saves";
    cfg.renderer = "vulkan";
    cfg.preset = "crt";
    cfg.difficulty = "challenge";
    cfg.vsync = "on";
    cfg.ui_backend = "rml";
    cfg.dragon_tier = 12;
    cfg.fps = 120u;
    cfg.scale = 3u;
    cfg.widescreen = true;
    cfg.fullscreen = true;
    cfg.mute = true;
    cfg.packs = {"base.zip"};
    cfg.mods = {"mod_a.zip", "mod_b.zip"};
    cfg.providers = {"disc_provider.so=/media/game.cue"};

    const auto saved = launcher::SaveLauncherConfig(tmp.string(), cfg);
    REQUIRE(saved.has_value());

    const auto loaded = launcher::LoadLauncherConfig(tmp.string());
    std::filesystem::remove(tmp, ec);
    REQUIRE(loaded.has_value());
    CHECK(loaded->disc == cfg.disc);
    CHECK(loaded->save_dir == cfg.save_dir);
    CHECK(loaded->renderer == cfg.renderer);
    CHECK(loaded->preset == cfg.preset);
    CHECK(loaded->difficulty == cfg.difficulty);
    CHECK(loaded->vsync == cfg.vsync);
    CHECK(loaded->ui_backend == cfg.ui_backend);
    CHECK(loaded->dragon_tier == 12);
    CHECK(loaded->fps == 120u);
    CHECK(loaded->scale == 3u);
    CHECK(loaded->widescreen);
    CHECK(loaded->fullscreen);
    CHECK(loaded->mute);
    CHECK(loaded->packs == cfg.packs);
    CHECK(loaded->mods == cfg.mods);
    CHECK(loaded->providers == cfg.providers);
}

TEST_CASE("launcher: CLI flags override config and BuildClientArgs emits clean argv") {
    launcher::LauncherConfig cfg{};
    cfg.difficulty = "balanced";
    cfg.dragon_tier = 2;
    launcher::LauncherCliMeta meta{};

    std::vector<std::string> raw_args = {
        "launcher",    "--difficulty",  "overdrive", "--dragon-tier=15", "--widescreen",
        "--fullscreen", "--ui-backend", "rml",       "--print-command",
    };
    std::vector<char*> argv{};
    for (auto& s : raw_args) argv.push_back(s.data());

    const auto parsed = launcher::ParseLauncherCli(static_cast<int>(argv.size()), argv.data(), cfg, meta);
    REQUIRE(parsed.has_value());
    CHECK(meta.print_command);
    CHECK(cfg.difficulty == "overdrive");
    CHECK(cfg.dragon_tier == 15);
    CHECK(cfg.widescreen);
    CHECK(cfg.fullscreen);
    CHECK(cfg.ui_backend == "rml");

    const auto args = launcher::BuildClientArgs(cfg, "/bin/client");
    REQUIRE(!args.empty());
    CHECK(args.front() == "/bin/client");
    const auto has = [&](core::StrView tok) {
        for (const auto& a : args) {
            if (a == tok) return true;
        }
        return false;
    };
    CHECK(has("--difficulty"));
    CHECK(has("overdrive"));
    CHECK(has("--dragon-tier"));
    CHECK(has("15"));
    CHECK(has("--widescreen"));
    CHECK(has("--fullscreen"));
    CHECK(has("--ui-backend"));
    CHECK(has("rml"));
}

TEST_CASE("launcher: ValidateDiscSource accepts directories and disc image extensions") {
    const auto tmp_dir = std::filesystem::temp_directory_path() / "engine_launcher_disc_dir";
    const auto tmp_cue = std::filesystem::temp_directory_path() / "engine_launcher_disc_test.cue";
    const auto tmp_txt = std::filesystem::temp_directory_path() / "engine_launcher_disc_test.txt";
    std::error_code ec;
    std::filesystem::create_directories(tmp_dir, ec);
    {
        std::ofstream(tmp_cue) << "FILE";
        std::ofstream(tmp_txt) << "TXT";
    }
    CHECK(launcher::ValidateDiscSource(tmp_dir.string()));
    CHECK(launcher::ValidateDiscSource(tmp_cue.string()));
    CHECK_FALSE(launcher::ValidateDiscSource(tmp_txt.string()));
    CHECK_FALSE(launcher::ValidateDiscSource("/nonexistent/path/disc.cue"));
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::remove(tmp_cue, ec);
    std::filesystem::remove(tmp_txt, ec);
}

} // namespace
