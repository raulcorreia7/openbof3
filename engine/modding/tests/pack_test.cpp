#include <engine/core/jobs/jobs.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/platform/fs/directory_mount.hpp>

#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <memory>
#include <sdk/pack.hpp>
#include <span>
#include <stdexcept>
#include <vector>

namespace {

using namespace sdk;

PackManifest MustParse(StrView toml_text) {
    auto res = ParsePackManifest(toml_text);
    if (!res) {
        throw std::runtime_error("unexpected parse failure: " + res.error().message);
    }
    return std::move(*res);
}

TEST_CASE("pack_test: test_topological_load_order") {
    const PackManifest base = MustParse(R"toml(
[pack]
id = "base_game"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "base"
)toml");

    const PackManifest dlc_b = MustParse(R"toml(
[pack]
id = "dlc_beta"
version = "1.2.0"
sdk_api_version = "1.0.0"
kind = "dlc"

[dependencies]
base_game = "1.0.0"
)toml");

    const PackManifest dlc_a = MustParse(R"toml(
[pack]
id = "dlc_alpha"
version = "1.1.0"
sdk_api_version = "1.0.0"
kind = "dlc"

[dependencies]
base_game = "1.0.0"
)toml");

    const PackManifest mod = MustParse(R"toml(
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
    auto plan = ResolvePackLoadOrder(packs, io::Version{1, 2, 0});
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

    // Opt-in by_request preserves caller tie-break order while honoring dependencies and load_after.
    const std::vector<PackManifest> request_packs{base, dlc_b, dlc_a, mod};
    auto request_plan = ResolvePackLoadOrder(request_packs, io::Version{1, 2, 0}, io::PackageOrder::ByRequest);
    REQUIRE_MESSAGE(request_plan.has_value(), "expected valid by_request PackPlan");
    REQUIRE(request_plan->order.size() == 4u);
    CHECK(request_plan->order[0].id == "base_game");
    CHECK(request_plan->order[1].id == "dlc_beta");
    CHECK(request_plan->order[2].id == "dlc_alpha");
    CHECK(request_plan->order[3].id == "community_mod");
}

TEST_CASE("pack_test: test_total_conversion_replaces_base") {
    const PackManifest base = MustParse(R"toml(
[pack]
id = "base_game"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "base"
)toml");

    const PackManifest tc = MustParse(R"toml(
[pack]
id = "new_world_tc"
version = "2.0.0"
sdk_api_version = "1.0.0"
kind = "total_conversion"
replaces = ["base_game"]
)toml");

    const std::vector<PackManifest> packs{base, tc};
    auto plan = ResolvePackLoadOrder(packs, io::Version{1, 0, 0});
    REQUIRE_MESSAGE(plan.has_value(), "total_conversion plan failed");
    REQUIRE_MESSAGE((plan->order.size() == 1u && plan->order[0].id == "new_world_tc"), "only TC should remain in plan");
    REQUIRE_MESSAGE(plan->order[0].kind == PackKind::TotalConversion, "TC kind mismatch");
    REQUIRE_MESSAGE((plan->replaced_ids.size() == 1u && plan->replaced_ids[0] == "base_game"),
                    "base_game should be recorded as replaced");
}

TEST_CASE("pack_test: test_incompatible_sdk_api_rejected") {
    const PackManifest future_major = MustParse(R"toml(
[pack]
id = "future_major_mod"
version = "1.0.0"
sdk_api_version = "2.0.0"
kind = "mod"
)toml");

    const PackManifest future_minor = MustParse(R"toml(
[pack]
id = "future_minor_mod"
version = "1.0.0"
sdk_api_version = "1.3.0"
kind = "mod"
)toml");

    const std::vector<PackManifest> p1{future_major};
    auto r1 = ResolvePackLoadOrder(p1, io::Version{1, 2, 0});
    REQUIRE_MESSAGE((!r1.has_value() && r1.error().kind == PackProblemKind::IncompatibleSdkApi),
                    "major sdk_api_version mismatch not rejected");

    const std::vector<PackManifest> p2{future_minor};
    auto r2 = ResolvePackLoadOrder(p2, io::Version{1, 2, 0});
    REQUIRE_MESSAGE((!r2.has_value() && r2.error().kind == PackProblemKind::IncompatibleSdkApi),
                    "minor sdk_api_version > current not rejected");
}

TEST_CASE("pack_test: test_conflicts_and_cycles_rejected") {
    const PackManifest mod_a = MustParse(R"toml(
[pack]
id = "mod_a"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"
conflicts = ["mod_b"]
)toml");

    const PackManifest mod_b = MustParse(R"toml(
[pack]
id = "mod_b"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"
)toml");

    const std::vector<PackManifest> conflict_packs{mod_a, mod_b};
    auto conflict_res = ResolvePackLoadOrder(conflict_packs, io::Version{1, 0, 0});
    REQUIRE_MESSAGE((!conflict_res.has_value() && conflict_res.error().kind == PackProblemKind::Conflict),
                    "declared conflict not rejected");

    const PackManifest cyc_a = MustParse(R"toml(
[pack]
id = "cyc_a"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"

[dependencies]
cyc_b = "1.0.0"
)toml");

    const PackManifest cyc_b = MustParse(R"toml(
[pack]
id = "cyc_b"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"

[dependencies]
cyc_a = "1.0.0"
)toml");

    const std::vector<PackManifest> cycle_packs{cyc_a, cyc_b};
    auto cycle_res = ResolvePackLoadOrder(cycle_packs, io::Version{1, 0, 0});
    REQUIRE_MESSAGE((!cycle_res.has_value() && cycle_res.error().kind == PackProblemKind::Cycle),
                    "dependency cycle not rejected");
}

TEST_CASE("pack_test: test_manifest_compat_aliases_and_diagnostics") {
    const PackManifest future_major = MustParse(R"toml(
[pack]
id = "mod.future_major"
version = "1.0.0"
requires_sdk = "2.0.0"
type = "mod"
)toml");

    const PackManifest future_minor = MustParse(R"toml(
[pack]
id = "mod.future_minor"
version = "1.0.0"
requires_sdk = "1.5.0"
type = "mod"
)toml");

    const io::Version host_sdk{1, 2, 0};

    const std::vector<PackManifest> bad_major{future_major};
    const auto r1 = ResolvePackLoadOrder(bad_major, host_sdk);
    REQUIRE_MESSAGE(!r1.has_value(), "major requires_sdk mismatch must be rejected");
    REQUIRE_MESSAGE(r1.error().kind == PackProblemKind::IncompatibleSdkApi,
                    "expected IncompatibleSdkApi for major mismatch");
    REQUIRE_MESSAGE((r1.error().pack_id == "mod.future_major" && !r1.error().detail.empty()),
                    "missing diagnostic detail");

    const std::vector<PackManifest> bad_minor{future_minor};
    const auto r2 = ResolvePackLoadOrder(bad_minor, host_sdk);
    REQUIRE_MESSAGE(!r2.has_value(), "minor requires_sdk > host must be rejected");
    REQUIRE_MESSAGE(r2.error().kind == PackProblemKind::IncompatibleSdkApi,
                    "expected IncompatibleSdkApi for minor mismatch");

    const PackManifest overhaul_a = MustParse(R"toml(
[pack]
id = "mod.overhaul_a"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
conflicts = ["mod.overhaul_b"]
)toml");

    const PackManifest overhaul_b = MustParse(R"toml(
[pack]
id = "mod.overhaul_b"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
)toml");

    const std::vector<PackManifest> conflicting{overhaul_a, overhaul_b};
    const auto conflict = ResolvePackLoadOrder(conflicting, host_sdk);
    REQUIRE_MESSAGE(!conflict.has_value(), "declared conflict must be rejected");
    REQUIRE_MESSAGE(conflict.error().kind == PackProblemKind::Conflict, "expected Conflict problem kind");
    REQUIRE_MESSAGE((conflict.error().pack_id == "mod.overhaul_a" && conflict.error().other_id == "mod.overhaul_b"),
                    "conflict diagnostic must name both packs");
    REQUIRE_MESSAGE(!conflict.error().detail.empty(), "conflict diagnostic must include detail");

    const PackManifest base = MustParse(R"toml(
[pack]
id = "game.base"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "base"
)toml");

    const PackManifest tc = MustParse(R"toml(
[pack]
id = "test.total_conversion"
version = "0.1.0"
requires_sdk = "1.0.0"
type = "total_conversion"
replaces = ["game.base"]
)toml");

    const std::vector<PackManifest> tc_packs{base, tc};
    const auto tc_plan = ResolvePackLoadOrder(tc_packs, io::Version{1, 0, 0});
    REQUIRE_MESSAGE(tc_plan.has_value(), "total_conversion replacing base should resolve");
    REQUIRE_MESSAGE((tc_plan->order.size() == 1u && tc_plan->order[0].id == "test.total_conversion"),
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
    auto merged = DeepMergeTomlLayers(layers);
    REQUIRE_MESSAGE(merged.has_value(), "deep_merge_toml_layers failed");
    REQUIRE_MESSAGE(merged->contains("Modded Title"), "overridden key missing in merged TOML");
    REQUIRE_MESSAGE(merged->contains("Start Game"), "sibling key 'start' clobbered in merged TOML");
    REQUIRE_MESSAGE(merged->contains("Quit"), "sibling key 'quit' clobbered in merged TOML");

    // Deterministic VFS provenance resolves each asset path to its highest-priority mount.
    const fixtures::TemporaryDirectory temporary;
    const auto tmp = temporary.Path();
    const auto base_dir = tmp / "base";
    const auto mod_dir = tmp / "mod";
    std::filesystem::create_directories(base_dir / "assets/textures");
    std::filesystem::create_directories(mod_dir / "assets/textures");
    {
        std::ofstream(base_dir / "assets/textures/hero.png") << "BASE";
        std::ofstream(base_dir / "assets/textures/bg.png") << "BASE_BG";
        std::ofstream(mod_dir / "assets/textures/hero.png") << "MOD";
    }

    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    auto m_base = platform::MakeDirectoryMount(base_dir.string());
    auto m_mod = platform::MakeDirectoryMount(mod_dir.string());
    REQUIRE_MESSAGE((m_base.has_value() && m_mod.has_value()), "failed to mount test directories");

    vfs.AddMount(std::move(*m_base), 10, "base.pack");
    vfs.AddMount(std::move(*m_mod), 50, "mod.hd_textures");

    const auto hero_prov = vfs.ResolveProvenance("assets/textures/hero.png");
    const auto bg_prov = vfs.ResolveProvenance("assets/textures/bg.png");
    REQUIRE_MESSAGE((hero_prov.has_value() && *hero_prov == "mod.hd_textures"),
                    "expected mod.hd_textures provenance for hero.png");
    REQUIRE_MESSAGE((bg_prov.has_value() && *bg_prov == "base.pack"), "expected base.pack provenance for bg.png");
}

TEST_CASE("pack_test: cook_manifest_format_version_1_parse_and_validation") {
    // Matches pack cook_manifest.json schema (format_version = 1 + aliases + extra fields).
    const StrView valid_with_aliases = R"json(
{
  "aliases": {
    "Assets\\Textures\\Sprites\\Bank_B\\s0.png": "assets/textures/sprites/bank_a/s0.png",
    "assets/textures/sprites/bank_c/s0.png": "assets/textures/sprites/bank_a/s0.png"
  },
  "cooker": "test-cooker",
  "domain": "sprites",
    "entries": [
    {"compression": "stored", "kind": "texture", "meta": {}, "path": "assets/textures/sprites/bank_a/s0.png", "sha256": "0000000000000000000000000000000000000000000000000000000000000000", "size": 12}
  ],
  "format_version": 1,
  "pack": {"id": "demo.sprites", "load_after": ["demo.base"], "version": "1.0.0"},
  "pack_sha256": "abc",
  "profile": "lossless",
  "prototype_counts": {"asset": 3}
}
)json";
    const auto parsed = ParseCookManifest(valid_with_aliases);
    REQUIRE_MESSAGE(parsed.has_value(), (parsed ? "" : parsed.error().message.c_str()));
    CHECK(parsed->format_version == 1u);
    REQUIRE(parsed->aliases.size() == 2u);
    CHECK(parsed->aliases[0].logical == "assets/textures/sprites/bank_b/s0.png");
    CHECK(parsed->aliases[0].canonical == "assets/textures/sprites/bank_a/s0.png");
    CHECK(parsed->aliases[1].logical == "assets/textures/sprites/bank_c/s0.png");
    CHECK(parsed->aliases[1].canonical == "assets/textures/sprites/bank_a/s0.png");

    // Matches cook tool schema without an "aliases" field, including valid UTF-8 metadata.
    const auto no_aliases =
        ParseCookManifest(R"json({"format_version": 1, "cooker": "remaster-日本語", "entries": [], "pack": {}})json");
    REQUIRE(no_aliases.has_value());
    CHECK(no_aliases->aliases.empty());

    // Reject unsupported format_version, malformed JSON, invalid UTF-8, embedded NUL, duplicates, collisions, cycles.
    CHECK_FALSE(ParseCookManifest("").has_value());
    CHECK_FALSE(ParseCookManifest(StrView("{\"format_version\":1}\0", 21)).has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {"b\u0000.png": "a.png"}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {"b.png": "a\u0000.png"}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "bad\u0000key": 1})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "cooker": "bad\u0000val"})json").has_value());
    CHECK_FALSE(ParseCookManifest("{\"format_version\": 1, \"cooker\": \"\xFF\"}").has_value());
    CHECK_FALSE(ParseCookManifest("{\"format_version\": 1, \"cooker\": \"\xC0\xAF\"}").has_value());
    CHECK_FALSE(ParseCookManifest("{\"format_version\": 1, \"cooker\": \"\xE2\x82\"}").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "cooker": "\uD800"})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json(["not", "an", "object"])json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"entries": []})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 2, "aliases": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 3, "aliases": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 0, "aliases": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": -1, "aliases": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 18446744073709551615, "aliases": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1.0, "aliases": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1e0, "aliases": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": "1", "aliases": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": true, "aliases": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": null, "aliases": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1,})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 01})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": null})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": []})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {"a.png": 42}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1} trailing)json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1}{"format_version": 1})json").has_value());
    // Duplicate fields (top-level, aliases, nested objects, arrays, and >16-key hash-set path).
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 2, "format_version": 1})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "format_version": 1})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {}, "aliases": {"b.png": "a.png"}})json")
                    .has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "pack": {}, "pack": {}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "pack": {"id": "a", "id": "b"}})json").has_value());
    CHECK_FALSE(
        ParseCookManifest(R"json({"format_version": 1, "entries": [{"path": "a", "path": "b"}]})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {"b.png": "a.png", "b.png": "c.png"}})json")
                    .has_value());
    {
        Str many_aliases = R"json({"format_version":1,"aliases":{)json";
        for (int i = 0; i < 20; ++i) {
            if (i > 0) many_aliases += ',';
            many_aliases += R"("k)" + std::to_string(i) + R"(.png":"a.png")";
        }
        CHECK(ParseCookManifest(many_aliases + "}}").has_value());
        CHECK_FALSE(ParseCookManifest(many_aliases + R"json(,"k7.png":"a.png"}})json").has_value());
    }
    // Excessive nesting depth (>64).
    {
        Str deep = R"json({"format_version":1,"meta":)json";
        for (int i = 0; i < 70; ++i) deep += '[';
        for (int i = 0; i < 70; ++i) deep += ']';
        deep += '}';
        CHECK_FALSE(ParseCookManifest(deep).has_value());
    }
    // Alias path validation, normalized collisions, and cycles.
    CHECK_FALSE(
        ParseCookManifest(R"json({"format_version": 1, "aliases": {"../escape.png": "a.png"}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {"b.png": "/abs/a.png"}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {"B.PNG": "a.png", "b.png": "a.png"}})json")
                    .has_value());
    CHECK_FALSE(
        ParseCookManifest(R"json({"format_version": 1, "aliases": {"d\\b.png": "a.png", "d/b.png": "a.png"}})json")
            .has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {"b.png;1": "a.png", "b.png": "a.png"}})json")
                    .has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {"dir": "a.png", "dir/child": "a.png"}})json")
                    .has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {"a.png": "a.png"}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "aliases": {"a.png": "b.png", "b.png": "a.png"}})json")
                    .has_value());
    CHECK_FALSE(
        ParseCookManifest(
            R"json({"format_version": 1, "aliases": {"a.png": "b.png", "b.png": "c.png", "c.png": "a.png"}})json")
            .has_value());
}

TEST_CASE("pack_test: wrap_pack_mount_resolves_exact_before_aliases_preserves_isolation_and_fallback") {
    const fixtures::TemporaryDirectory temporary;
    const auto tmp = temporary.Path();

    const auto pack_dir = tmp / "dedup_pack";
    const auto loose_b_dir = tmp / "loose_override_b";
    const auto loose_a_dir = tmp / "loose_override_a";
    const auto bad_pack_dir = tmp / "bad_pack";
    std::filesystem::create_directories(pack_dir / "assets/textures/sprites/bank_a");
    std::filesystem::create_directories(loose_b_dir / "assets/textures/sprites/bank_b");
    std::filesystem::create_directories(loose_a_dir / "assets/textures/sprites/bank_a");
    std::filesystem::create_directories(bad_pack_dir / "assets/textures");

    {
        std::ofstream(pack_dir / "assets/textures/sprites/bank_a/s0.png") << "CANON_SPRITE";
        std::ofstream(pack_dir / "cook_manifest.json") << R"json({
  "format_version": 1,
  "aliases": {
    "assets/textures/sprites/bank_b/s0.png": "assets/textures/sprites/bank_a/s0.png",
    "assets/textures/sprites/bank_c/s0.png": "assets/textures/sprites/bank_a/s0.png"
  }
})json";
        std::ofstream(loose_b_dir / "assets/textures/sprites/bank_b/s0.png") << "OVERRIDE_B";
        std::ofstream(loose_a_dir / "assets/textures/sprites/bank_a/s0.png") << "OVERRIDE_A";
        std::ofstream(bad_pack_dir / "assets/textures/x.png") << "X";
        std::ofstream(bad_pack_dir / "cook_manifest.json") << R"json({
  "format_version": 1,
  "aliases": {
    "assets/textures/y.png": "assets/textures/missing.png"
  }
})json";
    }

    auto read_vfs = [](const io::Vfs& vfs, StrView path) -> Str {
        auto opened = vfs.Open(path);
        if (!opened) return "<err>";
        Str out(static_cast<usize>((*opened)->size()), '\0');
        const auto got = (*opened)->ReadAt(0u, std::as_writable_bytes(std::span(out)));
        return got && *got == out.size() ? out : "<short>";
    };

    auto m_pack = platform::MakeDirectoryMount(pack_dir);
    auto m_loose_b = platform::MakeDirectoryMount(loose_b_dir);
    auto m_loose_a = platform::MakeDirectoryMount(loose_a_dir);
    auto m_bad = platform::MakeDirectoryMount(bad_pack_dir);
    REQUIRE((m_pack.has_value() && m_loose_b.has_value() && m_loose_a.has_value() && m_bad.has_value()));

    core::JobSystem jobs(1);
    io::AsyncVFS async_vfs(jobs);

    auto wrapped_pack = WrapPackMount(*m_pack);
    REQUIRE_MESSAGE(wrapped_pack.has_value(), (wrapped_pack ? "" : wrapped_pack.error().message.c_str()));
    async_vfs.AddMount(std::move(*wrapped_pack), 20, "pack.dedup");

    // Invalid cook_manifest.json (missing canonical target) fails before mounting.
    CHECK_FALSE(WrapPackMount(*m_bad).has_value());
    CHECK_FALSE(async_vfs.ResolveProvenance("assets/textures/x.png").has_value());

    // Loose mount without cook_manifest.json passes through unchanged and overrides one aliased asset only.
    auto wrapped_loose_b = WrapPackMount(*m_loose_b);
    REQUIRE(wrapped_loose_b.has_value());
    CHECK(wrapped_loose_b->get() == m_loose_b->get());
    const auto loose_b_id = async_vfs.AddMount(std::move(*wrapped_loose_b), 80, "mod.loose_b");
    {
        const auto snap = async_vfs.Snapshot();
        CHECK(read_vfs(snap, "assets/textures/sprites/bank_b/s0.png") == "OVERRIDE_B");
        CHECK(read_vfs(snap, "assets/textures/sprites/bank_a/s0.png") == "CANON_SPRITE");
        CHECK(read_vfs(snap, "assets/textures/sprites/bank_c/s0.png") == "CANON_SPRITE");
    }
    CHECK(async_vfs.ResolveProvenance("assets/textures/sprites/bank_b/s0.png") == Opt<Str>{"mod.loose_b"});
    CHECK(async_vfs.ResolveProvenance("assets/textures/sprites/bank_c/s0.png") == Opt<Str>{"pack.dedup"});

    // Removing the loose override falls back cleanly to the deduplicated alias.
    REQUIRE(async_vfs.RemoveMount(loose_b_id));
    CHECK(read_vfs(async_vfs.Snapshot(), "assets/textures/sprites/bank_b/s0.png") == "CANON_SPRITE");
    CHECK(async_vfs.ResolveProvenance("assets/textures/sprites/bank_b/s0.png") == Opt<Str>{"pack.dedup"});

    // Loose override of the canonical asset leaves aliased siblings sharing canonical bytes untouched.
    auto wrapped_loose_a = WrapPackMount(*m_loose_a);
    REQUIRE(wrapped_loose_a.has_value());
    const auto loose_a_id = async_vfs.AddMount(std::move(*wrapped_loose_a), 80, "mod.loose_a");
    {
        const auto snap = async_vfs.Snapshot();
        CHECK(read_vfs(snap, "assets/textures/sprites/bank_a/s0.png") == "OVERRIDE_A");
        CHECK(read_vfs(snap, "assets/textures/sprites/bank_b/s0.png") == "CANON_SPRITE");
        CHECK(read_vfs(snap, "assets/textures/sprites/bank_c/s0.png") == "CANON_SPRITE");
    }
    REQUIRE(async_vfs.RemoveMount(loose_a_id));
    CHECK(read_vfs(async_vfs.Snapshot(), "assets/textures/sprites/bank_a/s0.png") == "CANON_SPRITE");
}

class SyntheticManifestMount final : public io::Mount {
public:
    enum class Mode : u8 { Valid, Missing, DisappearOnOpen, SizeChanged, Oversized };
    explicit SyntheticManifestMount(Mode behavior) : m_mode(behavior) {}

    std::expected<io::EntryInfo, io::VfsError> Stat(StrView path) const override {
        if (path != "cook_manifest.json") return std::unexpected(io::VfsError::NotFound);
        if (m_mode == Mode::Missing) return std::unexpected(io::VfsError::NotFound);
        if (m_mode == Mode::Oversized) return io::EntryInfo{u64{64} * 1024u * 1024u + 1u, false};
        return io::EntryInfo{kManifest.size(), false};
    }

    std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(StrView path) const override {
        if (path != "cook_manifest.json") return std::unexpected(io::VfsError::NotFound);
        if (m_mode == Mode::DisappearOnOpen) return std::unexpected(io::VfsError::NotFound);
        const StrView text = m_mode == Mode::SizeChanged ? StrView("{\"format_version\":1}") : StrView(kManifest);
        return std::make_unique<io::MemorySource>(std::as_bytes(std::span(text.data(), text.size())));
    }

    std::expected<std::vector<io::DirEntry>, io::VfsError> List(StrView) const override {
        return std::unexpected(io::VfsError::Io);
    }

private:
    static constexpr StrView kManifest = R"json({"format_version": 1})json";
    Mode m_mode;
};

TEST_CASE("pack_test: wrap_pack_mount_synthetic_read_edges") {
    auto missing = std::make_shared<const SyntheticManifestMount>(SyntheticManifestMount::Mode::Missing);
    Opt<Str> stale = Str("stale");
    auto wrapped_missing = WrapPackMount(missing, &stale);
    REQUIRE(wrapped_missing.has_value());
    CHECK(wrapped_missing->get() == missing.get());
    CHECK_FALSE(stale.has_value());

    auto disappeared = std::make_shared<const SyntheticManifestMount>(SyntheticManifestMount::Mode::DisappearOnOpen);
    auto wrapped_disappeared = WrapPackMount(disappeared);
    REQUIRE_FALSE(wrapped_disappeared.has_value());
    CHECK(wrapped_disappeared.error().message == "failed to read cook_manifest.json");

    auto resized = std::make_shared<const SyntheticManifestMount>(SyntheticManifestMount::Mode::SizeChanged);
    auto wrapped_resized = WrapPackMount(resized);
    REQUIRE_FALSE(wrapped_resized.has_value());
    CHECK(wrapped_resized.error().message == "failed to read cook_manifest.json");

    auto oversized = std::make_shared<const SyntheticManifestMount>(SyntheticManifestMount::Mode::Oversized);
    auto wrapped_oversized = WrapPackMount(oversized);
    REQUIRE_FALSE(wrapped_oversized.has_value());
    CHECK(wrapped_oversized.error().message == "cook_manifest.json exceeds maximum supported size");
}

TEST_CASE("pack_test: wrap_pack_mount_bounds_manifest_read_by_limit") {
    constexpr StrView kManifest = R"json({"format_version": 1})json";
    auto valid = std::make_shared<const SyntheticManifestMount>(SyntheticManifestMount::Mode::Valid);

    auto exact = WrapPackMount(valid, nullptr, kManifest.size());
    REQUIRE_MESSAGE(exact.has_value(), (exact ? "" : exact.error().message.c_str()));

    auto too_small = WrapPackMount(valid, nullptr, kManifest.size() - 1u);
    REQUIRE_FALSE(too_small.has_value());
    CHECK(too_small.error().message == "cook_manifest.json exceeds maximum supported size");
}

TEST_CASE("pack_test: pack_manifest_v1_fields_and_validation") {
    const PackManifest v1_default = MustParse(R"toml(
[pack]
id = "default.pack"
version = "1.0.0"
sdk_api_version = "1.0"
kind = "mod"
)toml");
    CHECK(v1_default.format_version == 1u);
    CHECK(v1_default.capabilities.empty());
    CHECK(v1_default.content_digest.empty());

    const Str digest_hex(64u, 'a');
    const Str v1_toml = Str(R"toml(
[pack]
format_version = 1
id = "modern.pack"
version = "1.0.0"
sdk_api_version = "1.0"
kind = "mod"
capabilities = ["audio.dsp", "ui_theme-v1", "save.slots"]
content_digest = "sha256:)toml") +
                        digest_hex + "\"\n";
    const PackManifest v1 = MustParse(v1_toml);
    CHECK(v1.format_version == 1u);
    REQUIRE(v1.capabilities.size() == 3u);
    CHECK(v1.capabilities[0] == "audio.dsp");
    CHECK(v1.capabilities[1] == "ui_theme-v1");
    CHECK(v1.capabilities[2] == "save.slots");
    CHECK(v1.content_digest == "sha256:" + digest_hex);

    // format_version at root above [pack] is also accepted.
    const PackManifest root_ver = MustParse(R"toml(
format_version = 1
[pack]
id = "root.ver"
version = "1.0.0"
sdk_api_version = "1.0"
kind = "mod"
)toml");
    CHECK(root_ver.format_version == 1u);

    // Reject invalid format_version values and types (including legacy 2).
    const auto base = StrView(R"toml(
[pack]
id = "bad.pack"
version = "1.0.0"
sdk_api_version = "1.0"
kind = "mod"
)toml");
    CHECK_FALSE(ParsePackManifest(Str(base) + "format_version = 0\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "format_version = 2\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "format_version = 3\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "format_version = -1\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "format_version = \"1\"\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "format_version = 1.0\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "format_version = true\n").has_value());
    CHECK_FALSE(ParsePackManifest("format_version = 2\n" + Str(base)).has_value());

    // Reject invalid or duplicate capabilities.
    CHECK_FALSE(ParsePackManifest(Str(base) + "capabilities = \"audio\"\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "capabilities = [\"\"]\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "capabilities = [\"Audio\"]\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "capabilities = [\"bad cap\"]\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "capabilities = [\"bad/cap\"]\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "capabilities = [\"dup\", \"dup\"]\n").has_value());

    // Reject malformed content_digest.
    CHECK_FALSE(ParsePackManifest(Str(base) + "content_digest = 42\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "content_digest = \"" + digest_hex + "\"\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "content_digest = \"md5:" + digest_hex + "\"\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "content_digest = \"sha256:abcd\"\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "content_digest = \"sha256:" + Str(64u, 'A') + "\"\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "content_digest = \"sha256:" + Str(64u, 'g') + "\"\n").has_value());
    CHECK_FALSE(ParsePackManifest(Str(base) + "content_digest = \"sha256:" + digest_hex + "0\"\n").has_value());
}

TEST_CASE("pack_test: cook_manifest_format_version_1_entries_validation") {
    const Str h1(64u, '0');
    const Str h2(64u, 'f');

    const auto minimal_v1 = ParseCookManifest(R"json({"format_version": 1})json");
    REQUIRE(minimal_v1.has_value());
    CHECK(minimal_v1->format_version == 1u);

    const auto array_entries_v1 = ParseCookManifest(
        R"json({"format_version": 1, "aliases": {"b.png": "a.png"}, "entries": [{"path": "a.png", "sha256": ")json" +
        h1 + R"json("}, {"path": "c.png"}]})json");
    REQUIRE_MESSAGE(array_entries_v1.has_value(), (array_entries_v1 ? "" : array_entries_v1.error().message.c_str()));
    CHECK(array_entries_v1->format_version == 1u);
    REQUIRE(array_entries_v1->aliases.size() == 1u);

    const auto obj_entries_v1 =
        ParseCookManifest(R"json({"format_version": 1, "entries": {"a.png": ")json" + h1 +
                          R"json(", "b.png": {"sha256": ")json" + h2 + R"json("}, "c.png": {}}})json");
    REQUIRE_MESSAGE(obj_entries_v1.has_value(), (obj_entries_v1 ? "" : obj_entries_v1.error().message.c_str()));
    CHECK(obj_entries_v1->format_version == 1u);

    // Reject invalid entries and digests.
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "entries": "bad"})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "entries": null})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "entries": [123]})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "entries": [{"sha256": "00"}]})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "entries": [{"sha256": ")json" + Str(64u, 'A') +
                                  R"json("}]})json")
                    .has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "entries": {"a.png": "short"}})json").has_value());
    CHECK_FALSE(ParseCookManifest(R"json({"format_version": 1, "entries": {"a.png": 42}})json").has_value());
    CHECK_FALSE(
        ParseCookManifest(R"json({"format_version": 1, "entries": {"a.png": {"sha256": 42}}})json").has_value());
}

TEST_CASE("pack_test: exclusive_layer0_total_conversion_and_unified_kind_tie_breaking") {
    const PackManifest base = MustParse(R"toml(
[pack]
id = "base_game"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "base"
)toml");

    const PackManifest tc_one = MustParse(R"toml(
[pack]
id = "tc.one"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "total_conversion"
)toml");

    const PackManifest tc_two = MustParse(R"toml(
[pack]
id = "tc.two"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "total_conversion"
)toml");

    const PackManifest mod_after_tc = MustParse(R"toml(
[pack]
id = "aaa.mod_on_tc"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"
)toml");

    // Exclusive Layer 0 TC auto-suppresses Base even without an explicit replaces entry, and sorts before same-level
    // Mod.
    const std::vector<PackManifest> tc_with_base{mod_after_tc, base, tc_one};
    const auto tc_plan = ResolvePackLoadOrder(tc_with_base, io::Version{1, 0, 0});
    REQUIRE(tc_plan.has_value());
    REQUIRE(tc_plan->replaced_ids.size() == 1u);
    CHECK(tc_plan->replaced_ids[0] == "base_game");
    REQUIRE(tc_plan->order.size() == 2u);
    CHECK(tc_plan->order[0].id == "tc.one");
    CHECK(tc_plan->order[0].kind == PackKind::TotalConversion);
    CHECK(tc_plan->order[1].id == "aaa.mod_on_tc");

    // Multiple active TotalConversion packs are rejected as a Conflict.
    const std::vector<PackManifest> dual_tc{tc_one, tc_two};
    const auto dual_res = ResolvePackLoadOrder(dual_tc, io::Version{1, 0, 0});
    REQUIRE_FALSE(dual_res.has_value());
    CHECK(dual_res.error().kind == PackProblemKind::Conflict);
}

} // namespace
