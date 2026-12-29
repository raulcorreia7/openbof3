#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include <vector>

namespace sim {

struct GameplayCliOptions {
    core::Str precision;
    core::Str difficulty;
    std::vector<core::Str> providers;
    core::i32 dragon_tier = -1;
    core::i32 party_limit = -1;
    core::i32 encounter_rate = -1;
    core::i32 exp_mult = -1;
    core::i32 currency_mult = -1;
    bool vanilla = false;
    bool auto_battle = false;
    bool no_autosave = false;
    bool diorama = false;
    bool reduced_motion = false;
    bool flash_reduction = false;
};

enum class CliOptionParseResult : core::u8 {
    NotMatched = 0,
    Matched,
    Error,
};

[[nodiscard]] bool VfsStatSnapshot(const io::Vfs& vfs, core::cstr path, core::u64* out_size, bool* out_dir,
                                   bool* out_exists);
[[nodiscard]] bool VfsReadSnapshot(const io::Vfs& vfs, core::cstr path, core::u8* out, core::usize capacity,
                                   core::usize* out_size);
void BindBridgeVfs(HostBridge& bridge, io::AsyncVFS& vfs) noexcept;

[[nodiscard]] CliOptionParseResult TryParseGameplayCliOption(core::StrView flag, core::StrView value,
                                                             GameplayCliOptions& opts, core::Str& error_out,
                                                             core::StrView classic_precision = "classic");
void ApplyRuntimeCliOverrides(GameHost& host, const GameplayCliOptions& opts, core::StrView preset = {});

} // namespace sim
