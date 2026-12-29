#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace launcher {

struct LauncherConfig {
    core::Str disc{};
    core::Str save_dir{};
    core::Str renderer{};
    core::Str preset{};
    core::Str difficulty{};
    core::Str vsync{"adaptive"};
    core::Str ui_backend{"overlay"};
    core::i32 dragon_tier = -1;
    core::i32 party_limit = -1;
    core::i32 encounter_rate = -1;
    core::i32 exp_mult = -1;
    core::i32 currency_mult = -1;
    core::u32 fps = 60u;
    core::u32 scale = 0u;
    bool widescreen = false;
    bool fullscreen = false;
    bool windowed = false;
    bool mute = false;
    bool vanilla = false;
    bool auto_battle = false;
    bool no_autosave = false;
    core::Str update_channel{"stable"};
    core::Str skip_version{};
    bool check_updates_automatically = true;
    bool offline_mode = false;
    std::vector<core::Str> packs{};
    std::vector<core::Str> mods{};
    std::vector<core::Str> providers{};
};

enum class LauncherUpdateDecision : core::u8 {
    LaunchDirectly = 0u,
    CheckOnline,
    ApplyPendingOnLaunch,
    SkipVersionMatched,
};

struct LauncherCliMeta {
    core::Str config_path{};
    core::Str client_path{};
    bool save_config = false;
    bool print_command = false;
    bool show_help = false;
    bool show_version = false;
};

[[nodiscard]] core::Expected<LauncherConfig, core::Str> LoadLauncherConfig(core::StrView path);
[[nodiscard]] core::Expected<void, core::Str> SaveLauncherConfig(core::StrView path, const LauncherConfig& cfg);
[[nodiscard]] bool ValidateDiscSource(core::StrView path) noexcept;
[[nodiscard]] std::vector<core::Str> BuildClientArgs(const LauncherConfig& cfg, core::StrView client_path);
[[nodiscard]] core::Expected<void, core::Str> ParseLauncherCli(int argc, char** argv, LauncherConfig& cfg,
                                                               LauncherCliMeta& meta);
[[nodiscard]] LauncherUpdateDecision ResolveLauncherUpdateDecision(const LauncherConfig& cfg, bool has_pending_update,
                                                                   core::StrView available_version = {}) noexcept;

} // namespace launcher
