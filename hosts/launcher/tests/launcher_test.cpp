#include <engine/platform/process.hpp>

#include "config.hpp"

#include <algorithm>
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
    cfg.ui_backend = "document";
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
        "launcher", "--difficulty", "overdrive", "--dragon-tier=15", "--widescreen", "--fullscreen", "--scale",
        "3",        "--ui-backend", "document",  "--print-command",
    };
    std::vector<char*> argv{};
    argv.reserve(raw_args.size());
    for (auto& s : raw_args) argv.push_back(s.data());

    const auto parsed = launcher::ParseLauncherCli(static_cast<int>(argv.size()), argv.data(), cfg, meta);
    REQUIRE(parsed.has_value());
    CHECK(meta.print_command);
    CHECK(cfg.difficulty == "overdrive");
    CHECK(cfg.dragon_tier == 15);
    CHECK(cfg.widescreen);
    CHECK(cfg.fullscreen);
    CHECK(cfg.scale == 3u);
    CHECK(cfg.ui_backend == "document");

    const auto args = launcher::BuildClientArgs(cfg, "/bin/client");
    REQUIRE(!args.empty());
    CHECK(args.front() == "/bin/client");
    const auto has = [&](core::StrView tok) {
        return std::ranges::any_of(args, [&](const auto& a) { return a == tok; });
    };
    const auto has_pair = [&](core::StrView key, core::StrView val) {
        for (core::usize i = 0u; i + 1u < args.size(); ++i) {
            if (args[i] == key && args[i + 1u] == val) return true;
        }
        return false;
    };
    CHECK(has_pair("--difficulty", "overdrive"));
    CHECK(has_pair("--dragon-tier", "15"));
    CHECK(has_pair("--widescreen", "on"));
    CHECK(has_pair("--internal-res", "3"));
    CHECK(has_pair("--scale", "integer"));
    CHECK(has("--fullscreen"));
    CHECK(has_pair("--ui-backend", "document"));
}

TEST_CASE("launcher: Win32 CreateProcessW argument quoting escapes spaces, quotes, and backslashes") {
    CHECK(platform::os::QuoteWindowsArg("plain") == "plain");
    CHECK(platform::os::QuoteWindowsArg("") == "\"\"");
    CHECK(platform::os::QuoteWindowsArg("C:\\Program Files\\EngineClient\\client.exe") ==
          "\"C:\\Program Files\\EngineClient\\client.exe\"");
    CHECK(platform::os::QuoteWindowsArg("C:\\my dir\\") == "\"C:\\my dir\\\\\"");
    CHECK(platform::os::QuoteWindowsArg("say \"hi\"") == "\"say \\\"hi\\\"\"");
    CHECK(platform::os::QuoteWindowsArg("a\\\"b") == "\"a\\\\\\\"b\"");
    CHECK(platform::os::QuoteWindowsArg("tab\there") == "\"tab\there\"");

    const std::vector<core::Str> cmd = {
        R"(C:\My Games\engine_client.exe)", "--disc", R"(D:\Game Discs\Alpha\)", "--widescreen", "on",
    };
    CHECK(platform::os::BuildWindowsCommandLine(cmd) ==
          R"("C:\My Games\engine_client.exe" --disc "D:\Game Discs\Alpha\\" --widescreen on)");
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

TEST_CASE("launcher: [updates] TOML round-trip and ResolveLauncherUpdateDecision matrix") {
    const auto tmp = std::filesystem::temp_directory_path() / "engine_launcher_updates_cfg_test.toml";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);

    launcher::LauncherConfig cfg{};
    cfg.update_channel = "beta";
    cfg.skip_version = "2.4.0";
    cfg.check_updates_automatically = false;
    cfg.offline_mode = true;

    const auto saved = launcher::SaveLauncherConfig(tmp.string(), cfg);
    REQUIRE(saved.has_value());

    {
        std::ifstream in(tmp, std::ios::binary);
        REQUIRE(in.is_open());
        const core::Str raw((std::istreambuf_iterator<core::c8>(in)), std::istreambuf_iterator<core::c8>());
        CHECK(raw.find("[updates]") != core::Str::npos);
    }

    const auto loaded = launcher::LoadLauncherConfig(tmp.string());
    std::filesystem::remove(tmp, ec);
    REQUIRE(loaded.has_value());
    CHECK(loaded->update_channel == "beta");
    CHECK(loaded->skip_version == "2.4.0");
    CHECK_FALSE(loaded->check_updates_automatically);
    CHECK(loaded->offline_mode);

    launcher::LauncherConfig decision_cfg{};
    CHECK(launcher::ResolveLauncherUpdateDecision(decision_cfg, false, "2.5.0") ==
          launcher::LauncherUpdateDecision::CheckOnline);
    CHECK(launcher::ResolveLauncherUpdateDecision(decision_cfg, true, "2.5.0") ==
          launcher::LauncherUpdateDecision::ApplyPendingOnLaunch);

    decision_cfg.skip_version = "2.5.0";
    CHECK(launcher::ResolveLauncherUpdateDecision(decision_cfg, false, "2.5.0") ==
          launcher::LauncherUpdateDecision::SkipVersionMatched);
    CHECK(launcher::ResolveLauncherUpdateDecision(decision_cfg, false, "2.6.0") ==
          launcher::LauncherUpdateDecision::CheckOnline);
    CHECK(launcher::ResolveLauncherUpdateDecision(decision_cfg, true, "2.5.0") ==
          launcher::LauncherUpdateDecision::ApplyPendingOnLaunch);

    decision_cfg.skip_version.clear();
    decision_cfg.check_updates_automatically = false;
    CHECK(launcher::ResolveLauncherUpdateDecision(decision_cfg, false, "2.5.0") ==
          launcher::LauncherUpdateDecision::LaunchDirectly);

    decision_cfg.check_updates_automatically = true;
    decision_cfg.offline_mode = true;
    CHECK(launcher::ResolveLauncherUpdateDecision(decision_cfg, true, "2.5.0") ==
          launcher::LauncherUpdateDecision::LaunchDirectly);

    decision_cfg.offline_mode = false;
    decision_cfg.vanilla = true;
    CHECK(launcher::ResolveLauncherUpdateDecision(decision_cfg, true, "2.5.0") ==
          launcher::LauncherUpdateDecision::LaunchDirectly);
}

} // namespace
