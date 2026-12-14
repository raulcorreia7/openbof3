#include <engine/core/jobs.hpp>
#include <engine/core/vfs.hpp>
#include <foundation/host/directory_mount.hpp>
#include <openbof3/sdk/pack.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace openbof3::sdk;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_requires_sdk_semver_rejection() {
    auto p_major = parse_pack_manifest(R"(
[pack]
id = "mod.future_major"
version = "1.0.0"
requires_sdk = "2.0.0"
type = "mod"
)");
    check(p_major.has_value(), "failed to parse future_major manifest");

    auto p_minor = parse_pack_manifest(R"(
[pack]
id = "mod.future_minor"
version = "1.0.0"
requires_sdk = "1.5.0"
type = "mod"
)");
    check(p_minor.has_value(), "failed to parse future_minor manifest");

    const foundation::io::version host_sdk{1, 2, 0};

    const std::vector<PackManifest> bad_major{*p_major};
    const auto r1 = resolve_pack_load_order(bad_major, host_sdk);
    check(!r1.has_value(), "major requires_sdk mismatch must be rejected");
    check(r1.error().kind == PackProblemKind::IncompatibleSdkApi, "expected IncompatibleSdkApi for major mismatch");
    check(r1.error().pack_id == "mod.future_major" && !r1.error().detail.empty(), "missing diagnostic detail");

    const std::vector<PackManifest> bad_minor{*p_minor};
    const auto r2 = resolve_pack_load_order(bad_minor, host_sdk);
    check(!r2.has_value(), "minor requires_sdk > host must be rejected");
    check(r2.error().kind == PackProblemKind::IncompatibleSdkApi, "expected IncompatibleSdkApi for minor mismatch");
}

void test_declared_conflicts_rejection() {
    auto p_a = parse_pack_manifest(R"(
[pack]
id = "mod.overhaul_a"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
conflicts = ["mod.overhaul_b"]
)");
    auto p_b = parse_pack_manifest(R"(
[pack]
id = "mod.overhaul_b"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
)");
    check(p_a.has_value() && p_b.has_value(), "failed to parse conflicting manifests");

    const std::vector<PackManifest> packs{*p_a, *p_b};
    const auto res = resolve_pack_load_order(packs, foundation::io::version{1, 2, 0});
    check(!res.has_value(), "declared conflict must be rejected");
    check(res.error().kind == PackProblemKind::Conflict, "expected Conflict problem kind");
    check(res.error().pack_id == "mod.overhaul_a" && res.error().other_id == "mod.overhaul_b",
          "conflict diagnostic must name both packs");
    check(!res.error().detail.empty(), "conflict diagnostic must include detail");
}

void test_total_conversion_replaces_base_cleanly() {
    auto p_base = parse_pack_manifest(R"(
[pack]
id = "game.base"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "base"
)");
    auto p_tc = parse_pack_manifest(R"(
[pack]
id = "sandbox.tc"
version = "0.1.0"
requires_sdk = "1.0.0"
type = "total_conversion"
replaces = ["game.base"]
)");
    check(p_base.has_value() && p_tc.has_value(), "failed to parse TC manifests");

    const std::vector<PackManifest> packs{*p_base, *p_tc};
    const auto res = resolve_pack_load_order(packs, foundation::io::version{1, 0, 0});
    check(res.has_value(), "total_conversion replacing base should resolve");
    check(res->order.size() == 1 && res->order[0].id == "sandbox.tc", "expected only TC in final load order");
    check(res->replaced_ids.size() == 1 && res->replaced_ids[0] == "game.base", "expected base in replaced_ids");
}

void test_vfs_provenance_and_toml_deep_merge() {
    // 1. Key-level deep merge for data/ and locales/ (overlay patches one key without clobbering siblings)
    const StrView base_locale = R"(
[ui]
title = "Base Title"
start = "Start Game"
quit = "Quit"
)";
    const StrView mod_locale = R"(
[ui]
title = "Modded Title"
)";
    const std::array<StrView, 2> layers{base_locale, mod_locale};
    auto merged = deep_merge_toml_layers(layers);
    check(merged.has_value(), "deep_merge_toml_layers failed");
    check(merged->find("Modded Title") != Str::npos, "overridden key missing in merged TOML");
    check(merged->find("Start Game") != Str::npos, "sibling key 'start' clobbered in merged TOML");
    check(merged->find("Quit") != Str::npos, "sibling key 'quit' clobbered in merged TOML");

    // 2. Deterministic VFS provenance across layered mounts (mod folder overrides base)
    const auto tmp = std::filesystem::temp_directory_path() / "openbof3_vfs_prov_test";
    std::filesystem::remove_all(tmp);
    const auto base_dir = tmp / "base";
    const auto mod_dir = tmp / "mod";
    std::filesystem::create_directories(base_dir / "assets/textures");
    std::filesystem::create_directories(mod_dir / "assets/textures");
    {
        std::ofstream(base_dir / "assets/textures/hero.qoi") << "BASE";
        std::ofstream(base_dir / "assets/textures/bg.qoi") << "BASE_BG";
        std::ofstream(mod_dir / "assets/textures/hero.qoi") << "MOD";
    }

    engine::core::JobSystem jobs(1);
    engine::core::AsyncVfs vfs(jobs);
    auto m_base = foundation::host::make_directory_mount(base_dir.string());
    auto m_mod = foundation::host::make_directory_mount(mod_dir.string());
    check(m_base.has_value() && m_mod.has_value(), "failed to mount test directories");

    vfs.add_mount(std::move(*m_base), 10, "base.pack");
    vfs.add_mount(std::move(*m_mod), 50, "mod.hd_textures");

    const auto hero_prov = vfs.resolve_provenance("assets/textures/hero.qoi");
    const auto bg_prov = vfs.resolve_provenance("assets/textures/bg.qoi");
    check(hero_prov.has_value() && *hero_prov == "mod.hd_textures", "expected mod.hd_textures provenance for hero.qoi");
    check(bg_prov.has_value() && *bg_prov == "base.pack", "expected base.pack provenance for bg.qoi");

    std::filesystem::remove_all(tmp);
}

} // namespace

int main() {
    try {
        test_requires_sdk_semver_rejection();
        test_declared_conflicts_rejection();
        test_total_conversion_replaces_base_cleanly();
        test_vfs_provenance_and_toml_deep_merge();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
