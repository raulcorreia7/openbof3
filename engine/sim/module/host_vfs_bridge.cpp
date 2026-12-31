#include <engine/sim/module/host_vfs_bridge.hpp>

#include <array>
#include <charconv>
#include <span>
#include <string>

namespace sim {

namespace {

using core::byte;
using core::cstr;
using core::i32;
using core::Str;
using core::StrView;
using core::u64;
using core::u8;
using core::usize;

bool AsyncVfsStatFile(void* ctx, cstr path, u64* out_size, bool* out_dir, bool* out_exists) {
    const auto* vfs = static_cast<const io::AsyncVFS*>(ctx);
    if (!vfs || !path) return false;
    return VfsStatSnapshot(vfs->Snapshot(), path, out_size, out_dir, out_exists);
}

bool AsyncVfsReadFile(void* ctx, cstr path, u8* out, usize capacity, usize* out_size) {
    const auto* vfs = static_cast<const io::AsyncVFS*>(ctx);
    if (!vfs || !path || !out_size) return false;
    return VfsReadSnapshot(vfs->Snapshot(), path, out, capacity, out_size);
}

bool AsyncVfsReadRange(void* ctx, cstr path, u64 offset, u8* out, usize capacity, usize* out_size) {
    const auto* vfs = static_cast<const io::AsyncVFS*>(ctx);
    if (!vfs || !path || !out_size) return false;
    return VfsReadRangeSnapshot(vfs->Snapshot(), path, offset, out, capacity, out_size);
}

bool AsyncVfsPrefetchFile(void* ctx, cstr path) {
    auto* vfs = static_cast<io::AsyncVFS*>(ctx);
    if (!vfs || !path) return false;
    vfs->ReadAsync(path, [](io::AsyncVFS::ReadResult) {});
    return true;
}

struct IntRangeRule {
    StrView flag;
    i32 min_val;
    i32 max_val;
    i32 GameplayCliOptions::* member;
    cstr error_msg;
};

constexpr std::array<IntRangeRule, 5> kIntRangeRules = {{
    {"--dragon-tier", 0, 20, &GameplayCliOptions::dragon_tier, "expected --dragon-tier in [0, 20]"},
    {"--party-limit", 0, 32, &GameplayCliOptions::party_limit, "expected --party-limit in [0, 32]"},
    {"--encounter-rate", 0, 400, &GameplayCliOptions::encounter_rate, "expected --encounter-rate in [0, 400]"},
    {"--exp-mult", 25, 1000, &GameplayCliOptions::exp_mult, "expected --exp-mult in [25, 1000]"},
    {"--currency-mult", 25, 1000, &GameplayCliOptions::currency_mult, "expected --currency-mult in [25, 1000]"},
}};

bool ParseExactIntRange(StrView value, i32 min_val, i32 max_val, i32& out) noexcept {
    if (value.empty()) return false;
    i32 parsed = 0;
    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (ec != std::errc{} || ptr != value.data() + value.size() || parsed < min_val || parsed > max_val) {
        return false;
    }
    out = parsed;
    return true;
}

} // namespace

bool VfsStatSnapshot(const io::Vfs& vfs, cstr path, u64* out_size, bool* out_dir, bool* out_exists) {
    if (!path) return false;
    const auto st = vfs.Stat(path);
    if (!st) {
        if (out_exists) *out_exists = false;
        return true;
    }
    if (out_size) *out_size = st->size;
    if (out_dir) *out_dir = st->directory;
    if (out_exists) *out_exists = true;
    return true;
}

bool VfsReadSnapshot(const io::Vfs& vfs, cstr path, u8* out, usize capacity, usize* out_size) {
    if (!path || !out_size) return false;
    const auto st = vfs.Stat(path);
    if (!st || st->directory) return false;
    *out_size = static_cast<usize>(st->size);
    if (st->size > capacity || (st->size > 0u && !out)) return false;
    if (st->size == 0u) return true;
    const auto read = vfs.ReadRange(path, 0u, std::span<byte>{reinterpret_cast<byte*>(out), *out_size});
    if (!read) return false;
    *out_size = *read;
    return true;
}

bool VfsReadRangeSnapshot(const io::Vfs& vfs, cstr path, u64 offset, u8* out, usize capacity, usize* out_size) {
    if (!path || !out_size) return false;
    *out_size = 0u;
    if (capacity == 0u) return true;
    if (!out) return false;
    const auto read = vfs.ReadRange(path, offset, std::span<byte>{reinterpret_cast<byte*>(out), capacity});
    if (!read) return false;
    *out_size = *read;
    return true;
}

void BindBridgeVfs(HostBridge& bridge, io::AsyncVFS& vfs) noexcept {
    bridge.vfs_provider.context = &vfs;
    bridge.vfs_provider.stat_file = AsyncVfsStatFile;
    bridge.vfs_provider.read_file = AsyncVfsReadFile;
    bridge.vfs_provider.prefetch_file = AsyncVfsPrefetchFile;
    bridge.vfs_provider.read_range = AsyncVfsReadRange;
}

CliOptionParseResult TryParseGameplayCliOption(StrView flag, StrView value, GameplayCliOptions& opts, Str& error_out,
                                               StrView classic_precision) {
    if (flag == "--difficulty") {
        if (value.empty()) {
            error_out = "missing value for --difficulty";
            return CliOptionParseResult::Error;
        }
        if (value != "off" && value != "classic" && value != "balanced" && value != "dynamic" && value != "challenge" &&
            value != "overdrive") {
            error_out = "expected --difficulty off, classic, balanced, dynamic, challenge or overdrive";
            return CliOptionParseResult::Error;
        }
        opts.difficulty = Str(value);
        return CliOptionParseResult::Matched;
    }
    if (flag == "--precision") {
        if (value.empty()) {
            error_out = "missing value for --precision";
            return CliOptionParseResult::Error;
        }
        if (value != classic_precision && value != "modern") {
            error_out = "expected --precision " + Str(classic_precision) + " or modern";
            return CliOptionParseResult::Error;
        }
        opts.precision = Str(value);
        return CliOptionParseResult::Matched;
    }
    if (flag == "--provider") {
        if (value.empty()) {
            error_out = "missing value for --provider";
            return CliOptionParseResult::Error;
        }
        const usize eq = value.find('=');
        if (eq == StrView::npos || eq == 0u || eq + 1u >= value.size()) {
            error_out = "expected --provider LIB=SOURCE";
            return CliOptionParseResult::Error;
        }
        opts.providers.emplace_back(value);
        return CliOptionParseResult::Matched;
    }
    for (const auto& rule : kIntRangeRules) {
        if (flag != rule.flag) continue;
        i32 parsed = -1;
        if (!ParseExactIntRange(value, rule.min_val, rule.max_val, parsed)) {
            error_out = rule.error_msg;
            return CliOptionParseResult::Error;
        }
        opts.*(rule.member) = parsed;
        return CliOptionParseResult::Matched;
    }
    return CliOptionParseResult::NotMatched;
}

bool ResolveLaunchPolicy(const GameplayCliOptions& opts, bool dev_mode, bool editor_mode, core::u32 rewind_frames,
                         EffectiveLaunchPolicy& out_policy, Str& error_out) {
    constexpr i32 kVanillaPercentDefault = 100;
    out_policy = EffectiveLaunchPolicy{};
    error_out.clear();

    if (!opts.vanilla) return true;

    if (editor_mode) {
        error_out = "--editor is incompatible with --vanilla";
        return false;
    }
    if (dev_mode) {
        error_out = "--dev-mode is incompatible with --vanilla";
        return false;
    }
    if (opts.precision == "modern") {
        error_out = "--precision modern is incompatible with --vanilla";
        return false;
    }
    if (opts.diorama) {
        error_out = "--diorama is incompatible with --vanilla";
        return false;
    }
    if (rewind_frames > 0u) {
        error_out = "--rewind-frames is incompatible with --vanilla";
        return false;
    }
    if (opts.auto_battle) {
        error_out = "--auto-battle is incompatible with --vanilla";
        return false;
    }
    if (opts.dragon_tier > 0) {
        error_out = "--dragon-tier is incompatible with --vanilla";
        return false;
    }
    if (!opts.difficulty.empty() && opts.difficulty != "classic" && opts.difficulty != "off") {
        error_out = "--difficulty " + opts.difficulty + " is incompatible with --vanilla";
        return false;
    }
    if (opts.party_limit >= 0) {
        error_out = "--party-limit is incompatible with --vanilla";
        return false;
    }
    if (opts.encounter_rate >= 0 && opts.encounter_rate != kVanillaPercentDefault) {
        error_out = "--encounter-rate is incompatible with --vanilla";
        return false;
    }
    if (opts.exp_mult >= 0 && opts.exp_mult != kVanillaPercentDefault) {
        error_out = "--exp-mult is incompatible with --vanilla";
        return false;
    }
    if (opts.currency_mult >= 0 && opts.currency_mult != kVanillaPercentDefault) {
        error_out = "--currency-mult is incompatible with --vanilla";
        return false;
    }

    out_policy.vanilla = true;
    out_policy.allow_mods = false;
    out_policy.allow_loose_overrides = false;
    out_policy.allow_scripts = false;
    out_policy.allow_live_reload = false;
    out_policy.allow_editor = false;
    out_policy.allow_dev_mode = false;
    out_policy.allow_rewind = false;
    out_policy.allow_fast_forward = false;
    out_policy.allow_diorama = false;
    out_policy.allow_non_vanilla_overrides = false;
    return true;
}

void ApplyRuntimeCliOverrides(GameHost& host, const GameplayCliOptions& opts, StrView preset) {
    Str ignored_reply{};
    const auto exec = [&](const Str& cmd) { (void)host.ExecDevCommand(cmd, ignored_reply); };

    if (opts.vanilla) {
        exec("vanilla on");
        return;
    }

    if (opts.precision == "modern") exec("precision modern");
    if (!opts.difficulty.empty()) exec("difficulty " + opts.difficulty);
    if (opts.dragon_tier >= 0) exec("dragon_tier " + std::to_string(opts.dragon_tier));
    if (opts.party_limit >= 0) exec("party_limit " + std::to_string(opts.party_limit));
    if (opts.encounter_rate >= 0) exec("encounter_rate " + std::to_string(opts.encounter_rate));
    if (opts.exp_mult >= 0) exec("exp_mult " + std::to_string(opts.exp_mult));
    if (opts.currency_mult >= 0) exec("currency_mult " + std::to_string(opts.currency_mult));
    if (opts.auto_battle) exec("auto_battle on");
    if (opts.no_autosave) exec("autosave off");
    if (opts.diorama || preset == "diorama") exec("diorama on");
    if (opts.reduced_motion) exec("reduced_motion on");
    if (opts.flash_reduction) exec("flash_reduction on");
}

} // namespace sim
