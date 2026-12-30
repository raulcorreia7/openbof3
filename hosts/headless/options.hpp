#pragma once

#include <engine/core/format_adapters.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include <memory>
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
    Str pack_dir;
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

struct MountedPack {
    std::shared_ptr<const io::Mount> mount;
    Str pack_id;
    Str pack_kind;
};

[[nodiscard]] Opt<int> ParseHostOptions(int argc, char** argv, HostOptions& opts);
[[nodiscard]] Opt<MountedPack> MountPackDirs(StrView pack_dir);
[[nodiscard]] bool LoadModScripts(const io::Mount& mount, const Str& pack_id, usize max_script_bytes,
                                  sim::ModScriptSet& mod_scripts);
[[nodiscard]] bool VerifyStandardFormats(core::FormatRegistry& registry);

} // namespace headless
