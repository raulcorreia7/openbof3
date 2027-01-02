#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <ranges>
#include <span>
#include <string>
#include <utility>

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

class PackFile final : public io::ByteSource {
public:
    PackFile(contract::HostServices services, Str path, u64 size)
        : m_services(services), m_path(std::move(path)), m_size(size) {}

    [[nodiscard]] u64 size() const noexcept override { return m_size; }

    [[nodiscard]] core::Expected<usize, io::ReadError> ReadAt(u64 offset, core::MutByteSpan out) const override {
        if (offset > m_size) return std::unexpected(io::ReadError::OutOfRange);
        const auto count = static_cast<usize>(std::min<u64>(m_size - offset, out.size()));
        if (!count) return 0u;
        usize actual = 0u;
        if ((m_services.raw->capability_flags & contract::kServiceCapPackVFS) == 0u ||
            !m_services.VFS().ReadRange(m_path.c_str(), offset, reinterpret_cast<u8*>(out.data()), count, &actual) ||
            actual != count) {
            return std::unexpected(io::ReadError::SourceFailed);
        }
        return actual;
    }

private:
    contract::HostServices m_services;
    Str m_path;
    u64 m_size;
};

class ScriptPack final : public io::Mount {
public:
    ScriptPack(const contract::HostServiceTable* services, StrView prefix) : m_services(services), m_prefix(prefix) {}

    [[nodiscard]] core::Expected<io::EntryInfo, io::VfsError> Stat(StrView path) const override {
        if ((m_services.raw->capability_flags & contract::kServiceCapPackVFS) == 0u) {
            return std::unexpected(io::VfsError::Denied);
        }
        if (io::NormalizeDirectory(path) != path) return std::unexpected(io::VfsError::InvalidPath);
        const Str full = path.empty() ? m_prefix : m_prefix + "/" + Str{path};
        contract::FileStat info{};
        if (!m_services.VFS().StatFile(full.c_str(), &info)) return std::unexpected(io::VfsError::Io);
        if (!info.exists) return std::unexpected(io::VfsError::NotFound);
        return io::EntryInfo{.size = info.size, .directory = info.is_directory};
    }

    [[nodiscard]] core::Expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(StrView path) const override {
        const auto info = Stat(path);
        if (!info) return std::unexpected(info.error());
        if (info->directory) return std::unexpected(io::VfsError::NotFound);
        return std::make_unique<PackFile>(m_services, m_prefix + "/" + Str{path}, info->size);
    }

    [[nodiscard]] core::Expected<std::vector<io::DirEntry>, io::VfsError> List(StrView) const override {
        return std::unexpected(io::VfsError::Denied);
    }

private:
    contract::HostServices m_services;
    Str m_prefix;
};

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

std::shared_ptr<const io::Mount> OpenScriptPack(const contract::HostServiceTable* services, StrView prefix) {
    constexpr StrView kPackRoot = "mods/";
    if (!contract::SupportsVfsReadRange(services) ||
        (services->capability_flags & contract::kServiceCapPackVFS) == 0u || !prefix.starts_with(kPackRoot) ||
        prefix.substr(kPackRoot.size()).contains('/') || prefix == "mods/.pack_order" ||
        io::NormalizePath(prefix) != prefix) {
        return {};
    }
    auto pack = std::make_shared<ScriptPack>(services, prefix);
    const auto info = pack->Stat("");
    if (!info || !info->directory) return {};
    return pack;
}

core::Expected<core::i18n::StringTable, Str> ReadPackTranslations(const contract::HostServiceTable* services,
                                                                  core::Span<const Str> entries, StrView locale) {
    core::i18n::StringTable strings;
    if (locale.empty() || entries.empty()) return strings;
    const auto tag = core::i18n::LocaleId::Parse(locale);
    if (!tag) return std::unexpected(Str{"Invalid translation locale"});
    std::vector<Str> paths;
    for (const auto& parent : tag->ParentChain() | std::views::reverse) {
        const Str prefix = "assets/localizations/" + parent.LowerTag();
        paths.push_back(prefix + ".toml");
        paths.push_back(prefix + "/game_data.toml");
    }
    paths.emplace_back("assets/localizations/dialogue.toml");
    paths.emplace_back("assets/localization.toml");
    usize remaining = core::i18n::kMaxTotalTableBytes;
    for (const auto& entry : entries) {
        const auto pack = OpenScriptPack(services, entry);
        if (!pack) return std::unexpected("Cannot open translation pack " + entry);
        for (const auto& path : paths) {
            const auto text = io::ReadText(*pack, path, std::min(remaining, core::i18n::kMaxCatalogBytes));
            if (!text) {
                if (text.error() == io::VfsError::NotFound) continue;
                return std::unexpected(std::format("Cannot read {}/{}", entry, path));
            }
            if (const auto ok = strings.MergeToml(*text, remaining, true); !ok) {
                return std::unexpected(std::format("{}/{}: {}", entry, path, ok.error()));
            }
        }
    }
    return strings;
}

core::Expected<std::vector<Str>, Str> ReadScriptPackOrder(const contract::HostServiceTable* services,
                                                          core::Span<const contract::StrView> requested) {
    constexpr auto kOrder = "mods/.pack_order";
    constexpr usize kMaxPacks = 1024u;
    if (!contract::SupportsVfsReadRange(services) ||
        (services->capability_flags & contract::kServiceCapPackVFS) == 0u) {
        return std::unexpected(Str{"Script packs require a pinned VFS"});
    }
    const auto files = contract::HostServices{services}.VFS();
    contract::FileStat info{};
    if (!files.StatFile(kOrder, &info) || !info.exists || info.is_directory || info.size > core::kBytesPerMiB) {
        return std::unexpected(Str{"Missing or invalid script pack order"});
    }
    Str order(static_cast<usize>(info.size), '\0');
    usize actual = 0u;
    if (!files.ReadFile(kOrder, reinterpret_cast<u8*>(order.data()), order.size(), &actual) || actual != order.size()) {
        return std::unexpected(Str{"Cannot read script pack order"});
    }
    std::vector<Str> entries;
    for (const auto line : order | std::views::split('\n')) {
        if (line.empty()) continue;
        if (entries.size() == kMaxPacks) return std::unexpected(Str{"Too many script packs"});
        entries.emplace_back(StrView{line});
    }
    const auto matches = [](const auto& path, const Str& prefix) {
        return path.utf8 && StrView{path.utf8, path.size} == prefix;
    };
    if (!requested.empty() && !std::ranges::equal(requested, entries, matches)) {
        return std::unexpected(Str{"Mismatched script pack order"});
    }
    return entries;
}

core::Expected<void, Str> ActivateScriptPacks(const contract::HostServiceTable* services, core::Span<const Str> entries,
                                              LuauHost& luau, std::unique_ptr<PrototypeDb>& baseline) {
    if (entries.empty() && !baseline) return {};
    std::vector<MountedScriptPack> packs;
    packs.reserve(entries.size());
    for (const Str& prefix : entries) {
        auto mount = OpenScriptPack(services, prefix);
        if (!mount) return std::unexpected("Cannot open the declared script pack " + prefix);
        packs.push_back({prefix + ":control", std::move(mount)});
    }

    // Always rebuild from pristine prototypes so removing a pack undoes its patches.
    const bool first = !baseline;
    if (first) {
        baseline = std::make_unique<PrototypeDb>();
        std::swap(*baseline, luau.Prototypes());
    }
    core::raii::ScopeExit rollback{[&] {
        if (first) {
            luau.Prototypes() = std::move(*baseline);
            baseline.reset();
        }
    }};
    auto activated = luau.RunMountedStagesAtomic(*baseline, packs);
    if (!activated) return std::unexpected(std::move(activated.error().message));
    rollback.Release();
    return {};
}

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
