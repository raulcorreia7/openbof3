#include <engine/core/jobs/jobs.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/modding/data_loader.hpp>

#include <doctest/doctest.h>
#include <memory>
#include <modding/modding.hpp>
#include <utility>
#include <vector>

namespace {

using namespace core;
using namespace modding;

std::shared_ptr<const io::Mount> MakeMount(std::initializer_list<std::pair<StrView, StrView>> files) {
    std::vector<io::NamedBytes> entries;
    entries.reserve(files.size());
    for (const auto& [path, content] : files) {
        const auto raw = std::as_bytes(std::span{content});
        entries.push_back(io::NamedBytes{Str(path), std::vector<byte>(raw.begin(), raw.end())});
    }
    auto m = io::MakeMemoryMount(std::move(entries));
    REQUIRE(m.has_value());
    return std::move(*m);
}

TEST_CASE("PackPlanner: semver range constraints, optional (?), incompatible (!), replaces, and SHA-256 verification") {
    auto r_eq = ParseSemVerRange("=1.2.3");
    REQUIRE(r_eq.has_value());
    CHECK(r_eq->Satisfies({1, 2, 3}));
    CHECK_FALSE(r_eq->Satisfies({1, 2, 4}));

    auto r_caret = ParseSemVerRange("^1.2.0");
    REQUIRE(r_caret.has_value());
    CHECK(r_caret->Satisfies({1, 2, 0}));
    CHECK(r_caret->Satisfies({1, 9, 5}));
    CHECK_FALSE(r_caret->Satisfies({2, 0, 0}));
    CHECK_FALSE(r_caret->Satisfies({1, 1, 9}));

    auto r_tilde = ParseSemVerRange("~1.2.3");
    REQUIRE(r_tilde.has_value());
    CHECK(r_tilde->Satisfies({1, 2, 3}));
    CHECK(r_tilde->Satisfies({1, 2, 99}));
    CHECK_FALSE(r_tilde->Satisfies({1, 3, 0}));

    auto r_compound = ParseSemVerRange(">=1.0.0 <2.0.0");
    REQUIRE(r_compound.has_value());
    CHECK(r_compound->Satisfies({1, 5, 0}));
    CHECK_FALSE(r_compound->Satisfies({0, 9, 9}));
    CHECK_FALSE(r_compound->Satisfies({2, 0, 0}));

    auto base_m = PackPlanner::ParseManifestToml(R"toml(
[pack]
id = "core.base"
version = "1.2.0"
requires_sdk = "1.0.0"
type = "base"
)toml");
    REQUIRE(base_m.has_value());

    auto dlc_m = PackPlanner::ParseManifestToml(R"toml(
[pack]
id = "core.dlc"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "dlc"
dependencies = ["core.base ^1.0.0", "? optional.missing >=1.0.0", "! forbidden.pack"]
)toml");
    REQUIRE(dlc_m.has_value());

    auto mod_m = PackPlanner::ParseManifestToml(R"toml(
[pack]
id = "mod.addon"
version = "2.0.0"
requires_sdk = "1.0.0"
type = "mod"
dependencies = ["? core.dlc ~1.0.0"]
)toml");
    REQUIRE(mod_m.has_value());

    const std::vector<PackManifest> manifests = {*mod_m, *dlc_m, *base_m};
    auto plan = PackPlanner::Resolve(manifests, {1, 0, 0});
    REQUIRE(plan.has_value());
    REQUIRE(plan->order.size() == 3u);
    CHECK(plan->order[0].id == "core.base");
    CHECK(plan->order[1].id == "core.dlc");
    CHECK(plan->order[2].id == "mod.addon");

    PackManifest bad_pack{};
    bad_pack.id = "forbidden.pack";
    bad_pack.version = {1, 0, 0};
    const std::vector<PackManifest> conflict_manifests = {*base_m, *dlc_m, bad_pack};
    auto conflict = PackPlanner::Resolve(conflict_manifests, {1, 0, 0});
    REQUIRE_FALSE(conflict.has_value());
    CHECK(conflict.error().kind == PackProblemKind::Conflict);

    const Str icon_sha = core::Sha256Hex(StrView{"PNGDATA"});
    const Str cook_json = Str{R"({"format_version": 2, "entries": {"assets/icon.bin": ")"} + icon_sha + R"("}})";
    auto mount = MakeMount({
        {"scripts/data.luau", "data:extend({{type='item', id='potion', power=25}})"},
        {"assets/icon.bin", "PNGDATA"},
        {"cook_manifest.json", cook_json},
    });

    auto digest = PackPlanner::ComputeContentDigest(*mount);
    REQUIRE(digest.has_value());
    CHECK(PackPlanner::VerifyContentDigest(*mount, *digest).has_value());
    CHECK(PackPlanner::VerifyCookManifestV2(*mount, cook_json).has_value());

    auto tampered = MakeMount({
        {"scripts/data.luau", "data:extend({{type='item', id='potion', power=25}})"},
        {"assets/icon.bin", "TAMPERED"},
        {"cook_manifest.json", cook_json},
    });
    CHECK_FALSE(PackPlanner::VerifyContentDigest(*tampered, *digest).has_value());
    CHECK_FALSE(PackPlanner::VerifyCookManifestV2(*tampered, cook_json).has_value());

    PackManifest verified_m = *base_m;
    verified_m.content_digest = *digest;
    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    const std::vector<PackMountInput> mount_inputs = {{verified_m, mount}};
    auto mounted = PackPlanner::MountResolved(vfs, mount_inputs, {1, 0, 0}, true);
    REQUIRE(mounted.has_value());
    REQUIRE(mounted->size() == 1u);
    CHECK(vfs.ResolveProvenance("assets/icon.bin") == "core.base");
    CHECK(PackPlanner::FindPackScript(*mount, "data").has_value());
}

TEST_CASE("DataLoader: VFS three-stage Register -> Patch -> FinalFixes -> Freeze pipeline") {
    auto mount = MakeMount({
        {"data/prototypes/items.json",
         R"json({
             "herb": { "power": 25, "tags": ["healing"] },
             "tonic": { "power": 100, "tags": ["healing"] }
         })json"},
        {"data/patches/01_balance.json",
         R"json([
             { "category": "items", "id": "herb", "op": "replace", "path": "power", "value": 40 },
             { "category": "items", "id": "herb", "op": "append", "path": "tags", "value": "starter" },
             { "category": "items", "id": "tonic", "op": "replace", "path": "power", "value": 999, "when_mod_loaded": "missing.mod" }
         ])json"},
        {"data/final-fixes/99_cap.json",
         R"json({ "category": "items", "id": "herb", "op": "add", "path": "rarity", "value": "common", "when_mod_loaded": "mod.addon" })json"},
    });

    io::Vfs vfs;
    vfs.Add(mount, 100);
    core::StringSet active_mods;
    active_mods.emplace("mod.addon");

    core::rules::DataPipeline pipeline;
    const auto summary = LoadDataPipelineFromVfs(vfs, active_mods, pipeline);
    REQUIRE(summary.has_value());
    CHECK(pipeline.Stage() == core::rules::DataStage::Frozen);
    CHECK(summary->prototype_files == 1u);
    CHECK(summary->patch_files == 1u);
    CHECK(summary->final_fix_files == 1u);
    CHECK(summary->prototypes_registered == 2u);
    CHECK(summary->patches_applied == 3u);
    CHECK(summary->patches_skipped == 1u);

    const auto* herb = pipeline.Find("items", "herb");
    REQUIRE(herb != nullptr);
    REQUIRE(herb->data.find("power") != nullptr);
    CHECK(herb->data.find("power")->AsI64() == 40);
    REQUIRE(herb->data.find("rarity") != nullptr);
    CHECK(herb->data.find("rarity")->AsString() == "common");
    REQUIRE(herb->data.find("tags") != nullptr);
    REQUIRE(herb->data.find("tags")->AsArray() != nullptr);
    CHECK(herb->data.find("tags")->AsArray()->size() == 2u);

    const auto* tonic = pipeline.Find("items", "tonic");
    REQUIRE(tonic != nullptr);
    REQUIRE(tonic->data.find("power") != nullptr);
    CHECK(tonic->data.find("power")->AsI64() == 100);
}

} // namespace
