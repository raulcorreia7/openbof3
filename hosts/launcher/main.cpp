#include <engine/core/utf8.hpp>
#include <engine/platform/process.hpp>

#include "config.hpp"

#include <filesystem>
#include <iostream>

#ifndef DEFAULT_CLIENT_BINARY
  #define DEFAULT_CLIENT_BINARY "client"
#endif
#ifndef DEFAULT_APP_NAME
  #define DEFAULT_APP_NAME "Engine"
#endif
#ifndef DEFAULT_APP_VERSION
  #define DEFAULT_APP_VERSION "0.1.0"
#endif

namespace {

void PrintHelp() {
    std::cout << DEFAULT_APP_NAME << " Launcher " << DEFAULT_APP_VERSION << "\n"
              << "Usage: launcher [options] [DISC]\n"
              << "  --config PATH            Load/save TOML launcher profile\n"
              << "  --save-config            Persist effective options to --config PATH\n"
              << "  --client PATH            Override desktop client executable path\n"
              << "  --print-command          Print resolved client command line and exit\n"
              << "  --disc PATH              Game disc image or extracted directory\n"
              << "  --save-dir PATH          Save directory\n"
              << "  --mods-dir PATH          Mods directory (stores archives and mod_state.toml)\n"
              << "  --renderer NAME          auto | vulkan | d3d12 | metal | null\n"
              << "  --preset NAME            Visual preset\n"
              << "  --difficulty NAME        classic | balanced | dynamic | challenge | overdrive\n"
              << "  --dragon-tier N          Dragon Tier (0..20)\n"
              << "  --fps N                  Target presentation Hz\n"
              << "  --vsync MODE             adaptive | on | off\n"
              << "  --scale N                Integer display scale\n"
              << "  --widescreen             Enable widescreen viewport\n"
              << "  --fullscreen             Launch fullscreen\n"
              << "  --windowed               Launch windowed\n"
              << "  --mute                   Mute audio\n"
              << "  --vanilla                Disable mods and extras\n"
              << "  --ui-backend MODE        overlay | document\n"
              << "  --pack PATH              Mount content pack (repeatable)\n"
              << "  --mod PATH               Mount mod pack (repeatable)\n"
              << "  --provider LIB=SRC       Mount C11 asset provider (repeatable)\n"
              << "  --mod-store-list         List available and installed mods from configured catalogs\n"
              << "  --mod-catalog URL        Add a mod catalog URL or local path (repeatable; alias --catalog)\n"
              << "  --category CAT           Filter --mod-store-list output by category\n"
              << "  --mod-install ID[,ID..]  Install selected mod(s) with automatic dependency resolution\n"
              << "  --mod-update [ID]        Update a specific mod or all outdated mods\n"
              << "  --mod-uninstall ID       Uninstall an installed mod archive\n"
              << "  --mod-enable ID          Enable an installed mod in mod_state.toml\n"
              << "  --mod-disable ID         Disable an installed mod in mod_state.toml\n"
              << "  --version                Show launcher version\n";
}

core::Str ResolveClientPath(core::StrView explicit_path, core::StrView argv0) {
    if (!explicit_path.empty()) return core::Str{explicit_path};
    std::error_code ec;
    const std::filesystem::path self_dir = core::PathFromUtf8(argv0).parent_path();
    const std::filesystem::path candidate = self_dir / DEFAULT_CLIENT_BINARY;
    if (!self_dir.empty() && std::filesystem::exists(candidate, ec)) {
        return core::PathToUtf8(candidate);
    }
    return core::Str{DEFAULT_CLIENT_BINARY};
}

core::Expected<void, core::Str> ResolveEffectiveConfig(int argc, char** argv, launcher::LauncherConfig& cfg,
                                                       launcher::LauncherCliMeta& meta) {
    if (auto pre = launcher::ParseLauncherCli(argc, argv, cfg, meta); !pre) return pre;
    if (meta.show_help || meta.show_version) return {};
    if (!meta.config_path.empty() && std::filesystem::exists(core::PathFromUtf8(meta.config_path))) {
        auto loaded = launcher::LoadLauncherConfig(meta.config_path);
        if (!loaded) return std::unexpected(std::move(loaded.error()));
        cfg = std::move(*loaded);
        meta = launcher::LauncherCliMeta{};
        if (auto re = launcher::ParseLauncherCli(argc, argv, cfg, meta); !re) return re;
    }
    if (meta.save_config && !meta.config_path.empty()) {
        if (auto saved = launcher::SaveLauncherConfig(meta.config_path, cfg); !saved) return saved;
    }
    return {};
}

} // namespace

int main(int argc, char** argv) {
    try {
        launcher::LauncherConfig cfg{};
        launcher::LauncherCliMeta meta{};
        if (auto ok = ResolveEffectiveConfig(argc, argv, cfg, meta); !ok) {
            std::cerr << ok.error() << '\n';
            return 2;
        }
        if (meta.show_help) {
            PrintHelp();
            return 0;
        }
        if (meta.show_version) {
            std::cout << DEFAULT_APP_NAME << " Launcher " << DEFAULT_APP_VERSION << '\n';
            return 0;
        }
        if (meta.HasModStoreCommand()) {
            const auto res = launcher::RunLauncherModStoreCommand(cfg, meta, argc > 0 ? argv[0] : "", DEFAULT_APP_NAME);
            if (!res.stdout_text.empty()) std::cout << res.stdout_text;
            if (!res.stderr_text.empty()) std::cerr << res.stderr_text;
            return res.ok ? 0 : 1;
        }
        const core::Str client_bin = ResolveClientPath(meta.client_path, argc > 0 ? argv[0] : "");
        const auto args = launcher::BuildClientArgs(cfg, client_bin);
        if (meta.print_command) {
            for (core::usize i = 0u; i < args.size(); ++i) {
                if (i > 0u) std::cout << ' ';
                std::cout << args[i];
            }
            std::cout << '\n';
            return 0;
        }
        auto rc = platform::os::SpawnAndWait(args);
        if (!rc) {
            std::cerr << rc.error() << '\n';
            return 1;
        }
        return *rc;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "Launcher failed with unknown exception\n";
        return 1;
    }
}
