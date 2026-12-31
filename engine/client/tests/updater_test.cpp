#include <engine/client/settings/preview_session.hpp>
#include <engine/client/updater/mod_store.hpp>
#include <engine/client/updater/mod_store_service.hpp>
#include <engine/client/updater/updater.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/zip/writer.hpp>

#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <span>
#include <system_error>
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

struct ScopedTempDir {
    std::filesystem::path path;

    explicit ScopedTempDir(StrView suffix) {
        path = std::filesystem::temp_directory_path() / ("engine-updater-test-" + Str{suffix});
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }

    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

Str BuildTestModZip(StrView manifest_name, StrView manifest_body) {
    const std::array<io::ZipWriteEntry, 2u> entries{{
        {.path = manifest_name, .data = AsBytes(manifest_body), .compression = io::ZipCompression::Stored},
        {.path = "assets/readme.txt", .data = AsBytes("hello-mod"), .compression = io::ZipCompression::Deflate},
    }};
    const auto zipped = io::WriteZipBytes(entries);
    REQUIRE(zipped.has_value());
    return Str{reinterpret_cast<const core::c8*>(zipped->data()), zipped->size()};
}

Str ReadBinaryFile(const std::filesystem::path& file_path) {
    std::ifstream in(file_path, std::ios::binary);
    REQUIRE(in.is_open());
    return Str{std::istreambuf_iterator<core::c8>{in}, std::istreambuf_iterator<core::c8>{}};
}

void WriteBinaryFile(const std::filesystem::path& file_path, StrView bytes) {
    std::error_code ec;
    std::filesystem::create_directories(file_path.parent_path(), ec);
    std::ofstream out(file_path, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    REQUIRE(out.good());
}

TEST_CASE("settings: DisplayPreviewSession scope, compare hold, apply, revert, and demo burst") {
    using client::settings::ClientSettings;
    using client::settings::DisplayPreviewSession;
    using client::settings::IsLivePreviewPage;
    using client::settings::OwnsDisplayDraft;

    for (StrView page : {"display", "display.video", "display.lighting"}) {
        CHECK(IsLivePreviewPage(page));
        CHECK(OwnsDisplayDraft(page));
    }
    for (StrView page : {"system.mods", "system.mod_store", "mod.hd_pack"}) {
        CHECK(IsLivePreviewPage(page));
        CHECK_FALSE(OwnsDisplayDraft(page));
    }
    for (StrView page : {"audio", "gameplay", "system", "system.updates", "display.", "mod.", ""}) {
        CHECK_FALSE(IsLivePreviewPage(page));
        CHECK_FALSE(OwnsDisplayDraft(page));
    }

    constexpr core::u32 kOrigW = 1280u;
    constexpr core::u32 kOrigH = 720u;
    constexpr core::u32 kNewW = 1920u;
    constexpr core::u32 kNewH = 1080u;
    constexpr core::f32 kOrigVolume = 0.65f;
    constexpr core::f32 kLiveVolume = 0.25f;
    constexpr core::u32 kFastForwardOrig = 6u;
    constexpr core::i32 kBloomDraft = 2;
    constexpr core::i32 kHudOpacityDraft = 80;
    constexpr core::i32 kOpeningTierDraft = 3;

    ClientSettings persisted{};
    persisted.video.bloom = 0;
    persisted.video.window_width = kOrigW;
    persisted.video.window_height = kOrigH;
    persisted.ui.hud_opacity = client::settings::kDefaultHudOpacity;
    persisted.gameplay.opening_movie_tier = 1;
    persisted.gameplay.input_display = false;
    persisted.gameplay.info_panel = false;
    persisted.audio.volume = kOrigVolume;
    persisted.assist.fast_run = true;
    persisted.mods.allow_native_mods = false;
    persisted.debug.developer_mode = true;
    persisted.gameplay.fast_forward_speed = kFastForwardOrig;

    DisplayPreviewSession session{};
    CHECK_FALSE(session.Active());
    CHECK_FALSE(session.Apply(persisted));

    session.Begin(persisted, core::UVec2{kOrigW, kOrigH});
    CHECK(session.Active());
    CHECK_FALSE(session.CompareHeld());
    CHECK_FALSE(session.SuppressesConfirmAndSearch());
    CHECK_FALSE(session.HasUnappliedChanges());
    CHECK(session.AllowDemoBurst());
    CHECK_FALSE(session.Apply(persisted));

    session.Draft().video.bloom = kBloomDraft;
    session.Draft().ui.hud_opacity = kHudOpacityDraft;
    session.Draft().gameplay.opening_movie_tier = kOpeningTierDraft;
    session.Draft().gameplay.input_display = true;
    session.Draft().gameplay.info_panel = true;
    session.Draft().audio.volume = kLiveVolume;
    session.Draft().assist.fast_run = false;
    CHECK(session.HasUnappliedChanges());
    CHECK(session.EffectiveSettings().video.bloom == kBloomDraft);

    session.SetCompareHeld(true);
    CHECK(session.CompareHeld());
    CHECK(session.SuppressesConfirmAndSearch());
    CHECK(session.EffectiveSettings().video.bloom == 0);
    CHECK(session.EffectiveSettings().ui.hud_opacity == client::settings::kDefaultHudOpacity);
    CHECK(session.EffectiveSettings().gameplay.opening_movie_tier == 1);
    CHECK_FALSE(session.EffectiveSettings().gameplay.input_display);

    // Apply while compare is held still commits draft once and leaves unrelated slices untouched.
    core::u32 save_count = 0u;
    if (session.Apply(persisted)) ++save_count;
    if (session.Apply(persisted)) ++save_count;
    CHECK(save_count == 1u);
    CHECK_FALSE(session.HasUnappliedChanges());
    CHECK(persisted.video.bloom == kBloomDraft);
    CHECK(persisted.ui.hud_opacity == kHudOpacityDraft);
    CHECK(persisted.gameplay.opening_movie_tier == kOpeningTierDraft);
    CHECK(persisted.gameplay.input_display);
    CHECK(persisted.gameplay.info_panel);
    CHECK(persisted.audio.volume == doctest::Approx(kOrigVolume));
    CHECK(persisted.assist.fast_run);
    CHECK(persisted.debug.developer_mode);
    CHECK(persisted.gameplay.fast_forward_speed == kFastForwardOrig);

    session.SetCompareHeld(false);
    CHECK_FALSE(session.CompareHeld());
    CHECK_FALSE(session.SuppressesConfirmAndSearch());

    // Demo burst suppression under flash_reduction and reduced_motion.
    session.Draft().ui.flash_reduction = true;
    CHECK_FALSE(session.AllowDemoBurst());
    session.SetCompareHeld(true);
    CHECK(session.AllowDemoBurst());
    session.SetCompareHeld(false);
    session.Draft().ui.flash_reduction = false;
    session.Draft().video.reduced_motion = true;
    CHECK_FALSE(session.AllowDemoBurst());
    session.Draft().video.reduced_motion = false;
    CHECK(session.AllowDemoBurst());

    // Revert restores original display slice and window size with 0 saves and untouched unrelated fields.
    constexpr core::i32 kTempHudOpacity = 10;
    constexpr core::u32 kTempFastForward = 9u;
    ClientSettings live = persisted;
    core::UVec2 live_window{kOrigW, kOrigH};
    session.Begin(persisted, live_window);
    session.Draft().video.bloom = 0;
    session.Draft().ui.hud_opacity = kTempHudOpacity;
    live.video.bloom = 0;
    live.ui.hud_opacity = kTempHudOpacity;
    live.gameplay.opening_movie_tier = 0;
    live.audio.volume = kLiveVolume;
    live.assist.fast_run = false;
    live.gameplay.fast_forward_speed = kTempFastForward;
    live_window = core::UVec2{kNewW, kNewH};

    session.Revert(live, live_window);
    CHECK_FALSE(session.Active());
    CHECK_FALSE(session.CompareHeld());
    CHECK(live.video.bloom == kBloomDraft);
    CHECK(live.ui.hud_opacity == kHudOpacityDraft);
    CHECK(live.gameplay.opening_movie_tier == kOpeningTierDraft);
    CHECK(live_window == core::UVec2{kOrigW, kOrigH});
    CHECK(live.audio.volume == doctest::Approx(kLiveVolume));
    CHECK_FALSE(live.assist.fast_run);
    CHECK(live.gameplay.fast_forward_speed == kTempFastForward);
}

TEST_CASE("updater: mod store URL policy, uncapped catalogs, and summary") {
    CHECK(ValidateModStoreUrl("https://github.com/example/mods/releases/download/v1.0/pack.zip", false).has_value());
    CHECK(ValidateModStoreUrl("https://raw.githubusercontent.com/example/mods/main/catalog.json", false).has_value());
    CHECK_FALSE(ValidateModStoreUrl("https://custom.example/pack.zip", false).has_value());
    CHECK(ValidateModStoreUrl("https://custom.example/pack.zip", true).has_value());

    // Loopback HTTP and local file:// URIs require custom-source opt-in.
    CHECK_FALSE(ValidateModStoreUrl("http://127.0.0.1:8080/catalog.toml", false).has_value());
    CHECK(ValidateModStoreUrl("http://127.0.0.1:8080/catalog.toml", true).has_value());
    CHECK(ValidateModStoreUrl("http://localhost:9000/pack.pk4", true).has_value());
    CHECK(ValidateModStoreUrl("http://[::1]:8080/pack.zip", true).has_value());
    CHECK_FALSE(ValidateModStoreUrl("file:///opt/mods/catalog.toml", false).has_value());
    CHECK(ValidateModStoreUrl("file:///opt/mods/catalog.toml", true).has_value());
    CHECK(ValidateModStoreUrl("file://localhost/opt/mods/pack.pk4", true).has_value());

    for (StrView bad : {
             "http://github.com/example/pack.zip",
             "http://192.168.1.10/pack.zip",
             "file://evil.example/share/pack.zip",
             "file:///opt/mods/../secret.zip",
             "file:///opt/mods/%2e%2e/secret.zip",
             "file:///opt/mods/pack.zip?query=1",
             "https://github.com/example/../secret.zip",
             "https://github.com/example/%2e%2e/secret.zip",
             "https://github.com/example/my pack.zip",
             "https://github.com/example/pack.zip#frag",
             "https://github.com/example/pack.zip\n",
         }) {
        CHECK_FALSE(ValidateModStoreUrl(bad, true).has_value());
    }

    const Str catalog_json = std::format(
        R"json({{"mods":[
            {{"id":"hd-ui","name":"HD UI","version":"1.2.0","category":"ui",
              "download_url":"https://github.com/example/mods/releases/download/v1.2.0/mod-hd-ui.zip",
              "sha256":"{}","size_bytes":1024,"min_engine_version":"1.0.0",
              "dependencies":["base-pack"],"default_enabled":true,"has_native_payload":false}},
            {{"id":"audio-pack","name":"Audio Pack","version":"2.0.0","category":"audio",
              "download_url":"https://github.com/example/mods/releases/download/v2.0.0/mod-audio-pack.zip",
              "sha256":"{}","size_bytes":2048}}
        ]}})json",
        kShaAbcUpper, kShaEmpty);
    const auto catalog = ParseModCatalogJson(catalog_json);
    REQUIRE((catalog && catalog->size() == 2u));
    CHECK(((*catalog)[0].id == "hd-ui" && (*catalog)[0].sha256 == kShaAbc && (*catalog)[0].default_enabled &&
           (*catalog)[0].dependencies.size() == 1u && (*catalog)[0].dependencies[0] == "base-pack"));

    const std::array<InstalledModInfo, 2u> installed{{
        {.id = "hd-ui", .version = "1.1.0", .sha256 = Str{kShaOther}, .enabled = true},
        {.id = "audio-pack", .version = "2.0.0", .sha256 = Str{kShaEmpty}, .enabled = true},
    }};
    const ModStoreSummary all_summary = ComputeModStoreSummary(installed, *catalog);
    CHECK((all_summary.installed_count == 2u && all_summary.update_available_count == 1u &&
           all_summary.updatable_ids.size() == 1u && all_summary.updatable_ids[0] == "hd-ui"));
    const ModStoreSummary audio_summary = ComputeModStoreSummary(installed, *catalog, "audio");
    CHECK((audio_summary.installed_count == 1u && audio_summary.update_available_count == 0u &&
           audio_summary.updatable_ids.empty()));

    // Artificial 256 MiB and 512-entry caps are removed: large texture packs and large indexes parse cleanly.
    constexpr core::u64 kFourGiB = core::u64{4u} << 30u;
    const Str large_pack_json = std::format(
        R"json({{"mods":[{{"id":"hd-textures-4k","version":"1.0.0","download_url":"https://github.com/a/b.zip","sha256":"{}","size_bytes":{}}}]}})json",
        kShaAbc, kFourGiB);
    const auto large_pack = ParseModCatalogJson(large_pack_json);
    REQUIRE((large_pack && large_pack->size() == 1u && (*large_pack)[0].size_bytes == kFourGiB));

    constexpr usize kLargeCatalogCount = 600u;
    Str large_catalog = R"({"mods":[)";
    for (usize i = 0u; i < kLargeCatalogCount; ++i) {
        if (i > 0u) large_catalog += ',';
        large_catalog += std::format(
            R"({{"id":"pack-{}","version":"1.0.0","download_url":"https://github.com/a/p.zip","sha256":"{}","size_bytes":16}})",
            i, kShaAbc);
    }
    large_catalog += "]}";
    const auto parsed_large = ParseModCatalogJson(large_catalog);
    REQUIRE((parsed_large && parsed_large->size() == kLargeCatalogCount));

    // Zero-byte entries and unsafe CWE-22 mod IDs remain strictly rejected.
    const Str zero_size_json = std::format(
        R"json({{"mods":[{{"id":"zero","version":"1.0.0","download_url":"https://github.com/a/b.zip","sha256":"{}","size_bytes":0}}]}})json",
        kShaAbc);
    CHECK_FALSE(ParseModCatalogJson(zero_size_json).has_value());

    const Str bad_id_json = std::format(
        R"json({{"mods":[{{"id":"../escape","version":"1.0.0","download_url":"https://github.com/a/b.zip","sha256":"{}","size_bytes":64}}]}})json",
        kShaAbc);
    CHECK_FALSE(ParseModCatalogJson(bad_id_json).has_value());
    CHECK_FALSE(IsSafeModId(".leading"));
    CHECK_FALSE(IsSafeModId("trailing."));
    CHECK(IsSafeModId("core.enhanced_modern-1"));
}

TEST_CASE("updater: unified schema-1 catalog.toml, catalog.json, auto-detect, and relative URL resolution") {
    const Str toml_catalog = std::format("schema = 1\nversion = 1\n\n"
                                         "[[packs]]\n"
                                         "id = \"core.modern\"\n"
                                         "name = \"Modern Rules\"\n"
                                         "description = \"Optional combat tuning\"\n"
                                         "version = \"1.2.0\"\n"
                                         "category = \"gameplay\"\n"
                                         "min_engine_version = \"1.0.0\"\n"
                                         "default_enabled = true\n"
                                         "restart_required = true\n"
                                         "url = \"packs/modern.pk4\"\n"
                                         "preview_url = \"previews/modern.webp\"\n"
                                         "sha256 = \"{}\"\n"
                                         "bytes = 4096\n"
                                         "dependencies = [\"core.base\"]\n"
                                         "conflicts = [\"core.classic\"]\n"
                                         "tags = [\"balance\", \"qol\"]\n\n"
                                         "[[packs]]\n"
                                         "id = \"core.base\"\n"
                                         "name = \"Base Pack\"\n"
                                         "version = \"1.0.0\"\n"
                                         "category = \"core\"\n"
                                         "url = \"http://127.0.0.1:8080/base.zip\"\n"
                                         "sha256 = \"{}\"\n"
                                         "bytes = 2048\n",
                                         kShaAbcUpper, kShaEmpty);

    const auto parsed_toml = ParseModCatalogToml(toml_catalog, "https://mods.example.org/store/catalog.toml");
    REQUIRE((parsed_toml && parsed_toml->size() == 2u));
    const ModCatalogEntry& modern = (*parsed_toml)[0];
    CHECK((modern.id == "core.modern" && modern.name == "Modern Rules" &&
           modern.description == "Optional combat tuning" && modern.version == "1.2.0" &&
           modern.category == "gameplay" && modern.min_engine_version == "1.0.0" && modern.default_enabled &&
           modern.restart_required && modern.download_url == "https://mods.example.org/store/packs/modern.pk4" &&
           modern.preview_url == "https://mods.example.org/store/previews/modern.webp" && modern.sha256 == kShaAbc &&
           modern.size_bytes == 4096u && modern.dependencies.size() == 1u && modern.dependencies[0] == "core.base" &&
           modern.conflicts.size() == 1u && modern.conflicts[0] == "core.classic" && modern.tags.size() == 2u));
    CHECK((*parsed_toml)[1].download_url == "http://127.0.0.1:8080/base.zip");

    // Auto-detecting ParseModCatalog handles both TOML and UTF-8 BOM JSON with relative URL resolution.
    const auto auto_toml = ParseModCatalog(toml_catalog, "file:///opt/store/catalog.toml");
    REQUIRE((auto_toml && auto_toml->size() == 2u));
    CHECK((*auto_toml)[0].download_url == "file:///opt/store/packs/modern.pk4");

    const Str rel_json = std::format(
        "\xEF\xBB\xBF{{\"packs\":[{{\"id\":\"ui-hd\",\"name\":\"HD UI\",\"description\":\"Crisp frames\","
        "\"version\":\"2.0.0\",\"category\":\"ui\",\"url\":\"ui-hd.zip\",\"preview_url\":\"ui-hd.png\","
        "\"sha256\":\"{}\",\"bytes\":512,\"conflicts\":[\"ui-retro\"],\"tags\":[\"hd\"],\"restart_required\":true}}]}}",
        kShaAbc);
    const auto auto_json = ParseModCatalog(rel_json, "http://127.0.0.1:8080/index/catalog.json");
    REQUIRE((auto_json && auto_json->size() == 1u));
    CHECK(((*auto_json)[0].download_url == "http://127.0.0.1:8080/index/ui-hd.zip" &&
           (*auto_json)[0].preview_url == "http://127.0.0.1:8080/index/ui-hd.png" &&
           (*auto_json)[0].description == "Crisp frames" && (*auto_json)[0].restart_required &&
           (*auto_json)[0].conflicts.size() == 1u && (*auto_json)[0].tags.size() == 1u));

    // Reject missing schema, wrong schema, relative traversal, and missing base URL.
    CHECK_FALSE(ParseModCatalogToml("[[packs]]\nid = \"a\"\n").has_value());
    CHECK_FALSE(ParseModCatalogToml("schema = 2\n[[packs]]\n").has_value());
    CHECK_FALSE(ResolveModStoreUrl("../escape.zip", "https://mods.example.org/dir/catalog.toml").has_value());
    CHECK_FALSE(ResolveModStoreUrl("/etc/passwd", "https://mods.example.org/dir/catalog.toml").has_value());
    CHECK_FALSE(ResolveModStoreUrl("pack.zip", "").has_value());

    const Str file_uri = PathToModStoreFileUri("/opt/my mods/catalog.toml");
    CHECK(file_uri.find("%20") != Str::npos);
    const auto roundtrip_path = ResolveModStoreFileUri(file_uri);
    REQUIRE(roundtrip_path.has_value());
    CHECK(roundtrip_path->ends_with("/opt/my mods/catalog.toml"));
}

TEST_CASE(
    "updater: ModStoreService multi-catalog merge, dependency/conflict plan, batch rollback, and mod_state.toml") {
    const ScopedTempDir tmp{"mod-store-service"};
    const std::filesystem::path mods_dir = tmp.path / "mods";
    const std::filesystem::path catalog_dir = tmp.path / "local-store";
    const std::filesystem::path dir_pack = catalog_dir / "local_rules";

    // Build test archives (both .zip with pack.toml and .pk4 with mod.toml).
    const Str zip_a_v1 =
        BuildTestModZip("pack.toml", "[pack]\nid = \"dep-a\"\nversion = \"1.0.0\"\ntitle = \"Dep A\"\n");
    const Str zip_a_v2 =
        BuildTestModZip("pack.toml", "[pack]\nid = \"dep-a\"\nversion = \"2.0.0\"\ntitle = \"Dep A\"\n");
    const Str pk4_b_v1 = BuildTestModZip(
        "mod.toml", "schema = 1\nid = \"mid-b\"\nname = \"Mid B\"\nversion = \"1.0.0\"\ncategory = \"gameplay\"\n");
    const Str zip_c_v1 =
        BuildTestModZip("pack.toml", "[pack]\nid = \"top-c\"\nversion = \"1.0.0\"\ntitle = \"Top C\"\n");
    const Str zip_alt_v1 =
        BuildTestModZip("pack.toml", "[pack]\nid = \"alt-conflict\"\nversion = \"1.0.0\"\ntitle = \"Alt Conflict\"\n");

    const Str sha_a1 = core::Sha256Hex(AsBytes(zip_a_v1));
    const Str sha_a2 = core::Sha256Hex(AsBytes(zip_a_v2));
    const Str sha_b1 = core::Sha256Hex(AsBytes(pk4_b_v1));
    const Str sha_c1 = core::Sha256Hex(AsBytes(zip_c_v1));
    const Str sha_alt = core::Sha256Hex(AsBytes(zip_alt_v1));

    // Pre-drop a legacy .pk4 archive into mods_dir to verify transparent .pk4 scanning.
    WriteBinaryFile(
        mods_dir / "legacy-solo.pk4",
        BuildTestModZip("mod.toml", "schema = 1\nid = \"legacy-solo\"\nname = \"Legacy Solo\"\nversion = \"1.0.0\"\n"));

    bool serve_v2_a = false;
    bool corrupt_top_c = false;

    const Str primary_toml_v1 = std::format(
        "schema = 1\n\n"
        "[[packs]]\nid = \"dep-a\"\nname = \"Dep A\"\nversion = \"1.0.0\"\ncategory = \"core\"\n"
        "url = \"dep-a.zip\"\nsha256 = \"{}\"\nbytes = {}\ntags = [\"foundation\"]\n\n"
        "[[packs]]\nid = \"mid-b\"\nname = \"Mid B\"\nversion = \"1.0.0\"\ncategory = \"gameplay\"\n"
        "url = \"mid-b.pk4\"\nsha256 = \"{}\"\nbytes = {}\ndependencies = [\"dep-a\"]\n\n"
        "[[packs]]\nid = \"top-c\"\nname = \"Top C\"\nversion = \"1.0.0\"\ncategory = \"gameplay\"\n"
        "url = \"top-c.zip\"\nsha256 = \"{}\"\nbytes = {}\ndependencies = [\"mid-b\"]\n\n"
        "[[packs]]\nid = \"alt-conflict\"\nname = \"Alt Conflict\"\nversion = \"1.0.0\"\ncategory = \"gameplay\"\n"
        "url = \"alt-conflict.zip\"\nsha256 = \"{}\"\nbytes = {}\nconflicts = [\"top-c\"]\n\n"
        "[[packs]]\nid = \"future-mod\"\nname = \"Future\"\nversion = \"1.0.0\"\ncategory = \"visual\"\n"
        "min_engine_version = \"9.0.0\"\nurl = \"future.zip\"\nsha256 = \"{}\"\nbytes = 16\n\n"
        "[[packs]]\nid = \"cyc-x\"\nname = \"Cycle X\"\nversion = \"1.0.0\"\nurl = \"cx.zip\"\n"
        "sha256 = \"{}\"\nbytes = 16\ndependencies = [\"cyc-y\"]\n\n"
        "[[packs]]\nid = \"cyc-y\"\nname = \"Cycle Y\"\nversion = \"1.0.0\"\nurl = \"cy.zip\"\n"
        "sha256 = \"{}\"\nbytes = 16\ndependencies = [\"cyc-x\"]\n",
        sha_a1, zip_a_v1.size(), sha_b1, pk4_b_v1.size(), sha_c1, zip_c_v1.size(), sha_alt, zip_alt_v1.size(), kShaAbc,
        kShaAbc, kShaAbc);

    const Str primary_toml_v2 =
        std::format("schema = 1\n\n"
                    "[[packs]]\nid = \"dep-a\"\nname = \"Dep A\"\nversion = \"2.0.0\"\ncategory = \"core\"\n"
                    "url = \"dep-a-v2.zip\"\nsha256 = \"{}\"\nbytes = {}\n\n"
                    "[[packs]]\nid = \"mid-b\"\nname = \"Mid B\"\nversion = \"1.0.0\"\ncategory = \"gameplay\"\n"
                    "url = \"mid-b.pk4\"\nsha256 = \"{}\"\nbytes = {}\ndependencies = [\"dep-a\"]\n\n"
                    "[[packs]]\nid = \"top-c\"\nname = \"Top C\"\nversion = \"1.0.0\"\ncategory = \"gameplay\"\n"
                    "url = \"top-c.zip\"\nsha256 = \"{}\"\nbytes = {}\ndependencies = [\"mid-b\"]\n",
                    sha_a2, zip_a_v2.size(), sha_b1, pk4_b_v1.size(), sha_c1, zip_c_v1.size());

    // Secondary JSON catalog contains a duplicate "dep-a" (primary wins!) plus a unique "extra-ui".
    const Str zip_ui = BuildTestModZip("pack.toml", "id = \"extra-ui\"\nversion = \"1.0.0\"\n");
    const Str secondary_json = std::format(
        R"json({{"packs":[
            {{"id":"dep-a","name":"Shadow Dep A","version":"9.9.9","url":"shadow.zip","sha256":"{}","bytes":16}},
            {{"id":"extra-ui","name":"Extra UI","description":"Clean menus","version":"1.0.0","category":"ui",
              "url":"extra-ui.zip","sha256":"{}","bytes":{},"tags":["hud"]}}
        ]}})json",
        kShaOther, core::Sha256Hex(AsBytes(zip_ui)), zip_ui.size());

    const UpdateFetchFn mock_fetch = [&](StrView url, usize) -> UpdateFetchResponse {
        UpdateFetchResponse r{};
        r.final_url = Str{url};
        if (url == "https://mods.example.org/primary/catalog.toml") {
            r.ok = true;
            r.status_code = kHttpStatusOk;
            r.body = serve_v2_a ? primary_toml_v2 : primary_toml_v1;
        } else if (url == "https://mods.example.org/secondary/catalog.json") {
            r.ok = true;
            r.status_code = kHttpStatusOk;
            r.body = secondary_json;
        } else if (url == "https://mods.example.org/primary/dep-a.zip") {
            r.ok = true;
            r.status_code = kHttpStatusOk;
            r.body = zip_a_v1;
        } else if (url == "https://mods.example.org/primary/dep-a-v2.zip") {
            r.ok = true;
            r.status_code = kHttpStatusOk;
            r.body = zip_a_v2;
        } else if (url == "https://mods.example.org/primary/mid-b.pk4") {
            r.ok = true;
            r.status_code = kHttpStatusOk;
            r.body = pk4_b_v1;
        } else if (url == "https://mods.example.org/primary/top-c.zip") {
            r.ok = true;
            r.status_code = kHttpStatusOk;
            r.body = zip_c_v1;
            if (corrupt_top_c) r.body.back() ^= static_cast<core::c8>(0x55);
        } else if (url == "https://mods.example.org/primary/alt-conflict.zip") {
            r.ok = true;
            r.status_code = kHttpStatusOk;
            r.body = zip_alt_v1;
        } else if (url == "https://mods.example.org/secondary/extra-ui.zip") {
            r.ok = true;
            r.status_code = kHttpStatusOk;
            r.body = zip_ui;
        } else {
            r.ok = false;
            r.error = "not found";
        }
        return r;
    };

    ModStoreService service{ModStoreConfig{
        .mods_dir = mods_dir.string(),
        .engine_version = "1.4.0",
        .catalogs =
            {
                {.url = "https://mods.example.org/primary/catalog.toml", .allow_custom_source = true},
                {.url = "https://mods.example.org/secondary/catalog.json", .allow_custom_source = true},
                {.url = "https://mods.example.org/broken/catalog.toml", .allow_custom_source = true},
            },
        .fetch_fn = mock_fetch,
        .allow_custom_sources = true,
    }};

    REQUIRE(service.ScanInstalled().has_value());
    REQUIRE(service.InstalledMods().size() == 1u);
    CHECK((service.InstalledMods()[0].id == "legacy-solo" && service.InstalledMods()[0].is_legacy_pk4));

    const auto refreshed = service.RefreshCatalogs();
    REQUIRE((refreshed.ok && refreshed.catalogs_loaded == 2u && refreshed.errors.size() == 1u));
    // Primary catalog wins over secondary shadow entry for "dep-a".
    REQUIRE(service.FindCatalogEntry("dep-a") != nullptr);
    CHECK((service.FindCatalogEntry("dep-a")->version == "1.0.0" && service.FindCatalogEntry("extra-ui") != nullptr));

    // Query filtering by category, search tag, and incompatible status.
    CHECK(service.Categories().size() == 4u);
    const auto ui_items = service.Query({.category = "ui"});
    REQUIRE((ui_items.size() == 1u && ui_items[0].entry.id == "extra-ui"));
    const auto tag_items = service.Query({.search_text = "foundation"});
    REQUIRE((tag_items.size() == 1u && tag_items[0].entry.id == "dep-a"));
    const auto incompat_items = service.Query({.status_filter = ModStoreItemStatus::Incompatible});
    REQUIRE((incompat_items.size() == 1u && incompat_items[0].entry.id == "future-mod"));

    // Dependency resolution: top-c -> mid-b -> dep-a in exact topological order.
    const std::array<Str, 1u> req_top{"top-c"};
    const auto plan = service.ResolveInstallPlan(req_top);
    REQUIRE(plan.has_value());
    REQUIRE(plan->ordered_ids.size() == 3u);
    CHECK((plan->ordered_ids[0] == "dep-a" && plan->ordered_ids[1] == "mid-b" && plan->ordered_ids[2] == "top-c"));
    CHECK(plan->auto_added_dependencies.size() == 2u);

    // Cycle, conflict, and min_engine_version incompatibility are rejected cleanly.
    const std::array<Str, 1u> req_cyc{"cyc-x"};
    const std::array<Str, 2u> req_conflict{"top-c", "alt-conflict"};
    const std::array<Str, 1u> req_future{"future-mod"};
    CHECK_FALSE(service.ResolveInstallPlan(req_cyc).has_value());
    CHECK_FALSE(service.ResolveInstallPlan(req_conflict).has_value());
    CHECK_FALSE(service.ResolveInstallPlan(req_future).has_value());

    // Atomic batch rollback: corrupt top-c fails mid-batch and rolls back dep-a & mid-b completely!
    corrupt_top_c = true;
    CHECK(service.ToggleSelected("top-c"));
    CHECK(service.IsSelected("top-c"));
    const auto failed_batch = service.InstallSelected();
    CHECK((!failed_batch.ok && failed_batch.rolled_back));
    CHECK((service.FindInstalled("dep-a") == nullptr && service.FindInstalled("mid-b") == nullptr &&
           service.FindInstalled("top-c") == nullptr && service.FindInstalled("legacy-solo") != nullptr));

    // Retry with valid bytes: pick-and-choose selection installs top-c + mid-b + dep-a cleanly.
    corrupt_top_c = false;
    service.SetSelected("extra-ui", true);
    const auto ok_batch = service.InstallSelected();
    REQUIRE((ok_batch.ok && !ok_batch.rolled_back && ok_batch.installed.size() == 4u));
    CHECK((service.SelectedIds().empty() && service.FindInstalled("dep-a") != nullptr &&
           service.FindInstalled("mid-b") != nullptr && service.FindInstalled("top-c") != nullptr &&
           service.FindInstalled("extra-ui") != nullptr));

    // Conflict against already-installed enabled top-c prevents installing alt-conflict.
    const std::array<Str, 1u> req_alt{"alt-conflict"};
    CHECK_FALSE(service.ResolveInstallPlan(req_alt).has_value());

    // Disable dep-a, reorder load order, and verify mod_state.toml persistence across service restart.
    REQUIRE(service.SetEnabled("dep-a", false).has_value());
    REQUIRE(service.MoveLoadOrder("extra-ui", -2).has_value());
    const std::array<Str, 2u> custom_order{"extra-ui", "dep-a"};
    REQUIRE(service.SetLoadOrder(custom_order).has_value());
    CHECK(std::filesystem::exists(mods_dir / "mod_state.toml"));

    // UpdateAll upgrades dep-a to v2.0.0 while preserving its disabled state in mod_state.toml!
    serve_v2_a = true;
    REQUIRE(service.RefreshCatalogs().ok);
    const auto updates_only = service.Query({.updates_only = true});
    REQUIRE((updates_only.size() == 1u && updates_only[0].entry.id == "dep-a"));
    const auto updated = service.UpdateAll();
    REQUIRE((updated.ok && updated.installed.size() == 1u && updated.installed[0].id == "dep-a"));

    // Fresh service instance reloads mod_state.toml + scanned archives accurately.
    ModStoreService reloaded{ModStoreConfig{.mods_dir = mods_dir.string()}};
    REQUIRE(reloaded.ScanInstalled().has_value());
    REQUIRE(reloaded.FindInstalled("dep-a") != nullptr);
    CHECK((reloaded.FindInstalled("dep-a")->version == "2.0.0" && !reloaded.FindInstalled("dep-a")->enabled &&
           reloaded.InstalledMods().front().id == "extra-ui"));

    // Uninstall removes archive & cleans mod_state.toml.
    REQUIRE(reloaded.Uninstall("top-c").has_value());
    CHECK((reloaded.FindInstalled("top-c") == nullptr && !reloaded.State().HasEntry("top-c")));

    // Zero-network local directory pack via file:// catalog + MakeDefaultModStoreFetch().
    WriteBinaryFile(
        dir_pack / "pack.toml",
        "[pack]\nformat_version = 1\nid = \"local.sample\"\nversion = \"1.0.0\"\ntitle = \"Local Sample\"\n");
    WriteBinaryFile(dir_pack / "scripts/data.luau", "return {}\n");
    const auto packed_resp = MakeDefaultModStoreFetch()(PathToModStoreFileUri(dir_pack.string()), 0u);
    REQUIRE(packed_resp.ok);
    const Str local_sha = core::Sha256Hex(AsBytes(packed_resp.body));
    WriteBinaryFile(catalog_dir / "catalog.toml",
                    std::format("schema = 1\nversion = 1\n\n[[packs]]\nid = \"local.sample\"\n"
                                "name = \"Local Sample\"\nversion = \"1.0.0\"\ncategory = \"rules\"\n"
                                "url = \"local_rules\"\nsha256 = \"{}\"\nbytes = {}\n",
                                local_sha, packed_resp.body.size()));

    ModStoreService local_store{ModStoreConfig{.mods_dir = (tmp.path / "local-mods").string()}};
    local_store.AddCatalogSource({.url = catalog_dir.string(), .allow_custom_source = true});
    REQUIRE(local_store.RefreshCatalogs().ok);
    const std::array<Str, 1u> req_local{"local.sample"};
    const auto local_inst = local_store.InstallBatch(req_local);
    REQUIRE(
        (local_inst.ok && local_inst.installed.size() == 1u && local_store.FindInstalled("local.sample") != nullptr));
    local_store.ClearSelection();
}

TEST_CASE("updater: InstallVerifiedMod verification, rollback, stale generation, and atomic replace") {
    const ScopedTempDir tmp{"mod-store"};
    const std::filesystem::path mods_dir = tmp.path / "mods";
    const std::filesystem::path existing_zip = mods_dir / "mod-hd-ui.zip";
    const std::filesystem::path legacy_pk4 = mods_dir / "mod-hd-ui.pk4";
    const std::filesystem::path storage_file = mods_dir / "mod-storage" / "hd-ui" / "save.dat";
    const std::filesystem::path temp_zip = mods_dir / "mod-hd-ui.zip.tmp";

    WriteBinaryFile(existing_zip, "OLD_ZIP_CONTENT");
    WriteBinaryFile(legacy_pk4, "LEGACY_PK4_CONTENT");
    WriteBinaryFile(storage_file, "PLAYER_MOD_DATA");

    const Str valid_zip = BuildTestModZip("pack.toml", "id = \"hd-ui\"\nversion = \"1.2.0\"\n");
    const Str valid_sha = core::Sha256Hex(AsBytes(valid_zip));

    ModCatalogEntry entry{};
    entry.id = "hd-ui";
    entry.name = "HD UI";
    entry.version = "1.2.0";
    entry.download_url = "https://github.com/example/mods/releases/download/v1.2.0/mod-hd-ui.zip";
    entry.sha256 = valid_sha;
    entry.size_bytes = static_cast<core::u64>(valid_zip.size());

    auto make_ok_fetch = [](Str body) -> UpdateFetchFn {
        return [payload = std::move(body)](StrView, usize) -> UpdateFetchResponse {
            UpdateFetchResponse r{};
            r.ok = true;
            r.status_code = kHttpStatusOk;
            r.body = payload;
            return r;
        };
    };

    // Native payload and stale generation are rejected before fetching.
    bool fetch_called = false;
    const UpdateFetchFn trap_fetch = [&](StrView, usize) -> UpdateFetchResponse {
        fetch_called = true;
        return {};
    };
    auto native_entry = entry;
    native_entry.has_native_payload = true;
    CHECK_FALSE(InstallVerifiedMod(native_entry, mods_dir.string(), trap_fetch, 1u, 1u).has_value());
    CHECK_FALSE(InstallVerifiedMod(entry, mods_dir.string(), trap_fetch, 1u, 2u).has_value());
    CHECK_FALSE(fetch_called);

    // Offline fetch error preserves existing files.
    const UpdateFetchFn offline_fetch = [](StrView, usize) -> UpdateFetchResponse {
        UpdateFetchResponse r{};
        r.ok = false;
        r.error = "offline";
        return r;
    };
    CHECK_FALSE(InstallVerifiedMod(entry, mods_dir.string(), offline_fetch, 2u, 2u).has_value());

    // Size mismatch and SHA-256 mismatch roll back without touching existing files.
    constexpr core::u8 kXorFlipMask = 0xFFu;
    CHECK_FALSE(InstallVerifiedMod(entry, mods_dir.string(), make_ok_fetch("short"), 2u, 2u).has_value());
    Str corrupted_zip = valid_zip;
    corrupted_zip.back() = static_cast<core::c8>(static_cast<core::u8>(corrupted_zip.back()) ^ kXorFlipMask);
    CHECK_FALSE(InstallVerifiedMod(entry, mods_dir.string(), make_ok_fetch(corrupted_zip), 2u, 2u).has_value());

    // Manifest ID mismatch is rejected even if size and SHA-256 match the downloaded archive.
    const Str wrong_id_zip = BuildTestModZip("pack.toml", "id = \"other-mod\"\nversion = \"1.2.0\"\n");
    auto wrong_id_entry = entry;
    wrong_id_entry.sha256 = core::Sha256Hex(AsBytes(wrong_id_zip));
    wrong_id_entry.size_bytes = static_cast<core::u64>(wrong_id_zip.size());
    CHECK_FALSE(InstallVerifiedMod(wrong_id_entry, mods_dir.string(), make_ok_fetch(wrong_id_zip), 2u, 2u).has_value());

    CHECK(ReadBinaryFile(existing_zip) == "OLD_ZIP_CONTENT");
    CHECK(ReadBinaryFile(legacy_pk4) == "LEGACY_PK4_CONTENT");
    CHECK(ReadBinaryFile(storage_file) == "PLAYER_MOD_DATA");
    CHECK_FALSE(std::filesystem::exists(temp_zip));

    // Verified install atomically replaces .zip, preserves mod-storage/<id>, and removes legacy .pk4 after commit.
    const auto outcome = InstallVerifiedMod(entry, mods_dir.string(), make_ok_fetch(valid_zip), 3u, 3u);
    REQUIRE(outcome.has_value());
    CHECK((outcome->id == "hd-ui" && outcome->sha256 == valid_sha && outcome->removed_legacy_pk4));
    CHECK(ReadBinaryFile(existing_zip) == valid_zip);
    CHECK(ReadBinaryFile(storage_file) == "PLAYER_MOD_DATA");
    CHECK_FALSE(std::filesystem::exists(legacy_pk4));
    CHECK_FALSE(std::filesystem::exists(temp_zip));

    // mod.toml manifest fallback also succeeds.
    const Str mod_toml_zip = BuildTestModZip("mod.toml", "id = \"alt-pack\"\nversion = \"1.0.0\"\n");
    ModCatalogEntry alt_entry{};
    alt_entry.id = "alt-pack";
    alt_entry.version = "1.0.0";
    alt_entry.download_url = "https://github.com/example/mods/releases/download/v1.0.0/mod-alt-pack.zip";
    alt_entry.sha256 = core::Sha256Hex(AsBytes(mod_toml_zip));
    alt_entry.size_bytes = static_cast<core::u64>(mod_toml_zip.size());
    const auto alt_outcome = InstallVerifiedMod(alt_entry, mods_dir.string(), make_ok_fetch(mod_toml_zip), 4u, 4u);
    REQUIRE(alt_outcome.has_value());
    CHECK_FALSE(alt_outcome->removed_legacy_pk4);
    CHECK(ReadBinaryFile(mods_dir / "mod-alt-pack.zip") == mod_toml_zip);
}

TEST_CASE("updater: protected user-data paths, atomic swap, rollback, and stale cleanup") {
    for (StrView prot : {
             "saves/slot1.sav",
             "SAVES/slot2.sav",
             "./states/quick.state",
             "/mods/custom.zip",
             "mod-storage/pack/data.bin",
             "guides/notes.md",
             "cache/shader.bin",
             "crashes/dump.txt",
             "config/profile.toml",
             "settings.toml",
             "SETTINGS.TOML",
             "input.toml",
             "logs/latest.log",
             "registry/components.toml",
             "\\Logs\\session.log",
         }) {
        CHECK(IsProtectedUserDataPath(prot));
    }
    for (StrView unprot : {"bin/client", "modules/libcore.so", "assets/ui.pak", "README.md", ""}) {
        CHECK_FALSE(IsProtectedUserDataPath(unprot));
    }

    const ScopedTempDir tmp{"protected-swap"};
    const std::filesystem::path install_dir = tmp.path / "install";
    const std::filesystem::path staging_dir = tmp.path / "staging";
    const std::filesystem::path backup_dir = tmp.path / "backup";

    const std::array<std::pair<StrView, StrView>, 12u> protected_files{{
        {"saves/slot01.sav", "SAVE_SLOT_01_BYTES"},
        {"states/slot01.state", "QUICKSAVE_STATE_BYTES"},
        {"mods/community-pack.zip", "MOD_ARCHIVE_BYTES"},
        {"mod-storage/community-pack/prefs.toml", "MOD_STORAGE_BYTES"},
        {"guides/walkthrough.txt", "USER_GUIDE_BYTES"},
        {"cache/pipeline.cache", "SHADER_CACHE_BYTES"},
        {"crashes/crash-001.log", "CRASH_DUMP_BYTES"},
        {"config/profile.toml", "PROFILE_CONFIG_BYTES"},
        {"settings.toml", "volume = 0.8\n"},
        {"input.toml", "confirm = \"A\"\n"},
        {"logs/client.log", "CLIENT_LOG_BYTES"},
        {"registry/installed.toml", "REGISTRY_BYTES"},
    }};
    for (const auto& [rel, content] : protected_files) {
        WriteBinaryFile(install_dir / rel, content);
    }

    auto hash_protected = [&]() -> std::vector<Str> {
        std::vector<Str> digests;
        digests.reserve(protected_files.size());
        for (const auto& [rel, unused] : protected_files) {
            (void)unused;
            const Str bytes = ReadBinaryFile(install_dir / rel);
            digests.push_back(core::Sha256Hex(AsBytes(bytes)));
        }
        return digests;
    };

    const std::vector<Str> baseline_protected_hashes = hash_protected();

    WriteBinaryFile(install_dir / "bin/client", "OLD_CLIENT_V1");
    WriteBinaryFile(install_dir / "assets/core.pak", "OLD_CORE_PAK_V1");
    WriteBinaryFile(install_dir / "assets/legacy.pak", "STALE_LEGACY_PAK");

    WriteBinaryFile(staging_dir / "bin/client", "NEW_CLIENT_V2");
    WriteBinaryFile(staging_dir / "assets/core.pak", "NEW_CORE_PAK_V2");
    WriteBinaryFile(staging_dir / "assets/extra.pak", "NEW_EXTRA_PAK_V2");

    const std::vector<Str> owned_v2{"bin/client", "assets/core.pak", "assets/extra.pak"};
    const std::vector<Str> owned_v1{"bin/client", "assets/core.pak", "assets/legacy.pak"};

    // Reject protected paths, empty paths, absolute paths, and traversal in owned or previous lists.
    const std::vector<Str> bad_protected{"saves/slot01.sav"};
    const std::vector<Str> bad_settings{"SETTINGS.TOML"};
    const std::vector<Str> bad_traversal{"../escape.bin"};
    const std::vector<Str> bad_absolute{"/etc/passwd"};
    const std::vector<Str> bad_empty{""};
    CHECK_FALSE(ExecuteProtectedUpdateSwap(install_dir.string(), staging_dir.string(), backup_dir.string(),
                                           bad_protected, owned_v1)
                    .has_value());
    CHECK_FALSE(ExecuteProtectedUpdateSwap(install_dir.string(), staging_dir.string(), backup_dir.string(), owned_v2,
                                           bad_settings)
                    .has_value());
    CHECK_FALSE(ExecuteProtectedUpdateSwap(install_dir.string(), staging_dir.string(), backup_dir.string(),
                                           bad_traversal, owned_v1)
                    .has_value());
    CHECK_FALSE(ExecuteProtectedUpdateSwap(install_dir.string(), staging_dir.string(), backup_dir.string(),
                                           bad_absolute, owned_v1)
                    .has_value());
    CHECK_FALSE(
        ExecuteProtectedUpdateSwap(install_dir.string(), staging_dir.string(), backup_dir.string(), bad_empty, owned_v1)
            .has_value());
    CHECK(hash_protected() == baseline_protected_hashes);

    // Injected mid-swap failure rolls back cleanly and preserves byte-identical install & protected trees.
    const auto rolled = ExecuteProtectedUpdateSwap(install_dir.string(), staging_dir.string(), backup_dir.string(),
                                                   owned_v2, owned_v1, true);
    REQUIRE(rolled.has_value());
    CHECK_FALSE(rolled->committed);
    CHECK(rolled->rolled_back);
    CHECK(rolled->removed_stale_files == 0u);
    CHECK_FALSE(rolled->error.empty());
    CHECK(ReadBinaryFile(install_dir / "bin/client") == "OLD_CLIENT_V1");
    CHECK(ReadBinaryFile(install_dir / "assets/core.pak") == "OLD_CORE_PAK_V1");
    CHECK(ReadBinaryFile(install_dir / "assets/legacy.pak") == "STALE_LEGACY_PAK");
    CHECK_FALSE(std::filesystem::exists(install_dir / "assets/extra.pak"));
    CHECK(hash_protected() == baseline_protected_hashes);

    // Successful swap updates owned files, removes stale component files, and keeps protected trees byte-identical.
    const auto swapped = ExecuteProtectedUpdateSwap(install_dir.string(), staging_dir.string(), backup_dir.string(),
                                                    owned_v2, owned_v1, false);
    REQUIRE(swapped.has_value());
    CHECK(swapped->committed);
    CHECK_FALSE(swapped->rolled_back);
    CHECK(swapped->removed_stale_files == 1u);
    CHECK(swapped->error.empty());
    CHECK(ReadBinaryFile(install_dir / "bin/client") == "NEW_CLIENT_V2");
    CHECK(ReadBinaryFile(install_dir / "assets/core.pak") == "NEW_CORE_PAK_V2");
    CHECK(ReadBinaryFile(install_dir / "assets/extra.pak") == "NEW_EXTRA_PAK_V2");
    CHECK_FALSE(std::filesystem::exists(install_dir / "assets/legacy.pak"));
    CHECK(hash_protected() == baseline_protected_hashes);
}

TEST_CASE("updater: ApplyPendingUpdate enforces non-increasing version rejection and equal-version repair opt-in") {
    constexpr StrView kPayload = "abc";
    constexpr StrView kSig = "goodsig!";
    constexpr StrView kSigHex = "676f6f6473696721";
    constexpr StrView kBadSigHex = "6261642d73696721";

    PendingUpdateRecord rec{};
    rec.version = "2.0.0";
    rec.tag = "v2.0.0";
    rec.staging_dir = "/var/opt/client/staging";
    rec.backup_dir = "/var/opt/client/backup";
    rec.archive_sha256 = Str{kShaAbc};
    rec.forced = true;
    rec.channel = "stable";
    rec.target_platform = "linux-x64";
    rec.component = "core-engine";
    rec.abi_version = 1u;
    rec.signature_hex = Str{kSigHex};

    const SignedUpdateMetadata meta{
        .version = rec.version,
        .target_platform = rec.target_platform,
        .component = rec.component,
        .abi_version = rec.abi_version,
        .sha256_digest = rec.archive_sha256,
    };
    const auto canonical = CanonicalizeSignedUpdateMetadata(meta);
    REQUIRE(canonical.has_value());

    const UpdateSignatureVerifyFn verify = [&](ByteSpan payload, ByteSpan sig) {
        return StrView{reinterpret_cast<const core::c8*>(payload.data()), payload.size()} == *canonical &&
               StrView{reinterpret_cast<const core::c8*>(sig.data()), sig.size()} == kSig;
    };
    const ReadStagedBytesFn read_good = [&](StrView) -> core::Expected<Str, Str> { return Str{kPayload}; };
    const ReadStagedBytesFn read_bad = [&](StrView) -> core::Expected<Str, Str> { return Str{"tampered"}; };

    core::u32 commit_count = 0u;
    const ApplyStagedCommitFn commit = [&](const PendingUpdateRecord&, ByteSpan) -> core::Expected<void, Str> {
        ++commit_count;
        return {};
    };

    // forced=true must NEVER bypass downgrade or equal-version rejection.
    CHECK_FALSE(ApplyPendingUpdate(rec, "2.1.0", verify, read_good, commit, 1u, false).has_value());
    CHECK_FALSE(ApplyPendingUpdate(rec, "2.1.0", verify, read_good, commit, 1u, true).has_value());
    CHECK_FALSE(ApplyPendingUpdate(rec, "2.0.0", verify, read_good, commit, 1u, false).has_value());

    // Equal-version repair opt-in still enforces signature and SHA-256 verification.
    auto bad_sig_rec = rec;
    bad_sig_rec.signature_hex = Str{kBadSigHex};
    CHECK_FALSE(ApplyPendingUpdate(bad_sig_rec, "2.0.0", verify, read_good, commit, 1u, true).has_value());
    CHECK_FALSE(ApplyPendingUpdate(rec, "2.0.0", verify, read_bad, commit, 1u, true).has_value());
    CHECK(commit_count == 0u);

    // Explicit equal-version repair opt-in succeeds when signature and SHA-256 are valid.
    CHECK(ApplyPendingUpdate(rec, "2.0.0", verify, read_good, commit, 1u, true).has_value());
    CHECK(commit_count == 1u);
}

} // namespace
