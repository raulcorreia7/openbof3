#include <engine/client/updater/mod_store_service.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/zip/writer.hpp>
#include <engine/platform/process.hpp>

#include "config.hpp"

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <span>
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

    auto args = launcher::BuildClientArgs(cfg, "/bin/client");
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
    cfg.ui_backend = "overlay";
    args = launcher::BuildClientArgs(cfg, "/bin/client");
    CHECK(has_pair("--ui-backend", "overlay"));
    args = launcher::BuildClientArgs({}, "/bin/client");
    CHECK_FALSE(has("--ui-backend"));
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

TEST_CASE("launcher: [mod_store] TOML round-trip, CLI mod flags, and end-to-end store workflow") {
    const auto tmp_root = std::filesystem::temp_directory_path() / "engine_launcher_mod_store_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp_root, ec);
    const auto store_dir = tmp_root / "store";
    const auto mods_dir = tmp_root / "mods";
    std::filesystem::create_directories(store_dir, ec);

    // 1. [mod_store] TOML config round-trip.
    {
        const auto cfg_path = tmp_root / "launcher.toml";
        launcher::LauncherConfig cfg{};
        cfg.mods_dir = mods_dir.string();
        cfg.mod_catalogs = {"https://mods.example.org/catalog.toml", (store_dir / "catalog.toml").string()};
        REQUIRE(launcher::SaveLauncherConfig(cfg_path.string(), cfg).has_value());
        const auto loaded = launcher::LoadLauncherConfig(cfg_path.string());
        REQUIRE(loaded.has_value());
        CHECK((loaded->mods_dir == cfg.mods_dir && loaded->mod_catalogs == cfg.mod_catalogs));
    }

    // 2. Build real on-disk .zip and .pk4 packs plus a schema-1 local catalog.toml.
    auto write_pack = [](const std::filesystem::path& out_path, core::StrView manifest_name,
                         core::StrView manifest_body) -> std::pair<core::Str, core::usize> {
        const std::array<io::ZipWriteEntry, 1u> entries{{
            {.path = manifest_name,
             .data = std::as_bytes(std::span{manifest_body.data(), manifest_body.size()}),
             .compression = io::ZipCompression::Stored},
        }};
        const auto zipped = io::WriteZipBytes(entries);
        REQUIRE(zipped.has_value());
        std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
        REQUIRE(out.is_open());
        out.write(reinterpret_cast<const core::c8*>(zipped->data()), static_cast<std::streamsize>(zipped->size()));
        REQUIRE(out.good());
        return {core::Sha256Hex(std::span{zipped->data(), zipped->size()}), zipped->size()};
    };

    const auto [sha_a1, sz_a1] = write_pack(store_dir / "pack-a.pk4", "mod.toml",
                                            "schema = 1\nid = \"pack-a\"\nname = \"Pack A\"\nversion = \"1.0.0\"\n");
    const auto [sha_a2, sz_a2] = write_pack(store_dir / "pack-a-v2.pk4", "mod.toml",
                                            "schema = 1\nid = \"pack-a\"\nname = \"Pack A\"\nversion = \"2.0.0\"\n");
    const auto [sha_b1, sz_b1] = write_pack(store_dir / "pack-b.zip", "pack.toml",
                                            "[pack]\nid = \"pack-b\"\ntitle = \"Pack B\"\nversion = \"1.0.0\"\n");

    const auto write_catalog = [&](core::StrView a_url, core::StrView a_ver, core::StrView a_sha, core::usize a_sz) {
        std::ofstream cat(store_dir / "catalog.toml", std::ios::binary | std::ios::trunc);
        REQUIRE(cat.is_open());
        cat << std::format("schema = 1\nversion = 1\n\n"
                           "[[packs]]\nid = \"pack-a\"\nname = \"Pack A\"\nversion = \"{}\"\ncategory = \"core\"\n"
                           "url = \"{}\"\nsha256 = \"{}\"\nbytes = {}\n\n"
                           "[[packs]]\nid = \"pack-b\"\nname = \"Pack B\"\nversion = \"1.0.0\"\ncategory = \"ui\"\n"
                           "url = \"pack-b.zip\"\nsha256 = \"{}\"\nbytes = {}\ndependencies = [\"pack-a\"]\n",
                           a_ver, a_url, a_sha, a_sz, sha_b1, sz_b1);
        REQUIRE(cat.good());
    };
    write_catalog("pack-a.pk4", "1.0.0", sha_a1, sz_a1);

    auto run_cli = [&](std::vector<std::string> raw_args) -> launcher::LauncherModCommandResult {
        launcher::LauncherConfig cfg{};
        launcher::LauncherCliMeta meta{};
        std::vector<char*> argv{};
        argv.reserve(raw_args.size());
        for (auto& s : raw_args) argv.push_back(s.data());
        const auto parsed = launcher::ParseLauncherCli(static_cast<int>(argv.size()), argv.data(), cfg, meta);
        const core::Str parse_err = parsed ? core::Str{} : parsed.error();
        REQUIRE_MESSAGE(parsed.has_value(), parse_err);
        REQUIRE(meta.HasModStoreCommand());
        return launcher::RunLauncherModStoreCommand(cfg, meta);
    };

    const std::string cat_arg = (store_dir / "catalog.toml").string();
    const std::string mods_arg = mods_dir.string();

    // 3. --mod-store-list + --category filter.
    const auto list_all = run_cli({"launcher", "--mods-dir", mods_arg, "--mod-store-list", "--catalog", cat_arg});
    REQUIRE_MESSAGE(list_all.ok, list_all.stderr_text);
    CHECK((list_all.stdout_text.find("[Available] pack-a") != core::Str::npos &&
           list_all.stdout_text.find("[Available] pack-b") != core::Str::npos));

    const auto list_ui =
        run_cli({"launcher", "--mods-dir", mods_arg, "--mod-store-list", "--mod-catalog", cat_arg, "--category", "ui"});
    REQUIRE_MESSAGE(list_ui.ok, list_ui.stderr_text);
    CHECK((list_ui.stdout_text.find("pack-b") != core::Str::npos &&
           list_ui.stdout_text.find("pack-a") == core::Str::npos));

    // 4. --mod-install pack-b auto-installs dependency pack-a and persists mod_state.toml.
    const auto inst = run_cli({"launcher", "--mods-dir", mods_arg, "--catalog", cat_arg, "--mod-install", "pack-b"});
    REQUIRE_MESSAGE(inst.ok, inst.stderr_text);
    CHECK((inst.stdout_text.find("Installed pack-a") != core::Str::npos &&
           inst.stdout_text.find("Installed pack-b") != core::Str::npos));
    CHECK(std::filesystem::exists(mods_dir / "mod_state.toml"));

    // 5. --mod-disable pack-a excludes it from BuildClientArgs while keeping pack-b mounted.
    const auto dis = run_cli({"launcher", "--mods-dir", mods_arg, "--mod-disable", "pack-a"});
    REQUIRE_MESSAGE(dis.ok, dis.stderr_text);
    {
        launcher::LauncherConfig launch_cfg{};
        launch_cfg.mods_dir = mods_arg;
        const auto client_args = launcher::BuildClientArgs(launch_cfg, "/bin/client");
        const bool has_b =
            std::ranges::any_of(client_args, [](const core::Str& a) { return a.find("pack-b") != core::Str::npos; });
        const bool has_a =
            std::ranges::any_of(client_args, [](const core::Str& a) { return a.find("pack-a") != core::Str::npos; });
        CHECK((has_b && !has_a));
    }

    // 6. --mod-enable pack-a re-enables it.
    const auto en = run_cli({"launcher", "--mods-dir", mods_arg, "--mod-enable", "pack-a"});
    REQUIRE_MESSAGE(en.ok, en.stderr_text);

    // 7. Catalog bump to v2.0.0 -> --mod-store-list shows [Update] -> --mod-update upgrades pack-a.
    write_catalog("pack-a-v2.pk4", "2.0.0", sha_a2, sz_a2);
    const auto list_upd = run_cli({"launcher", "--mods-dir", mods_arg, "--mod-store-list", "--catalog", cat_arg});
    REQUIRE_MESSAGE(list_upd.ok, list_upd.stderr_text);
    CHECK(list_upd.stdout_text.find("[Update] pack-a") != core::Str::npos);

    const auto upd = run_cli({"launcher", "--mods-dir", mods_arg, "--mod-update", "--catalog", cat_arg});
    REQUIRE_MESSAGE(upd.ok, upd.stderr_text);
    CHECK(upd.stdout_text.find("Updated pack-a") != core::Str::npos);

    // 8. --mod-uninstall pack-b removes archive and state cleanly.
    const auto uninst = run_cli({"launcher", "--mods-dir", mods_arg, "--mod-uninstall", "pack-b"});
    REQUIRE_MESSAGE(uninst.ok, uninst.stderr_text);
    CHECK_FALSE(std::filesystem::exists(mods_dir / "mod-pack-b.zip"));

    std::filesystem::remove_all(tmp_root, ec);
}

} // namespace
