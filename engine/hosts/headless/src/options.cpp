#include "options.hpp"

#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/directory_mount.hpp>
#include <engine/base/platform/zip_mount.hpp>

#include <charconv>
#include <filesystem>
#include <iostream>
#include <toml++/toml.hpp>
#include <utility>

namespace headless {

namespace {

bool MatchValueArg(int argc, char** argv, int& index, StrView flag, StrView& out_value) noexcept {
    if (StrView(argv[index]) != flag || index + 1 >= argc) return false;
    out_value = argv[++index];
    return true;
}

void PrintUsage(cstr program) {
    std::cout << "Usage: " << program
              << " --pack <dir> [--game <lib.so>] [--ticks N] [--physics] [--verify-zero-alloc] [--verify-formats]\n";
}

bool ParseSingleFlag(StrView arg, HostOptions& opts) noexcept {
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

bool ParsePackManifest(const io::Mount& mount, StrView pack_dir, Str& pack_id, Str& pack_kind) {
    try {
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
        toml::table root = toml::parse(*manifest);
        const toml::table* sec = root["pack"].as_table();
        if (!sec) sec = &root;
        pack_id = Str((*sec)["id"].value_or(StrView{}));
        pack_kind = Str((*sec)["type"].value_or((*sec)["kind"].value_or(StrView{})));
        if (pack_id.empty() || pack_kind.empty()) {
            std::cerr << "headless: pack.toml missing id or type/kind\n";
            return false;
        }
        return true;
    } catch (const toml::parse_error& err) {
        std::cerr << "headless: failed to parse pack.toml: " << err.description() << '\n';
        return false;
    }
}

} // namespace

Opt<int> ParseHostOptions(int argc, char** argv, HostOptions& opts) {
    for (int i = 1; i < argc; ++i) {
        const StrView arg(argv[i]);
        StrView value{};
        if (MatchValueArg(argc, argv, i, "--pack", value)) {
            opts.pack_dir = Str(value);
        } else if (MatchValueArg(argc, argv, i, "--game", value)) {
            opts.game_lib = Str(value);
        } else if (MatchValueArg(argc, argv, i, "--ticks", value)) {
            u32 parsed_ticks = 0u;
            const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed_ticks);
            if (ec == std::errc{} && ptr == value.data() + value.size()) opts.ticks = parsed_ticks;
        } else if (ParseSingleFlag(arg, opts)) {
            continue;
        } else if (arg == "--help" || arg == "-h") {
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
    for (const auto& [path, destination] : {std::pair{"data.luau", &mod_scripts.data_luau},
                                            std::pair{"data-updates.luau", &mod_scripts.data_updates_luau},
                                            std::pair{"data-final-fixes.luau", &mod_scripts.data_final_fixes_luau},
                                            std::pair{"control.luau", &mod_scripts.control_luau}}) {
        auto script = io::ReadText(mount, path, max_script_bytes);
        if (!script) {
            if (script.error() == io::VfsError::NotFound) continue;
            std::cerr << "headless: failed to read " << path << ": " << io::VfsErrorName(script.error()) << '\n';
            return false;
        }
        *destination = std::move(*script);
    }
    return true;
}

bool VerifyStandardFormats(core::FormatRegistry& registry) {
    const StrID required[] = {kFormatPng, kFormatKtx2, kFormatGltf, kFormatWebm, kFormatToml, kFormatJson, kFormatCsv};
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
    if (!png_res) return false;

    // Minimal valid glTF 2.0 JSON
    const Str sample_gltf = R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"name":"root"}]})";
    auto gltf_res =
        registry.Decode(kFormatGltf, ByteSpan{reinterpret_cast<const byte*>(sample_gltf.data()), sample_gltf.size()});
    return static_cast<bool>(gltf_res);
}

} // namespace headless
