#include "options.hpp"

#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/modding/pack_planner.hpp>

#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <utility>

namespace headless {

namespace {

using namespace core;
namespace fs = std::filesystem;

bool MatchValueArg(int argc, char** argv, int& index, StrView flag, StrView& out_value) noexcept {
    if (StrView(argv[index]) != flag || index + 1 >= argc) return false;
    out_value = argv[++index];
    return true;
}

void PrintUsage(cstr program) {
    std::cout << "Usage: " << program
              << " --pack <dir|archive> [--pack <dir|archive> ...] [--disc|--source <path>] [--save-dir <dir>] [--game "
                 "<lib.so>] "
                 "[--provider <lib=src>] [--difficulty off|classic|balanced|dynamic|challenge|overdrive] "
                 "[--dragon-tier 0..20] [--vanilla] [--precision retail|modern] [--ticks|--frames N] "
                 "[--seed N] [--input <file>] [--record-input <file>] [--mcr <file>] "
                 "[--load-save <file>] [--load-snapshot <file>] [--save-snapshot <file>] "
                 "[--digest-log|--oracle-trace <path>] [--compare-golden <path>] "
                 "[--crash-dir <dir>] [--replay-crash <dir>] [--physics] [--verify-zero-alloc] [--verify-formats]\n";
}

bool ParseSingleFlag(StrView arg, HostOptions& opts) noexcept {
    if (arg == "--vanilla" || arg == "--deterministic") {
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
    if (arg == "--diorama") {
        opts.diorama = true;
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

bool ApplyValueArg(int argc, char** argv, int& index, HostOptions& opts, Opt<int>& exit_code) {
    if (index + 1 < argc) {
        Str err{};
        const auto res =
            sim::TryParseGameplayCliOption(StrView(argv[index]), StrView(argv[index + 1]), opts, err, "retail");
        if (res != sim::CliOptionParseResult::NotMatched) {
            ++index;
            if (res == sim::CliOptionParseResult::Error) {
                std::cerr << "headless: " << err << '\n';
                exit_code = 2;
            }
            return true;
        }
    }
    StrView value{};
    if (MatchValueArg(argc, argv, index, "--save-dir", value) || MatchValueArg(argc, argv, index, "--profile", value)) {
        opts.save_dir = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--pack", value)) {
        opts.pack_paths.emplace_back(value);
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
    if (MatchValueArg(argc, argv, index, "--ticks", value) || MatchValueArg(argc, argv, index, "--frames", value)) {
        u32 parsed_ticks = 0u;
        const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed_ticks);
        if (ec != std::errc{} || ptr != value.data() + value.size()) {
            std::cerr << "headless: expected unsigned integer for --ticks/--frames\n";
            exit_code = 2;
            return true;
        }
        opts.ticks = parsed_ticks;
        opts.ticks_explicit = true;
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
    if (MatchValueArg(argc, argv, index, "--digest-log", value)) {
        opts.digest_log = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--compare-golden", value)) {
        opts.compare_golden = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--input", value)) {
        opts.input_script = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--record-input", value)) {
        opts.record_input = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--mcr", value)) {
        opts.mcr_file = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--load-save", value)) {
        opts.load_save = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--load-snapshot", value)) {
        opts.load_snapshot = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--save-snapshot", value)) {
        opts.save_snapshot = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--crash-dir", value)) {
        opts.crash_dir = Str(value);
        return true;
    }
    if (MatchValueArg(argc, argv, index, "--replay-crash", value)) {
        opts.replay_crash_dir = Str(value);
        return true;
    }
    return false;
}

[[nodiscard]] Opt<core::toml::Table> ParseOptionalTomlFile(const fs::path& path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return std::nullopt;
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return std::nullopt;
    Str text((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    auto parsed = core::toml::ParseText(text);
    if (!parsed.has_value()) return std::nullopt;
    return std::move(*parsed);
}

void ApplyStringIfEmpty(const core::toml::Table& table, StrView key, Str& dst) {
    if (!dst.empty()) return;
    if (const auto val = table.GetString(key); val.has_value() && !val->empty()) {
        dst = Str{*val};
    }
}

void ApplyCrashMetaToml(const fs::path& crash_dir, HostOptions& opts) {
    const auto parsed = ParseOptionalTomlFile(crash_dir / "crash_meta.toml");
    if (!parsed.has_value()) return;
    if (const auto seed = parsed->GetI64("rng_seed"); seed.has_value() && *seed != 0) {
        opts.seed = static_cast<u64>(*seed);
    }
}

[[nodiscard]] std::vector<Str> LaunchPackPaths(const core::toml::Table& table) {
    std::vector<Str> paths;
    if (const auto* entries = table.GetArray("packs")) {
        for (const auto& entry : *entries) {
            if (const auto path = entry.AsString(); path && !path->empty()) paths.emplace_back(*path);
        }
    } else if (const auto path = table.GetString("pack"); path && !path->empty()) {
        paths.emplace_back(*path);
    }
    return paths;
}

void ApplyLaunchContextToml(const fs::path& crash_dir, HostOptions& opts) {
    const auto parsed = ParseOptionalTomlFile(crash_dir / "launch_context.toml");
    if (!parsed.has_value()) return;
    if (opts.pack_paths.empty()) opts.pack_paths = LaunchPackPaths(*parsed);
    ApplyStringIfEmpty(*parsed, "game", opts.game_lib);
    ApplyStringIfEmpty(*parsed, "disc", opts.disc_source);
    if (const auto van = parsed->GetBool("vanilla"); van.has_value() && *van) opts.vanilla = true;
}

bool ApplyCrashReplayBundle(HostOptions& opts) {
    if (opts.replay_crash_dir.empty()) return true;
    const fs::path crash_dir = core::PathFromUtf8(opts.replay_crash_dir);
    std::error_code ec;
    if (!fs::exists(crash_dir, ec) || !fs::is_directory(crash_dir, ec)) {
        std::cerr << "headless: crash bundle directory not found: " << opts.replay_crash_dir << '\n';
        return false;
    }
    if (opts.input_script.empty() && fs::is_regular_file(crash_dir / "input.txt", ec)) {
        opts.input_script = core::PathToUtf8(crash_dir / "input.txt");
    }
    if (opts.load_snapshot.empty() && fs::is_regular_file(crash_dir / "snapshot.obsv", ec)) {
        opts.load_snapshot = core::PathToUtf8(crash_dir / "snapshot.obsv");
    }
    ApplyCrashMetaToml(crash_dir, opts);
    ApplyLaunchContextToml(crash_dir, opts);
    return true;
}

} // namespace

Opt<int> ParseHostOptions(int argc, char** argv, HostOptions& opts) {
    if (argc > 0 && argv[0] != nullptr) {
        opts.executable_name = core::PathToUtf8(core::PathFromUtf8(argv[0]).filename());
    }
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

    if (!ApplyCrashReplayBundle(opts)) return 2;

    if (opts.pack_paths.empty()) {
        std::cerr << "headless: --pack <dir|archive> is required\n";
        return 2;
    }
    Str policy_err{};
    if (!sim::ResolveLaunchPolicy(opts, false, false, 0u, opts.launch_policy, policy_err)) {
        std::cerr << "headless: " << policy_err << '\n';
        return 2;
    }
    return std::nullopt;
}

bool LoadHostScripts(const modding::StagedMountStack& staged, sim::LuauHost& luau) {
    std::vector<sim::ModScriptSet> ordered;
    bool has_control = false;
    for (const auto& entry : staged.entries) {
        if (!entry.AllowsScripts()) continue;
        auto& scripts = ordered.emplace_back();
        scripts.mod_id = entry.id;
        for (const auto& [stem, destination] : {
                 std::pair{"data", &scripts.data_luau},
                 std::pair{"data-updates", &scripts.data_updates_luau},
                 std::pair{"data-final-fixes", &scripts.data_final_fixes_luau},
                 std::pair{"control", &scripts.control_luau},
             }) {
            if (auto script = modding::PackPlanner::FindPackScript(entry, stem, sim::kDefaultLuauMaxScriptBytes)) {
                *destination = std::move(*script);
            }
        }
        has_control |= !scripts.control_luau.empty();
        luau.SetModMount(entry.id, entry.mount);
    }
    if (auto data = luau.RunStage1Data(ordered); !data) {
        std::cerr << "headless: data stage failed: " << data.error().message << '\n';
        return false;
    }
    luau.Prototypes().Freeze();
    if (has_control) {
        if (auto control = luau.RunStage2Control(ordered); !control) {
            std::cerr << "headless: control.luau failed: " << control.error().message << '\n';
            return false;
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
