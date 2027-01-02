#pragma once

#include <engine/core/format_adapters.hpp>
#include <engine/core/strings.hpp>
#include <engine/modding/pack_planner.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include <vector>

namespace headless {

using core::FormatRegistry;
using core::Opt;
using core::Str;
using core::StrView;
using core::u32;
using core::usize;

inline constexpr u32 kDefaultHeadlessTicks = 120;

struct HostOptions : sim::GameplayCliOptions {
    Str executable_name = "headless";
    std::vector<Str> pack_paths;
    Str disc_source;
    Str save_dir;
    Str game_lib;
    Str oracle_trace;
    Str input_script;
    Str record_input;
    Str mcr_file;
    Str load_save;
    Str load_snapshot;
    Str save_snapshot;
    Str digest_log;
    Str compare_golden;
    Str crash_dir;
    Str replay_crash_dir;
    core::u64 seed = 0xC0FFEE42ULL;
    u32 ticks = kDefaultHeadlessTicks;
    bool ticks_explicit = false;
    bool verify_zero_alloc = false;
    bool verify_formats = false;
    bool physics = false;
    sim::EffectiveLaunchPolicy launch_policy{};
};

[[nodiscard]] Opt<int> ParseHostOptions(int argc, char** argv, HostOptions& opts);
[[nodiscard]] bool LoadHostScripts(const modding::StagedMountStack& staged, sim::LuauHost& luau);
[[nodiscard]] bool VerifyStandardFormats(core::FormatRegistry& registry);

} // namespace headless
