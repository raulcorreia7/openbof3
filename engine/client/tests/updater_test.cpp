#include <engine/client/updater/updater.hpp>

#include <array>
#include <doctest/doctest.h>
#include <span>
#include <vector>

namespace {

using namespace client::updater;
using core::ByteSpan;
using core::Str;
using core::StrView;
using core::usize;

ByteSpan AsBytes(StrView text) noexcept {
    return std::as_bytes(std::span{text.data(), text.size()});
}

constexpr StrView kSampleSha256Abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
constexpr StrView kSampleSha256Empty = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
constexpr StrView kSampleSha256Other = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

TEST_CASE("updater: semantic version parsing, prerelease ordering, and build metadata") {
    const auto parsed = ParseVersion("v2.4.1-beta.2+meta.99");
    REQUIRE(parsed.has_value());
    CHECK(parsed->major == 2u);
    CHECK(parsed->minor == 4u);
    CHECK(parsed->patch == 1u);
    CHECK(parsed->tweak == 0u);
    CHECK(parsed->prerelease == "beta.2");
    CHECK(parsed->build_metadata == "meta.99");
    CHECK(parsed->IsPrerelease());

    CHECK_FALSE(ParseVersion("").has_value());
    CHECK_FALSE(ParseVersion("1..2").has_value());
    CHECK_FALSE(ParseVersion("1.0.0-").has_value());
    CHECK_FALSE(ParseVersion("1.2.3.4.5").has_value());

    CHECK(CompareVersions("1.0.0-alpha.1", "1.0.0-beta.1") < 0);
    CHECK(CompareVersions("1.0.0-beta.2", "1.0.0-beta.10") < 0);
    CHECK(CompareVersions("1.0.0-rc.1", "1.0.0") < 0);
    CHECK(CompareVersions("1.0.0", "1.0.0-rc.1") > 0);
    CHECK(CompareVersions("v1.2.0+abc1234", "1.2.0+def5678") == 0);
    CHECK(CompareVersions("1.2.0", "1.10.0") < 0);

    CHECK(StripVersionBuildMetadata("1.4.2+build.42") == "1.4.2");
    CHECK(StripVersionBuildMetadata("1.4.2-g1a2b3c4d") == "1.4.2");
    CHECK(StripVersionBuildMetadata("1.4.2-beta.1") == "1.4.2-beta.1");
}

TEST_CASE("updater: player changelog formatting strips technical noise") {
    constexpr StrView kRawNotes = "## Highlights\n"
                                  "- Faster frame pacing (#412) `a1b2c3d4`\n"
                                  "* Improved gamepad mapping (#519)\n"
                                  "SHA-256: ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n"
                                  "Full Changelog: https://github.com/example/game/compare/v1.0.0...v1.1.0\n"
                                  "```text\n"
                                  "internal build metadata\n"
                                  "```\n"
                                  "---\n"
                                  "- Download game-linux-x64.tar.gz\n"
                                  "- Crisp audio mixing\n";

    const Str formatted = FormatPlayerChangelog(kRawNotes);
    CHECK(formatted == "Highlights\n"
                       "- Faster frame pacing\n"
                       "- Improved gamepad mapping\n"
                       "- Crisp audio mixing");

    const Str truncated = FormatPlayerChangelog("- Caf\xC3\xA9 audio polish", 10u);
    CHECK(truncated.size() <= 10u);
    CHECK(truncated.ends_with("..."));
}

TEST_CASE("updater: GitHub release JSON parsing selects target asset and checksum") {
    constexpr StrView kReleaseJson = R"json({
        "tag_name": "v1.5.0",
        "name": "Release 1.5.0",
        "draft": false,
        "prerelease": false,
        "body": "- Smoother camera transitions (#88)",
        "assets": [
            {
                "name": "client-1.5.0-windows-x64.zip",
                "browser_download_url": "https://github.com/example/client/releases/download/v1.5.0/client-1.5.0-windows-x64.zip",
                "size": 1048576
            },
            {
                "name": "client-1.5.0-linux-x64.tar.gz",
                "browser_download_url": "https://github.com/example/client/releases/download/v1.5.0/client-1.5.0-linux-x64.tar.gz",
                "size": 987654
            },
            {
                "name": "SHA256SUMS.txt",
                "browser_download_url": "https://github.com/example/client/releases/download/v1.5.0/SHA256SUMS.txt",
                "size": 256
            }
        ]
    })json";

    const auto parsed = ParseGitHubReleaseJson(kReleaseJson, "linux-x64", "stable");
    REQUIRE(parsed.has_value());
    CHECK(parsed->tag == "v1.5.0");
    CHECK(parsed->version == "1.5.0");
    CHECK(parsed->title == "Release 1.5.0");
    REQUIRE(parsed->matched_asset.has_value());
    CHECK(parsed->matched_asset->name == "client-1.5.0-linux-x64.tar.gz");
    CHECK(parsed->matched_asset->size == 987654u);
    CHECK(parsed->checksum_url == "https://github.com/example/client/releases/download/v1.5.0/SHA256SUMS.txt");

    constexpr StrView kReleaseArray = R"([
        {"tag_name": "v1.6.0-beta.1", "name": "Beta 1", "draft": false, "prerelease": true, "assets": []},
        {"tag_name": "v1.5.0", "name": "Stable 1.5", "draft": false, "prerelease": false, "assets": []}
    ])";
    const auto stable_pick = ParseGitHubReleaseJson(kReleaseArray, {}, "stable");
    REQUIRE(stable_pick.has_value());
    CHECK(stable_pick->tag == "v1.5.0");

    const auto beta_pick = ParseGitHubReleaseJson(kReleaseArray, {}, "beta");
    REQUIRE(beta_pick.has_value());
    CHECK(beta_pick->tag == "v1.6.0-beta.1");
}

TEST_CASE("updater: HTTP 403 triggers Atom XML fallback cleanly") {
    constexpr StrView kAtomXml = R"(<?xml version="1.0" encoding="UTF-8"?>
<feed xmlns="http://www.w3.org/2005/Atom">
  <entry>
    <id>tag:github.com,2008:Repository/1/v2.1.0-beta.1</id>
    <link rel="alternate" type="text/html" href="https://github.com/example/client/releases/tag/v2.1.0-beta.1"/>
    <title>Beta 2.1.0 &amp; Fixes</title>
    <content type="html">- New shaders (#12)</content>
  </entry>
  <entry>
    <id>tag:github.com,2008:Repository/1/v2.0.0</id>
    <link rel="alternate" type="text/html" href="https://github.com/example/client/releases/tag/v2.0.0"/>
    <title>Release 2.0.0 &amp; Polish</title>
    <content type="html">- Faster startup (#77)</content>
  </entry>
</feed>)";

    std::vector<Str> fetched_urls;
    const UpdateFetchFn mock_fetch = [&](StrView url, usize) -> UpdateFetchResponse {
        fetched_urls.emplace_back(url);
        if (url.find("api.github.com") != StrView::npos) {
            return {.ok = false, .status_code = kHttpStatusForbidden, .body = {}, .error = "API rate limit exceeded"};
        }
        return {.ok = true, .status_code = kHttpStatusOk, .body = Str{kAtomXml}, .error = {}};
    };

    UpdateSourceConfig cfg{};
    cfg.repository = "example/client";
    cfg.channel = "stable";
    cfg.target = "linux-x64";

    const UpdateCheckResult result = CheckForUpdate(cfg, "1.9.0", mock_fetch);
    REQUIRE(result.ok);
    CHECK(result.used_atom_fallback);
    CHECK(result.update_available);
    CHECK(result.release.tag == "v2.0.0");
    CHECK(result.release.version == "2.0.0");
    CHECK(result.release.title == "Release 2.0.0 & Polish");
    CHECK(result.formatted_changelog == "- Faster startup");
    REQUIRE(fetched_urls.size() == 2u);
    CHECK(fetched_urls[0] == "https://api.github.com/repos/example/client/releases/latest");
    CHECK(fetched_urls[1] == "https://github.com/example/client/releases.atom");

    const auto atom_beta = ParseReleasesAtomXml(kAtomXml, "v", "beta");
    REQUIRE(atom_beta.has_value());
    CHECK(atom_beta->tag == "v2.1.0-beta.1");
    CHECK(atom_beta->title == "Beta 2.1.0 & Fixes");
}

TEST_CASE("updater: SHA-256 verification and SHA256SUMS parsing") {
    CHECK(VerifySha256Hex(AsBytes("abc"), kSampleSha256Abc));
    CHECK(VerifySha256Hex(AsBytes("abc"), "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"));
    CHECK(VerifySha256Hex(ByteSpan{}, kSampleSha256Empty));
    CHECK_FALSE(VerifySha256Hex(AsBytes("abd"), kSampleSha256Abc));
    CHECK_FALSE(VerifySha256Hex(AsBytes("abc"), "short-hash"));

    const Str sums = Str{"# release checksums\n"} + Str{kSampleSha256Empty} + "  empty.bin\n" + Str{kSampleSha256Abc} +
                     " *client-linux-x64.tar.gz\n";
    const auto found = ParseChecksumForAsset(sums, "client-linux-x64.tar.gz");
    REQUIRE(found.has_value());
    CHECK(*found == kSampleSha256Abc);
    CHECK_FALSE(ParseChecksumForAsset(sums, "missing.tar.gz").has_value());
}

TEST_CASE("updater: pending_update.toml round-trip and validation rejects bad hashes and traversal") {
    PendingUpdateRecord rec{};
    rec.version = "2.0.0";
    rec.tag = "v2.0.0";
    rec.staging_dir = "/var/opt/client/staging";
    rec.backup_dir = "/var/opt/client/backup";
    rec.archive_sha256 = "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD";
    rec.apply_on_next_launch = true;
    rec.forced = false;
    rec.channel = "STABLE";

    const Str serialized = SerializePendingUpdateToml(rec);
    const auto parsed = ParsePendingUpdateToml(serialized);
    REQUIRE(parsed.has_value());
    CHECK(parsed->version == "2.0.0");
    CHECK(parsed->tag == "v2.0.0");
    CHECK(parsed->staging_dir == "/var/opt/client/staging");
    CHECK(parsed->backup_dir == "/var/opt/client/backup");
    CHECK(parsed->archive_sha256 == kSampleSha256Abc);
    CHECK(parsed->apply_on_next_launch);
    CHECK_FALSE(parsed->forced);
    CHECK(parsed->channel == "stable");
    CHECK(ValidatePendingUpdate(*parsed).has_value());

    PendingUpdateRecord bad_sha = *parsed;
    bad_sha.archive_sha256 = "not-a-64-hex-digest";
    CHECK_FALSE(ValidatePendingUpdate(bad_sha).has_value());

    PendingUpdateRecord empty_dir = *parsed;
    empty_dir.staging_dir.clear();
    CHECK_FALSE(ValidatePendingUpdate(empty_dir).has_value());

    PendingUpdateRecord matching_dirs = *parsed;
    matching_dirs.backup_dir = matching_dirs.staging_dir + "/";
    CHECK_FALSE(ValidatePendingUpdate(matching_dirs).has_value());

    PendingUpdateRecord nested_dirs = *parsed;
    nested_dirs.backup_dir = nested_dirs.staging_dir + "/old";
    CHECK_FALSE(ValidatePendingUpdate(nested_dirs).has_value());

    PendingUpdateRecord traversal = *parsed;
    traversal.staging_dir = "/var/opt/client/../escape";
    CHECK_FALSE(ValidatePendingUpdate(traversal).has_value());
}

TEST_CASE("updater: component manifest TOML parsing and update planner") {
    const Str manifest_toml = "schema = 1\n"
                              "channel = \"stable\"\n\n"
                              "[[components]]\n"
                              "id = \"core-engine\"\n"
                              "kind = \"engine\"\n"
                              "version = \"2.0.0\"\n"
                              "target = \"linux-x64\"\n"
                              "url = \"https://example.invalid/engine-2.0.0.tar.gz\"\n"
                              "sha256 = \"" +
                              Str{kSampleSha256Abc} +
                              "\"\n"
                              "archive = true\n\n"
                              "[[components]]\n"
                              "id = \"sample-game\"\n"
                              "kind = \"game_module\"\n"
                              "version = \"1.2.0\"\n"
                              "target = \"linux-x64\"\n"
                              "abi_version = 2\n"
                              "url = \"https://example.invalid/libsample.so\"\n"
                              "sha256 = \"" +
                              Str{kSampleSha256Empty} +
                              "\"\n"
                              "destination = \"modules/libsample.so\"\n\n"
                              "[[components]]\n"
                              "id = \"hd-pack\"\n"
                              "kind = \"mod\"\n"
                              "version = \"1.0.0\"\n"
                              "url = \"https://example.invalid/hd-pack.pk4\"\n"
                              "sha256 = \"" +
                              Str{kSampleSha256Other} +
                              "\"\n\n"
                              "[[components]]\n"
                              "id = \"win-only\"\n"
                              "kind = \"engine\"\n"
                              "version = \"2.0.0\"\n"
                              "target = \"windows-x64\"\n"
                              "url = \"https://example.invalid/engine-win.zip\"\n"
                              "sha256 = \"" +
                              Str{kSampleSha256Abc} +
                              "\"\n"
                              "archive = true\n";

    const auto manifest = ParseComponentManifestToml(manifest_toml);
    REQUIRE(manifest.has_value());
    REQUIRE(manifest->components.size() == 4u);
    CHECK(manifest->components[1].abi_version == 2u);
    CHECK(manifest->components[2].destination == "hd-pack.pk4");

    const std::array<InstalledComponent, 2u> installed{{
        {.id = "core-engine", .kind = ComponentKind::Engine, .version = "1.9.0", .sha256 = Str{kSampleSha256Empty}},
        {.id = "hd-pack", .kind = ComponentKind::Mod, .version = "1.0.0", .sha256 = Str{kSampleSha256Other}},
    }};

    const ComponentUpdatePlan plan = PlanComponentUpdates(*manifest, installed, "linux-x64");
    REQUIRE(plan.ok);
    REQUIRE(plan.items.size() == 2u);
    CHECK(plan.items[0].entry.id == "core-engine");
    CHECK(plan.items[0].action == ComponentPlanAction::Upgrade);
    CHECK(plan.items[0].installed_version == "1.9.0");
    CHECK(plan.items[1].entry.id == "sample-game");
    CHECK(plan.items[1].action == ComponentPlanAction::Install);

    // Corrupted hash at same version schedules Repair.
    const std::array<InstalledComponent, 1u> corrupted{{
        {.id = "hd-pack", .kind = ComponentKind::Mod, .version = "1.0.0", .sha256 = Str{kSampleSha256Empty}},
    }};
    const std::array<ComponentKind, 1u> mod_filter{ComponentKind::Mod};
    const ComponentUpdatePlan repair_plan = PlanComponentUpdates(*manifest, corrupted, "linux-x64", {}, mod_filter);
    REQUIRE(repair_plan.ok);
    REQUIRE(repair_plan.items.size() == 1u);
    CHECK(repair_plan.items[0].action == ComponentPlanAction::Repair);

    // Rejects path traversal in destination.
    const Str bad_manifest = "schema = 1\n"
                             "[[components]]\n"
                             "id = \"bad-asset\"\n"
                             "kind = \"assets\"\n"
                             "version = \"1.0.0\"\n"
                             "url = \"https://example.invalid/a.bin\"\n"
                             "sha256 = \"" +
                             Str{kSampleSha256Abc} +
                             "\"\n"
                             "destination = \"../outside.bin\"\n";
    CHECK_FALSE(ParseComponentManifestToml(bad_manifest).has_value());
}

} // namespace
