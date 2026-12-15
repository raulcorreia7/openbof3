#include <engine/core/jobs.hpp>
#include <engine/core/vfs.hpp>
#include <foundation/host/directory_mount.hpp>
#include <openbof3/sdk/game_api.hpp>
#include <openbof3/sdk/pack.hpp>
#include <openbof3/sdk/render.hpp>

#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {

using namespace openbof3::sdk;

PackManifest must_parse(StrView toml_text) {
    auto res = parse_pack_manifest(toml_text);
    if (!res) {
        throw std::runtime_error("unexpected parse failure: " + res.error().message);
    }
    return std::move(*res);
}

TEST_CASE("pack_test: test_topological_load_order") {
    const PackManifest base = must_parse(R"toml(
[pack]
id = "base_game"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "base"
)toml");

    const PackManifest dlc_b = must_parse(R"toml(
[pack]
id = "dlc_beta"
version = "1.2.0"
sdk_api_version = "1.0.0"
kind = "dlc"

[dependencies]
base_game = "1.0.0"
)toml");

    const PackManifest dlc_a = must_parse(R"toml(
[pack]
id = "dlc_alpha"
version = "1.1.0"
sdk_api_version = "1.0.0"
kind = "dlc"

[dependencies]
base_game = "1.0.0"
)toml");

    const PackManifest mod = must_parse(R"toml(
[pack]
id = "community_mod"
version = "0.5.0"
sdk_api_version = "1.1.0"
kind = "mod"
load_after = ["dlc_alpha", "dlc_beta"]

[dependencies]
base_game = "1.0.0"
)toml");

    // Deliberately pass out-of-order to verify deterministic topological ordering.
    const std::vector<PackManifest> packs{mod, dlc_b, base, dlc_a};
    auto plan = resolve_pack_load_order(packs, foundation::io::version{1, 2, 0});
    REQUIRE_MESSAGE(plan.has_value(), "expected valid PackPlan");
    REQUIRE_MESSAGE(plan->replaced_ids.empty(), "no packs should be replaced");
    REQUIRE_MESSAGE(plan->order.size() == 4u, "expected 4 planned packs");

    REQUIRE_MESSAGE((plan->order[0].id == "base_game" && plan->order[0].priority_level == 0u),
                    "base_game must be level 0");
    REQUIRE_MESSAGE((plan->order[1].id == "dlc_alpha" && plan->order[1].priority_level == 1u),
                    "dlc_alpha must be level 1 first");
    REQUIRE_MESSAGE((plan->order[2].id == "dlc_beta" && plan->order[2].priority_level == 1u),
                    "dlc_beta must be level 1 second");
    REQUIRE_MESSAGE((plan->order[3].id == "community_mod" && plan->order[3].priority_level == 2u),
                    "community_mod must be level 2");
}

TEST_CASE("pack_test: test_total_conversion_replaces_base") {
    const PackManifest base = must_parse(R"toml(
[pack]
id = "base_game"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "base"
)toml");

    const PackManifest tc = must_parse(R"toml(
[pack]
id = "new_world_tc"
version = "2.0.0"
sdk_api_version = "1.0.0"
kind = "total_conversion"
replaces = ["base_game"]
)toml");

    const std::vector<PackManifest> packs{base, tc};
    auto plan = resolve_pack_load_order(packs, foundation::io::version{1, 0, 0});
    REQUIRE_MESSAGE(plan.has_value(), "total_conversion plan failed");
    REQUIRE_MESSAGE((plan->order.size() == 1u && plan->order[0].id == "new_world_tc"), "only TC should remain in plan");
    REQUIRE_MESSAGE(plan->order[0].kind == PackKind::TotalConversion, "TC kind mismatch");
    REQUIRE_MESSAGE((plan->replaced_ids.size() == 1u && plan->replaced_ids[0] == "base_game"),
                    "base_game should be recorded as replaced");
}

TEST_CASE("pack_test: test_incompatible_sdk_api_rejected") {
    const PackManifest future_major = must_parse(R"toml(
[pack]
id = "future_major_mod"
version = "1.0.0"
sdk_api_version = "2.0.0"
kind = "mod"
)toml");

    const PackManifest future_minor = must_parse(R"toml(
[pack]
id = "future_minor_mod"
version = "1.0.0"
sdk_api_version = "1.3.0"
kind = "mod"
)toml");

    const std::vector<PackManifest> p1{future_major};
    auto r1 = resolve_pack_load_order(p1, foundation::io::version{1, 2, 0});
    REQUIRE_MESSAGE((!r1.has_value() && r1.error().kind == PackProblemKind::IncompatibleSdkApi),
                    "major sdk_api_version mismatch not rejected");

    const std::vector<PackManifest> p2{future_minor};
    auto r2 = resolve_pack_load_order(p2, foundation::io::version{1, 2, 0});
    REQUIRE_MESSAGE((!r2.has_value() && r2.error().kind == PackProblemKind::IncompatibleSdkApi),
                    "minor sdk_api_version > current not rejected");
}

TEST_CASE("pack_test: test_conflicts_and_cycles_rejected") {
    const PackManifest mod_a = must_parse(R"toml(
[pack]
id = "mod_a"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"
conflicts = ["mod_b"]
)toml");

    const PackManifest mod_b = must_parse(R"toml(
[pack]
id = "mod_b"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"
)toml");

    const std::vector<PackManifest> conflict_packs{mod_a, mod_b};
    auto conflict_res = resolve_pack_load_order(conflict_packs, foundation::io::version{1, 0, 0});
    REQUIRE_MESSAGE((!conflict_res.has_value() && conflict_res.error().kind == PackProblemKind::Conflict),
                    "declared conflict not rejected");

    const PackManifest cyc_a = must_parse(R"toml(
[pack]
id = "cyc_a"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"

[dependencies]
cyc_b = "1.0.0"
)toml");

    const PackManifest cyc_b = must_parse(R"toml(
[pack]
id = "cyc_b"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"

[dependencies]
cyc_a = "1.0.0"
)toml");

    const std::vector<PackManifest> cycle_packs{cyc_a, cyc_b};
    auto cycle_res = resolve_pack_load_order(cycle_packs, foundation::io::version{1, 0, 0});
    REQUIRE_MESSAGE((!cycle_res.has_value() && cycle_res.error().kind == PackProblemKind::Cycle),
                    "dependency cycle not rejected");
}

TEST_CASE("pack_test: test_manifest_compat_aliases_and_diagnostics") {
    const PackManifest future_major = must_parse(R"toml(
[pack]
id = "mod.future_major"
version = "1.0.0"
requires_sdk = "2.0.0"
type = "mod"
)toml");

    const PackManifest future_minor = must_parse(R"toml(
[pack]
id = "mod.future_minor"
version = "1.0.0"
requires_sdk = "1.5.0"
type = "mod"
)toml");

    const foundation::io::version host_sdk{1, 2, 0};

    const std::vector<PackManifest> bad_major{future_major};
    const auto r1 = resolve_pack_load_order(bad_major, host_sdk);
    REQUIRE_MESSAGE(!r1.has_value(), "major requires_sdk mismatch must be rejected");
    REQUIRE_MESSAGE(r1.error().kind == PackProblemKind::IncompatibleSdkApi,
                    "expected IncompatibleSdkApi for major mismatch");
    REQUIRE_MESSAGE((r1.error().pack_id == "mod.future_major" && !r1.error().detail.empty()),
                    "missing diagnostic detail");

    const std::vector<PackManifest> bad_minor{future_minor};
    const auto r2 = resolve_pack_load_order(bad_minor, host_sdk);
    REQUIRE_MESSAGE(!r2.has_value(), "minor requires_sdk > host must be rejected");
    REQUIRE_MESSAGE(r2.error().kind == PackProblemKind::IncompatibleSdkApi,
                    "expected IncompatibleSdkApi for minor mismatch");

    const PackManifest overhaul_a = must_parse(R"toml(
[pack]
id = "mod.overhaul_a"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
conflicts = ["mod.overhaul_b"]
)toml");

    const PackManifest overhaul_b = must_parse(R"toml(
[pack]
id = "mod.overhaul_b"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
)toml");

    const std::vector<PackManifest> conflicting{overhaul_a, overhaul_b};
    const auto conflict = resolve_pack_load_order(conflicting, host_sdk);
    REQUIRE_MESSAGE(!conflict.has_value(), "declared conflict must be rejected");
    REQUIRE_MESSAGE(conflict.error().kind == PackProblemKind::Conflict, "expected Conflict problem kind");
    REQUIRE_MESSAGE((conflict.error().pack_id == "mod.overhaul_a" && conflict.error().other_id == "mod.overhaul_b"),
                    "conflict diagnostic must name both packs");
    REQUIRE_MESSAGE(!conflict.error().detail.empty(), "conflict diagnostic must include detail");

    const PackManifest base = must_parse(R"toml(
[pack]
id = "game.base"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "base"
)toml");

    const PackManifest tc = must_parse(R"toml(
[pack]
id = "sandbox.tc"
version = "0.1.0"
requires_sdk = "1.0.0"
type = "total_conversion"
replaces = ["game.base"]
)toml");

    const std::vector<PackManifest> tc_packs{base, tc};
    const auto tc_plan = resolve_pack_load_order(tc_packs, foundation::io::version{1, 0, 0});
    REQUIRE_MESSAGE(tc_plan.has_value(), "total_conversion replacing base should resolve");
    REQUIRE_MESSAGE((tc_plan->order.size() == 1u && tc_plan->order[0].id == "sandbox.tc"),
                    "expected only TC in final load order");
    REQUIRE_MESSAGE((tc_plan->replaced_ids.size() == 1u && tc_plan->replaced_ids[0] == "game.base"),
                    "expected base in replaced_ids");
}

TEST_CASE("pack_test: test_vfs_provenance_and_toml_deep_merge") {
    // Key-level TOML overlays patch target keys without clobbering sibling keys.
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
    REQUIRE_MESSAGE(merged.has_value(), "deep_merge_toml_layers failed");
    REQUIRE_MESSAGE(merged->contains("Modded Title"), "overridden key missing in merged TOML");
    REQUIRE_MESSAGE(merged->contains("Start Game"), "sibling key 'start' clobbered in merged TOML");
    REQUIRE_MESSAGE(merged->contains("Quit"), "sibling key 'quit' clobbered in merged TOML");

    // Deterministic VFS provenance resolves each asset path to its highest-priority mount.
    const auto tmp = std::filesystem::temp_directory_path() / "openbof3_vfs_prov_test";
    std::filesystem::remove_all(tmp);
    const auto base_dir = tmp / "base";
    const auto mod_dir = tmp / "mod";
    std::filesystem::create_directories(base_dir / "assets/textures");
    std::filesystem::create_directories(mod_dir / "assets/textures");
    {
        std::ofstream(base_dir / "assets/textures/hero.png") << "BASE";
        std::ofstream(base_dir / "assets/textures/bg.png") << "BASE_BG";
        std::ofstream(mod_dir / "assets/textures/hero.png") << "MOD";
    }

    engine::core::JobSystem jobs(1);
    engine::core::AsyncVfs vfs(jobs);
    auto m_base = foundation::host::make_directory_mount(base_dir.string());
    auto m_mod = foundation::host::make_directory_mount(mod_dir.string());
    REQUIRE_MESSAGE((m_base.has_value() && m_mod.has_value()), "failed to mount test directories");

    vfs.add_mount(std::move(*m_base), 10, "base.pack");
    vfs.add_mount(std::move(*m_mod), 50, "mod.hd_textures");

    const auto hero_prov = vfs.resolve_provenance("assets/textures/hero.png");
    const auto bg_prov = vfs.resolve_provenance("assets/textures/bg.png");
    REQUIRE_MESSAGE((hero_prov.has_value() && *hero_prov == "mod.hd_textures"),
                    "expected mod.hd_textures provenance for hero.png");
    REQUIRE_MESSAGE((bg_prov.has_value() && *bg_prov == "base.pack"), "expected base.pack provenance for bg.png");

    std::filesystem::remove_all(tmp);
}

} // namespace
