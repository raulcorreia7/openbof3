#pragma once

#include <engine/core/format_adapters.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/luau_host.hpp>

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

struct HostOptions {
    Str pack_dir;
    Str disc_source;
    Str save_dir;
    Str game_lib;
    Str precision = "retail";
    Str difficulty;
    Str oracle_trace;
    std::vector<Str> providers;
    core::i32 dragon_tier = -1;
    core::i32 party_limit = -1;
    core::i32 encounter_rate = -1;
    core::i32 exp_mult = -1;
    core::i32 currency_mult = -1;
    core::u64 seed = 0xC0FFEE42ULL;
    u32 ticks = kDefaultHeadlessTicks;
    bool vanilla = false;
    bool auto_battle = false;
    bool no_autosave = false;
    bool verify_zero_alloc = false;
    bool verify_formats = false;
    bool physics = false;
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
