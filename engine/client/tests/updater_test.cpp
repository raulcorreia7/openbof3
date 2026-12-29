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

constexpr StrView kShaAbc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
constexpr StrView kShaAbcUpper = "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD";
constexpr StrView kShaEmpty = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
constexpr StrView kShaOther = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

TEST_CASE("updater: semver, changelog formatting, SHA-256, and SHA256SUMS") {
    const auto p = ParseVersion("v2.4.1-beta.2+meta.99");
    REQUIRE(p.has_value());
    CHECK((p->major == 2u && p->minor == 4u && p->patch == 1u && p->tweak == 0u && p->prerelease == "beta.2" &&
           p->build_metadata == "meta.99" && p->IsPrerelease()));
    for (StrView bad : {"", "1..2", "1.0.0-", "1.2.3.4.5"}) CHECK_FALSE(ParseVersion(bad).has_value());

    CHECK((CompareVersions("1.0.0-alpha.1", "1.0.0-beta.1") < 0 &&
           CompareVersions("1.0.0-beta.2", "1.0.0-beta.10") < 0 && CompareVersions("1.0.0-rc.1", "1.0.0") < 0 &&
           CompareVersions("1.0.0", "1.0.0-rc.1") > 0 && CompareVersions("v1.2.0+abc1234", "1.2.0+def5678") == 0 &&
           CompareVersions("1.2.0", "1.10.0") < 0));
    CHECK((StripVersionBuildMetadata("1.4.2+build.42") == "1.4.2" &&
           StripVersionBuildMetadata("1.4.2-g1a2b3c4d") == "1.4.2" &&
           StripVersionBuildMetadata("1.4.2-beta.1") == "1.4.2-beta.1"));

    constexpr StrView kNotes =
        "## Highlights\n- Faster frame pacing (#412) `a1b2c3d4`\n* Improved gamepad mapping (#519)\n"
        "SHA-256: ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n"
        "Full Changelog: https://github.com/example/game/compare/v1.0.0...v1.1.0\n"
        "```text\ninternal build metadata\n```\n---\n- Download game-linux-x64.tar.gz\n- Crisp audio mixing\n";
    CHECK(FormatPlayerChangelog(kNotes) ==
          "Highlights\n- Faster frame pacing\n- Improved gamepad mapping\n- Crisp audio mixing");
    const Str trunc = FormatPlayerChangelog("- Caf\xC3\xA9 audio polish", 10u);
    CHECK((trunc.size() <= 10u && trunc.ends_with("...")));

    CHECK((VerifySha256Hex(AsBytes("abc"), kShaAbc) && VerifySha256Hex(AsBytes("abc"), kShaAbcUpper) &&
           VerifySha256Hex(ByteSpan{}, kShaEmpty) && !VerifySha256Hex(AsBytes("abd"), kShaAbc) &&
           !VerifySha256Hex(AsBytes("abc"), "short-hash")));
    CHECK((ConstantTimeSha256HexEqual(kShaAbc, kShaAbcUpper) && !ConstantTimeSha256HexEqual(kShaAbc, kShaEmpty) &&
           !ConstantTimeSha256HexEqual("not-hex", "not-hex") && !ConstantTimeSha256HexEqual(kShaAbc, "short")));

    const Str sums =
        "# release checksums\n" + Str{kShaEmpty} + "  empty.bin\n" + Str{kShaAbc} + " *client-linux-x64.tar.gz\n";
    const auto found = ParseChecksumForAsset(sums, "client-linux-x64.tar.gz");
    CHECK((found && *found == kShaAbc && !ParseChecksumForAsset(sums, "missing.tar.gz").has_value()));
}

TEST_CASE("updater: GitHub release JSON, Atom XML fallback, and attribute handling") {
    constexpr StrView kRel = R"json({
        "tag_name":"v1.5.0","name":"Release 1.5.0","draft":false,"prerelease":false,
        "body":"- Smoother camera transitions (#88)",
        "assets":[
            {"name":"client-1.5.0-windows-x64.zip","browser_download_url":"https://github.com/example/client/releases/download/v1.5.0/client-1.5.0-windows-x64.zip","size":1048576},
            {"name":"client-1.5.0-linux-x64.tar.gz","browser_download_url":"https://github.com/example/client/releases/download/v1.5.0/client-1.5.0-linux-x64.tar.gz","size":987654},
            {"name":"SHA256SUMS.txt","browser_download_url":"https://github.com/example/client/releases/download/v1.5.0/SHA256SUMS.txt","size":256}
        ]})json";
    const auto p = ParseGitHubReleaseJson(kRel, "linux-x64", "stable");
    REQUIRE((p && p->matched_asset));
    CHECK((p->tag == "v1.5.0" && p->version == "1.5.0" && p->title == "Release 1.5.0" &&
           p->matched_asset->name == "client-1.5.0-linux-x64.tar.gz" && p->matched_asset->size == 987654u &&
           p->checksum_url == "https://github.com/example/client/releases/download/v1.5.0/SHA256SUMS.txt"));

    constexpr StrView kArr =
        R"([{"tag_name":"v1.6.0-beta.1","name":"Beta 1","draft":false,"prerelease":true,"assets":[]},
                                 {"tag_name":"v1.5.0","name":"Stable 1.5","draft":false,"prerelease":false,"assets":[]}])";
    CHECK((ParseGitHubReleaseJson(kArr, {}, "stable")->tag == "v1.5.0" &&
           ParseGitHubReleaseJson(kArr, {}, "beta")->tag == "v1.6.0-beta.1"));

    constexpr StrView kAtom = R"(<?xml version="1.0" encoding="UTF-8"?><feed xmlns="http://www.w3.org/2005/Atom">
  <entry><id>tag:github.com,2008:Repository/1/v2.1.0-beta.1</id>
    <link rel="alternate" type="text/html" href="https://github.com/example/client/releases/tag/v2.1.0-beta.1"/>
    <title>Beta 2.1.0 &amp; Fixes</title><content type="html">- New shaders (#12)</content></entry>
  <entry><id>tag:github.com,2008:Repository/1/v2.0.0</id>
    <link rel="alternate" type="text/html" href="https://github.com/example/client/releases/tag/v2.0.0"/>
    <title>Release 2.0.0 &amp; Polish</title><content type="html">- Faster startup (#77)</content></entry>
</feed>)";
    std::vector<Str> urls;
    const UpdateFetchFn mock = [&](StrView url, usize) -> UpdateFetchResponse {
        urls.emplace_back(url);
        UpdateFetchResponse r{};
        if (url.find("api.github.com") != StrView::npos) {
            r.ok = false;
            r.status_code = kHttpStatusForbidden;
            r.error = "API rate limit exceeded";
            return r;
        }
        r.ok = true;
        r.status_code = kHttpStatusOk;
        r.body = Str{kAtom};
        return r;
    };
    UpdateSourceConfig cfg{};
    cfg.repository = "example/client";
    cfg.channel = "stable";
    cfg.target = "linux-x64";
    const auto res = CheckForUpdate(cfg, "1.9.0", mock);
    REQUIRE((res.ok && urls.size() == 2u));
    CHECK((res.used_atom_fallback && res.update_available && res.release.tag == "v2.0.0" &&
           res.release.version == "2.0.0" && res.release.title == "Release 2.0.0 & Polish" &&
           res.formatted_changelog == "- Faster startup" &&
           urls[0] == "https://api.github.com/repos/example/client/releases/latest" &&
           urls[1] == "https://github.com/example/client/releases.atom"));
    const auto beta = ParseReleasesAtomXml(kAtom, "v", "beta");
    REQUIRE(beta.has_value());
    CHECK((beta->tag == "v2.1.0-beta.1" && beta->title == "Beta 2.1.0 & Fixes"));

    constexpr StrView kAttrs = R"(<?xml version="1.0" encoding="UTF-8"?><feed xmlns="http://www.w3.org/2005/Atom">
  <entrymeta><title>ignore me</title></entrymeta><entry xmlns="http://www.w3.org/2005/Atom" xml:lang="en"/>
  <entry xmlns="http://www.w3.org/2005/Atom" xml:lang="en"><id>tag:github.com,2008:Repository/1/v3.4.0</id>
    <link rel="alternate" type="text/html" href="https://github.com/example/client/releases/tag/v3.4.0"/>
    <title xml:type="text">Release 3.4.0</title><content type="html">- Attribute support</content></entry></feed>)";
    const auto pa = ParseReleasesAtomXml(kAttrs, "v", "stable");
    REQUIRE(pa.has_value());
    CHECK((pa->tag == "v3.4.0" && pa->version == "3.4.0" && pa->title == "Release 3.4.0" &&
           pa->notes == "- Attribute support"));
}

TEST_CASE("updater: pending_update.toml round-trip, validation, and Windows case-folding") {
    PendingUpdateRecord rec{};
    rec.version = "2.0.0";
    rec.tag = "v2.0.0";
    rec.staging_dir = "/var/opt/client/staging";
    rec.backup_dir = "/var/opt/client/backup";
    rec.archive_sha256 = Str{kShaAbcUpper};
    rec.apply_on_next_launch = true;
    rec.forced = false;
    rec.channel = "STABLE";
    const auto parsed = ParsePendingUpdateToml(SerializePendingUpdateToml(rec));
    REQUIRE(parsed.has_value());
    CHECK((parsed->version == "2.0.0" && parsed->tag == "v2.0.0" && parsed->staging_dir == "/var/opt/client/staging" &&
           parsed->backup_dir == "/var/opt/client/backup" && parsed->archive_sha256 == kShaAbc &&
           parsed->apply_on_next_launch && !parsed->forced && parsed->channel == "stable" &&
           ValidatePendingUpdate(*parsed).has_value()));

    auto invalid = [&](auto mut) {
        auto r = *parsed;
        mut(r);
        CHECK_FALSE(ValidatePendingUpdate(r).has_value());
    };
    invalid([](auto& r) { r.archive_sha256 = "not-a-64-hex-digest"; });
    invalid([](auto& r) { r.staging_dir.clear(); });
    invalid([](auto& r) { r.backup_dir = r.staging_dir + "/"; });
    invalid([](auto& r) { r.backup_dir = r.staging_dir + "/old"; });
    invalid([](auto& r) { r.staging_dir = "/var/opt/client/../escape"; });
    invalid([](auto& r) {
        r.staging_dir = R"(C:\App\Staging)";
        r.backup_dir = "c:/app/staging";
    });
    invalid([](auto& r) {
        r.staging_dir = R"(C:\App\Staging)";
        r.backup_dir = "c:/app/staging/OLD";
    });
    invalid([](auto& r) {
        r.staging_dir = R"(\\Server\Share\Staging)";
        r.backup_dir = "//server/share/staging/backup";
    });

    auto posix = *parsed;
    posix.staging_dir = "/var/App/staging";
    posix.backup_dir = "/var/app/staging";
    CHECK(ValidatePendingUpdate(posix).has_value());
    auto unc = *parsed;
    unc.staging_dir = R"(\\Server\Share\staging)";
    unc.backup_dir = "/server/share/staging";
    CHECK(ValidatePendingUpdate(unc).has_value());
}

TEST_CASE("updater: component manifest TOML parsing and update planner") {
    const Str toml =
        "schema = 1\nchannel = \"stable\"\n\n"
        "[[components]]\nid = \"core-engine\"\nkind = \"engine\"\nversion = \"2.0.0\"\ntarget = \"linux-x64\"\n"
        "url = \"https://example.invalid/engine-2.0.0.tar.gz\"\nsha256 = \"" +
        Str{kShaAbc} +
        "\"\narchive = true\n\n"
        "[[components]]\nid = \"sample-game\"\nkind = \"game_module\"\nversion = \"1.2.0\"\ntarget = \"linux-x64\"\n"
        "abi_version = 2\nurl = \"https://example.invalid/libsample.so\"\nsha256 = \"" +
        Str{kShaEmpty} +
        "\"\ndestination = \"modules/libsample.so\"\n\n"
        "[[components]]\nid = \"hd-pack\"\nkind = \"mod\"\nversion = \"1.0.0\"\n"
        "url = \"https://example.invalid/hd-pack.zip\"\nsha256 = \"" +
        Str{kShaOther} +
        "\"\n\n"
        "[[components]]\nid = \"win-only\"\nkind = \"engine\"\nversion = \"2.0.0\"\ntarget = \"windows-x64\"\n"
        "url = \"https://example.invalid/engine-win.zip\"\nsha256 = \"" +
        Str{kShaAbc} + "\"\narchive = true\n";

    const auto manifest = ParseComponentManifestToml(toml, true);
    REQUIRE((manifest && manifest->components.size() == 4u));
    CHECK((manifest->components[1].abi_version == 2u && manifest->components[2].destination == "hd-pack.zip"));

    const Str legacy_mod = "schema = 1\n[[components]]\nid = \"legacy-pack\"\nkind = \"mod\"\nversion = \"1.0.0\"\n"
                           "url = \"https://example.invalid/legacy-pack.pk4\"\ndestination = \"legacy-pack.pk4\"\n"
                           "sha256 = \"" +
                           Str{kShaOther} + "\"\n";
    const auto legacy = ParseComponentManifestToml(legacy_mod, true);
    REQUIRE((legacy && legacy->components.size() == 1u));
    CHECK(legacy->components[0].destination == "legacy-pack.pk4");

    const Str bad_mod = "schema = 1\n[[components]]\nid = \"bad\"\nkind = \"mod\"\nversion = \"1.0.0\"\n"
                        "url = \"https://example.invalid/bad.bin\"\ndestination = \"bad.bin\"\nsha256 = \"" +
                        Str{kShaOther} + "\"\n";
    CHECK_FALSE(ParseComponentManifestToml(bad_mod, true).has_value());

    const std::array<InstalledComponent, 2u> installed{{
        {.id = "core-engine", .kind = ComponentKind::Engine, .version = "1.9.0", .sha256 = Str{kShaEmpty}},
        {.id = "hd-pack", .kind = ComponentKind::Mod, .version = "1.0.0", .sha256 = Str{kShaOther}},
    }};
    const auto plan = PlanComponentUpdates(*manifest, installed, "linux-x64", {}, {}, 2u, true);
    REQUIRE((plan.ok && plan.items.size() == 2u));
    CHECK((plan.items[0].entry.id == "core-engine" && plan.items[0].action == ComponentPlanAction::Upgrade &&
           plan.items[0].installed_version == "1.9.0" && plan.items[1].entry.id == "sample-game" &&
           plan.items[1].action == ComponentPlanAction::Install));

    const std::array<InstalledComponent, 1u> corrupted{
        {{.id = "hd-pack", .kind = ComponentKind::Mod, .version = "1.0.0", .sha256 = Str{kShaEmpty}}}};
    const std::array<ComponentKind, 1u> mod_filter{ComponentKind::Mod};
    const auto rep = PlanComponentUpdates(*manifest, corrupted, "linux-x64", {}, mod_filter, std::nullopt, true);
    REQUIRE((rep.ok && rep.items.size() == 1u && rep.items[0].action == ComponentPlanAction::Repair));

    const Str bad = "schema = 1\n[[components]]\nid = \"bad\"\nkind = \"assets\"\nversion = \"1.0.0\"\n"
                    "url = \"https://example.invalid/a.bin\"\nsha256 = \"" +
                    Str{kShaAbc} + "\"\ndestination = \"../outside.bin\"\n";
    CHECK_FALSE(ParseComponentManifestToml(bad, true).has_value());
    CHECK_FALSE(ParseComponentManifestToml(toml, false).has_value());
    CHECK_FALSE(PlanComponentUpdates(*manifest, installed, "linux-x64", {}, {}, 2u, false).ok);
    CHECK_FALSE(PlanComponentUpdates(*manifest, installed, "linux-x64", {}, {}, 1u, true).ok);
    auto no_abi = *manifest;
    no_abi.components[1].abi_version.reset();
    CHECK_FALSE(PlanComponentUpdates(no_abi, installed, "linux-x64", {}, {}, std::nullopt, true).ok);
}

TEST_CASE("updater: streaming byte cap, truncation, poisoned URLs, and redirect validation") {
    CHECK_FALSE(
        ParseGitHubReleaseJson(
            R"({"tag_name":"v2.0.0","assets":[{"name":"client-2.0.0-linux-x64.tar.gz","browser_download_url":"http://evil.example/client.tar.gz","size":100}]})",
            "linux-x64", "stable", false)
            .has_value());
    CHECK_FALSE(
        ParseGitHubReleaseJson(
            R"({"tag_name":"v2.0.0","assets":[{"name":"SHA256SUMS.txt","browser_download_url":"https://evil.example/SHA256SUMS.txt","size":64}]})",
            "linux-x64", "stable", false)
            .has_value());

    UpdateSourceConfig cfg{};
    cfg.repository = "example/client";
    cfg.channel = "stable";
    cfg.target = "linux-x64";
    auto mk_resp = [](Str body, Str final_url = {}, std::vector<Str> redir = {}, core::Opt<usize> exp_sz = std::nullopt,
                      bool trunc = false) {
        UpdateFetchResponse r{};
        r.ok = true;
        r.status_code = kHttpStatusOk;
        r.body = std::move(body);
        r.final_url = std::move(final_url);
        r.redirect_chain = std::move(redir);
        r.expected_size = exp_sz;
        r.truncated = trunc;
        return r;
    };
    const std::array<UpdateFetchResponse, 5> bad_responses{{
        mk_resp(R"({"tag_name":"v2.0.0","assets":[]})", "https://api.github.com/repos/example/client/releases/latest",
                {"http://evil.example/bounce"}),
        mk_resp(R"({"tag_name":"v2.0.0","assets":[]})", "https://evil.example/latest"),
        mk_resp(Str(kDefaultMaxMetadataBytes + 1u, 'x')),
        mk_resp(R"({"tag_name":"v2.0.0"})", {}, {}, std::nullopt, true),
        mk_resp(R"({"tag_name":"v2.0.0"})", {}, {}, 999u, false),
    }};
    for (const auto& resp : bad_responses)
        CHECK_FALSE(CheckForUpdate(cfg, "1.0.0", [&](StrView, usize) { return resp; }).ok);

    bool chunk_rejected = false;
    const auto stream_res =
        FetchBounded("https://api.github.com/test", 12u, false, [&](StrView, usize, const UpdateChunkFn& on_chunk) {
            const Str c1(8u, 'a');
            const Str c2(8u, 'b');
            if (on_chunk(AsBytes(c1)) && !on_chunk(AsBytes(c2))) chunk_rejected = true;
            return mk_resp({});
        });
    CHECK((!stream_res.has_value() && chunk_rejected));
}

TEST_CASE("updater: fail-closed signature verification, downgrade, and swapped staged bytes") {
    constexpr StrView kPayload = "abc";
    constexpr StrView kSig = "goodsig!";
    constexpr StrView kSigHex = "676f6f6473696721";
    constexpr StrView kBadSig = "bad-sig!";
    const SignedUpdateMetadata meta{.version = "2.0.0",
                                    .target_platform = "linux-x64",
                                    .component = "core-engine",
                                    .abi_version = 1u,
                                    .sha256_digest = Str{kShaAbc}};
    const auto canonical = CanonicalizeSignedUpdateMetadata(meta);
    REQUIRE(canonical.has_value());
    for (StrView tok : std::array<StrView, 5>{"version=2.0.0\n", "target_platform=linux-x64\n",
                                              "component=core-engine\n", "abi_version=1\n", kShaAbc})
        CHECK(canonical->find(tok) != Str::npos);

    const UpdateSignatureVerifyFn verify = [&](ByteSpan p, ByteSpan s) {
        return StrView{reinterpret_cast<const char*>(p.data()), p.size()} == *canonical &&
               StrView{reinterpret_cast<const char*>(s.data()), s.size()} == kSig;
    };
    bool committed = false;
    const UpdateApplyCommitFn commit = [&](const SignedUpdateMetadata&, ByteSpan) -> core::Expected<void, Str> {
        committed = true;
        return {};
    };

    const UpdateApplyRequest req{
        .metadata = meta, .current_version = "1.5.0", .payload = AsBytes(kPayload), .signature = AsBytes(kSig)};
    auto bad_sig = req;
    bad_sig.signature = AsBytes(kBadSig);
    auto down = req;
    down.current_version = "2.1.0";
    auto eq = req;
    eq.current_version = "2.0.0";
    CHECK((!ApplyUpdate(req, {}, commit, 1u) && !ApplyUpdate(bad_sig, verify, commit, 1u) &&
           !ApplyUpdate(down, verify, commit, 1u) && !ApplyUpdate(eq, verify, commit, 1u) &&
           !ApplyUpdate(req, verify, commit, 2u) && !committed));
    CHECK((ApplyUpdate(req, verify, commit, 1u).has_value() && committed));

    PendingUpdateRecord pending{.version = "2.0.0",
                                .tag = "v2.0.0",
                                .staging_dir = "/var/opt/client/staging",
                                .backup_dir = "/var/opt/client/backup",
                                .archive_sha256 = Str{kShaAbc},
                                .channel = "stable",
                                .target_platform = "linux-x64",
                                .component = "core-engine",
                                .abi_version = 1u,
                                .signature_hex = Str{kSigHex}};
    const auto rt = ParsePendingUpdateToml(SerializePendingUpdateToml(pending));
    REQUIRE((rt && rt->target_platform == "linux-x64" && rt->component == "core-engine" && rt->abi_version == 1u &&
             rt->signature_hex == kSigHex));

    bool staged_ok = false;
    const ApplyStagedCommitFn s_commit = [&](const PendingUpdateRecord&, ByteSpan) -> core::Expected<void, Str> {
        staged_ok = true;
        return {};
    };
    const ReadStagedBytesFn read_good = [&](StrView) -> core::Expected<Str, Str> { return Str{kPayload}; };
    const ReadStagedBytesFn read_swap = [&](StrView) -> core::Expected<Str, Str> { return Str{"abd"}; };
    auto bad_p = *rt;
    bad_p.signature_hex = "6261642d73696721";
    CHECK((!ApplyPendingUpdate(*rt, "1.5.0", {}, read_good, s_commit, 1u) &&
           !ApplyPendingUpdate(bad_p, "1.5.0", verify, read_good, s_commit, 1u) &&
           !ApplyPendingUpdate(*rt, "2.5.0", verify, read_good, s_commit, 1u) &&
           !ApplyPendingUpdate(*rt, "1.5.0", verify, read_swap, s_commit, 1u) && !staged_ok));
    CHECK((ApplyPendingUpdate(*rt, "1.5.0", verify, read_good, s_commit, 1u).has_value() && staged_ok));
}

} // namespace
