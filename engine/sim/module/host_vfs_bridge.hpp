#pragma once

#include <engine/core/i18n/catalog.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include <memory>
#include <vector>

namespace sim {

class LuauHost;
class PrototypeDb;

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

struct EffectiveLaunchPolicy {
    bool vanilla = false;
    bool allow_mods = true;
    bool allow_loose_overrides = true;
    bool allow_scripts = true;
    bool allow_live_reload = true;
    bool allow_editor = true;
    bool allow_dev_mode = true;
    bool allow_rewind = true;
    bool allow_fast_forward = true;
    bool allow_diorama = true;
    bool allow_non_vanilla_overrides = true;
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
[[nodiscard]] bool VfsReadRangeSnapshot(const io::Vfs& vfs, core::cstr path, core::u64 offset, core::u8* out,
                                        core::usize capacity, core::usize* out_size);
void BindBridgeVfs(HostBridge& bridge, io::AsyncVFS& vfs) noexcept;

// Borrows the module's host services. Only a pinned, single-component mods/<id> prefix is accepted.
[[nodiscard]] std::shared_ptr<const io::Mount> OpenScriptPack(const contract::HostServiceTable* services,
                                                              core::StrView prefix);

// Read only explicitly mounted packs. Callers publish the table after all reload stages succeed.
[[nodiscard]] core::Expected<core::i18n::StringTable, core::Str>
ReadPackTranslations(const contract::HostServiceTable* services, core::Span<const core::Str> entries,
                     core::StrView locale);

// A reload request can confirm the host's order, never substitute a list of arbitrary VFS paths.
[[nodiscard]] core::Expected<std::vector<core::Str>, core::Str>
ReadScriptPackOrder(const contract::HostServiceTable* services, core::Span<const contract::StrView> requested);
[[nodiscard]] core::Expected<void, core::Str> ActivateScriptPacks(const contract::HostServiceTable* services,
                                                                  core::Span<const core::Str> entries, LuauHost& luau,
                                                                  std::unique_ptr<PrototypeDb>& baseline);

[[nodiscard]] CliOptionParseResult TryParseGameplayCliOption(core::StrView flag, core::StrView value,
                                                             GameplayCliOptions& opts, core::Str& error_out,
                                                             core::StrView classic_precision = "classic");
[[nodiscard]] bool ResolveLaunchPolicy(const GameplayCliOptions& opts, bool dev_mode, bool editor_mode,
                                       core::u32 rewind_frames, EffectiveLaunchPolicy& out_policy,
                                       core::Str& error_out);
void ApplyRuntimeCliOverrides(GameHost& host, const GameplayCliOptions& opts, core::StrView preset = {});

} // namespace sim
