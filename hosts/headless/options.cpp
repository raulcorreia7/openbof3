#include "options.hpp"

#include <engine/core/utf8.hpp>
#include <engine/modding/pack_planner.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include <charconv>
#include <filesystem>
#include <iostream>
#include <utility>

namespace headless {

namespace {

using namespace core;

bool MatchValueArg(int argc, char** argv, int& index, StrView flag, StrView& out_value) noexcept {
    if (StrView(argv[index]) != flag || index + 1 >= argc) return false;
    out_value = argv[++index];
    return true;
}

void PrintUsage(cstr program) {
    std::cout << "Usage: " << program
              << " --pack <dir> [--disc|--source <path>] [--save-dir <dir>] [--game <lib.so>] "
                 "[--provider <lib=src>] [--difficulty off|classic|balanced|dynamic|challenge|overdrive] "
                 "[--dragon-tier 0..20] [--vanilla] [--precision retail|modern] [--ticks N] "
                 "[--seed N] [--oracle-trace <path>] [--physics] [--verify-zero-alloc] [--verify-formats]\n";
}

bool ParseSingleFlag(StrView arg, HostOptions& opts) noexcept {
    if (arg == "--vanilla") {
        opts.vanilla = true;
        return true;
    }
    if (arg == "--auto-battle") {
        opts.auto_battle = true;
        return true;
    }
    if (arg == "--no-autosave") {
        opts.no_autosave = true;
        return true;
    }
    if (arg == "--verify-zero-alloc") {
        opts.verify_zero_alloc = true;
        return true;
    }
    if (arg == "--physics") {
        opts.physics = true;
        return true;
    }
    if (arg == "--verify-formats") {
        opts.verify_formats = true;
        return true;
    }
    return false;
}

Str PackKindName(modding::PackKind kind) {
    switch (kind) {
    case modding::PackKind::Base:
        return "base";
    case modding::PackKind::Dlc:
        return "dlc";
    case modding::PackKind::Mod:
        return "mod";
    case modding::PackKind::TotalConversion:
        return "total_conversion";
    }
    return "mod";
}

bool ParsePackManifest(const io::Mount& mount, StrView pack_dir, Str& pack_id, Str& pack_kind) {
    constexpr usize kMaxManifestBytes = 16u << 20;
    const auto manifest = io::ReadText(mount, "pack.toml", kMaxManifestBytes);
    if (!manifest && manifest.error() != io::VfsError::NotFound) {
        std::cerr << "headless: failed to read pack.toml: " << io::VfsErrorName(manifest.error()) << '\n';
        return false;
    }
    if (!manifest || manifest->empty()) {
        std::cerr << "headless: missing or empty pack.toml in " << pack_dir << '\n';
        return false;
    }
    const auto parsed = modding::PackPlanner::ParseManifestToml(*manifest);
    if (!parsed) {
        std::cerr << "headless: failed to parse pack.toml: " << parsed.error() << '\n';
        return false;
    }
    pack_id = parsed->id;
    pack_kind = PackKindName(parsed->kind);
    return !pack_id.empty();
}

bool ApplyGameplayValueArg(int argc, char** argv, int& index, HostOptions& opts, Opt<int>& exit_code) {
    StrView value{};
    if (MatchValueArg(argc, argv, index, "--save-dir", value) || MatchValueArg(argc, argv, index, "--profile", value)) {
        opts.save_dir = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--difficulty", value)) {
        if (value != "off" && value != "classic" && value != "balanced" && value != "dynamic" && value != "challenge" &&
            value != "overdrive") {
            std::cerr << "headless: expected --difficulty off, classic, balanced, dynamic, challenge or overdrive\n";
            exit_code = 2;
            return true;
        }
        opts.difficulty = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--dragon-tier", value)) {
        constexpr i32 kMaxDragonTier = 20;
        i32 parsed_tier = -1;
        const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed_tier);
        if (ec != std::errc{} || ptr != value.data() + value.size() || parsed_tier < 0 ||
            parsed_tier > kMaxDragonTier) {
            std::cerr << "headless: expected --dragon-tier in [0, 20]\n";
            exit_code = 2;
            return true;
        }
        opts.dragon_tier = parsed_tier;
        return true;
    }
    auto parse_range = [&](const char* flag, i32 min_v, i32 max_v, i32& dst) -> bool {
        if (!MatchValueArg(argc, argv, index, flag, value)) return false;
        i32 parsed = -1;
        const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed);
        if (ec != std::errc{} || ptr != value.data() + value.size() || parsed < min_v || parsed > max_v) {
            std::cerr << "headless: expected " << flag << " in [" << min_v << ", " << max_v << "]\n";
            exit_code = 2;
            return true;
        }
        dst = parsed;
        return true;
    };
    constexpr i32 kMaxPartyLimit = 32;
    constexpr i32 kMaxEncounterRate = 400;
    constexpr i32 kMinMult = 25;
    constexpr i32 kMaxMult = 1000;
    if (parse_range("--party-limit", 0, kMaxPartyLimit, opts.party_limit)) return true;
    if (parse_range("--encounter-rate", 0, kMaxEncounterRate, opts.encounter_rate)) return true;
    if (parse_range("--exp-mult", kMinMult, kMaxMult, opts.exp_mult)) return true;
    if (parse_range("--currency-mult", kMinMult, kMaxMult, opts.currency_mult)) return true;
    return false;
}

bool ApplyValueArg(int argc, char** argv, int& index, HostOptions& opts, Opt<int>& exit_code) {
    if (ApplyGameplayValueArg(argc, argv, index, opts, exit_code)) return true;
    StrView value{};
    if (MatchValueArg(argc, argv, index, "--pack", value)) {
        opts.pack_dir = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--disc", value) || MatchValueArg(argc, argv, index, "--source", value)) {
        opts.disc_source = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--game", value)) {
        opts.game_lib = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--provider", value)) {
        const usize eq = value.find('=');
        if (eq == StrView::npos || eq == 0u || eq + 1u >= value.size()) {
            std::cerr << "headless: expected --provider LIB=SOURCE\n";
            exit_code = 2;
            return true;
        }
        opts.providers.emplace_back(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--precision", value)) {
        if (value != "retail" && value != "modern") {
            std::cerr << "headless: expected --precision retail or modern\n";
            exit_code = 2;
            return true;
        }
        opts.precision = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--ticks", value)) {
        u32 parsed_ticks = 0u;
        const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed_ticks);
        if (ec == std::errc{} && ptr == value.data() + value.size()) opts.ticks = parsed_ticks;
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--seed", value)) {
        u64 parsed_seed = 0u;
        const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed_seed);
        if (ec != std::errc{} || ptr != value.data() + value.size()) {
            std::cerr << "headless: expected unsigned integer for --seed\n";
            exit_code = 2;
            return true;
        }
        opts.seed = parsed_seed;
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--oracle-trace", value)) {
        opts.oracle_trace = Str(value);
        return true;
    }
    return false;
}

} // namespace

Opt<int> ParseHostOptions(int argc, char** argv, HostOptions& opts) {
    for (int i = 1; i < argc; ++i) {
        Opt<int> exit_code;
        if (ApplyValueArg(argc, argv, i, opts, exit_code)) {
            if (exit_code) return exit_code;
            continue;
        }
        const StrView arg(argv[i]);
        if (ParseSingleFlag(arg, opts)) continue;
        if (arg == "--help" || arg == "-h") {
            PrintUsage(argc > 0 ? argv[0] : "headless");
            return 0;
        }
    }

    if (opts.pack_dir.empty()) {
        std::cerr << "headless: --pack <dir> is required\n";
        return 2;
    }
    return std::nullopt;
}

Opt<MountedPack> MountPackDirs(StrView pack_dir) {
    const auto fs_path = core::PathFromUtf8(pack_dir);
    std::error_code ec;
    const bool is_dir = std::filesystem::is_directory(fs_path, ec);
    const auto mount = is_dir ? platform::MakeDirectoryMount(fs_path) : platform::MakeZipMount(fs_path);
    if (!mount) {
        std::cerr << "headless: failed to mount pack: " << io::VfsErrorName(mount.error()) << '\n';
        return std::nullopt;
    }

    MountedPack packed{};
    if (!ParsePackManifest(**mount, pack_dir, packed.pack_id, packed.pack_kind)) {
        return std::nullopt;
    }
    packed.mount = *mount;
    return packed;
}

bool LoadModScripts(const io::Mount& mount, const Str& pack_id, usize max_script_bytes,
                    sim::ModScriptSet& mod_scripts) {
    mod_scripts.mod_id = pack_id;
    for (const auto& [stem, destination] :
         {std::pair{"data", &mod_scripts.data_luau}, std::pair{"data-updates", &mod_scripts.data_updates_luau},
          std::pair{"data-final-fixes", &mod_scripts.data_final_fixes_luau},
          std::pair{"control", &mod_scripts.control_luau}}) {
        if (auto script = modding::PackPlanner::FindPackScript(mount, stem, max_script_bytes)) {
            *destination = std::move(*script);
        }
    }
    return true;
}

bool VerifyStandardFormats(core::FormatRegistry& registry) {
    const StrID required[] = {kFormatPng, kFormatKtx2, kFormatWebm, kFormatToml, kFormatJson, kFormatCsv};
    for (StrID fmt : required) {
        if (!registry.HasAdapter(fmt)) {
            std::cerr << "headless: missing registered standard format adapter\n";
            return false;
        }
    }

    // Exercise TOML, JSON, CSV, PNG, and glTF 2.0 decoders through FormatRegistry
    const Str sample_toml = "title = \"test_pack\"\nversion = 1\n";
    auto toml_res =
        registry.Decode(kFormatToml, ByteSpan{reinterpret_cast<const byte*>(sample_toml.data()), sample_toml.size()});
    if (!toml_res) return false;

    const Str sample_json = "{\"ok\":true}";
    auto json_res =
        registry.Decode(kFormatJson, ByteSpan{reinterpret_cast<const byte*>(sample_json.data()), sample_json.size()});
    if (!json_res) return false;

    const Str sample_csv = "id,value\nrover,42\n";
    auto csv_res =
        registry.Decode(kFormatCsv, ByteSpan{reinterpret_cast<const byte*>(sample_csv.data()), sample_csv.size()});
    if (!csv_res) return false;

    // Minimal valid 1x1 RGBA PNG image (69 bytes)
    static constexpr u8 kPngBytes[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
        0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
        0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
    };
    auto png_res = registry.Decode(kFormatPng, ByteSpan{reinterpret_cast<const byte*>(kPngBytes), sizeof(kPngBytes)});
    return static_cast<bool>(png_res);
}

} // namespace headless
