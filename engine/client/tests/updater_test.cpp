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

Str ReadBinaryFile(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    REQUIRE(in.is_open());
    return Str{std::istreambuf_iterator<core::c8>{in}, std::istreambuf_iterator<core::c8>{}};
}

void WriteBinaryFile(const std::filesystem::path& p, StrView bytes) {
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    REQUIRE(out.good());
}

TEST_CASE("updater: semver, SHA-256, GitHub/Atom fallback, pending_update, and redirect security") {
    CHECK((CompareVersions("1.0.0-beta.2", "1.0.0-beta.10") < 0 && CompareVersions("1.0.0-rc.1", "1.0.0") < 0 &&
           CompareVersions("1.2.0", "1.10.0") < 0 && !ParseVersion("1..2").has_value() &&
           StripVersionBuildMetadata("1.2.3+build.42") == "1.2.3"));
    CHECK((VerifySha256Hex(AsBytes("abc"), kShaAbcUpper) && !VerifySha256Hex(AsBytes("abd"), kShaAbc) &&
           ConstantTimeSha256HexEqual(kShaAbc, kShaAbcUpper) && !ConstantTimeSha256HexEqual(kShaAbc, kShaEmpty)));
    const Str sums = Str{kShaAbc} + " *client-linux-x64.tar.gz\n";
    CHECK(ParseChecksumForAsset(sums, "client-linux-x64.tar.gz") == core::Opt<Str>{Str{kShaAbc}});

    // GitHub JSON + Atom XML fallback on 403 rate limit + poisoned URL/redirect rejection.
    constexpr StrView kAtom = R"(<?xml version="1.0" encoding="UTF-8"?><feed xmlns="http://www.w3.org/2005/Atom">
  <entry><id>tag:github.com,2008:Repository/1/v2.0.0</id>
    <link rel="alternate" type="text/html" href="https://github.com/example/client/releases/tag/v2.0.0"/>
    <title>Release 2.0.0 &amp; Polish</title><content type="html">- Faster startup (#77)</content></entry></feed>)";
    UpdateSourceConfig cfg{};
    cfg.repository = "example/client";
    cfg.channel = "stable";
    cfg.target = "linux-x64";
    const auto res = CheckForUpdate(cfg, "1.9.0", [&](StrView url, usize) {
        UpdateFetchResponse r{};
        if (url.find("api.github.com") != StrView::npos) {
            r.status_code = kHttpStatusForbidden;
            return r;
        }
        r.ok = true;
        r.status_code = kHttpStatusOk;
        r.body = Str{kAtom};
        return r;
    });
    CHECK((res.ok && res.used_atom_fallback && res.update_available && res.release.tag == "v2.0.0"));

    CHECK_FALSE(
        ParseGitHubReleaseJson(
            R"({"tag_name":"v2.0.0","assets":[{"name":"client-2.0.0-linux-x64.tar.gz","browser_download_url":"http://evil.example/c.tar.gz","size":100}]})",
            "linux-x64", "stable", false)
            .has_value());
    UpdateFetchResponse bad_redir{};
    bad_redir.ok = true;
    bad_redir.status_code = kHttpStatusOk;
    bad_redir.final_url = "https://evil.example/latest";
    CHECK_FALSE(CheckForUpdate(cfg, "1.0.0", [&](StrView, usize) { return bad_redir; }).ok);

    bool chunk_rejected = false;
    const auto stream_res =
        FetchBounded("https://api.github.com/test", 12u, false, [&](StrView, usize, const UpdateChunkFn& on_chunk) {
            const Str c(8u, 'a');
            if (on_chunk(AsBytes(c)) && !on_chunk(AsBytes(c))) chunk_rejected = true;
            UpdateFetchResponse ok_r{};
            ok_r.ok = true;
            ok_r.status_code = kHttpStatusOk;
            return ok_r;
        });
    CHECK((!stream_res.has_value() && chunk_rejected));

    // PendingUpdateRecord validation & path traversal rejection.
    PendingUpdateRecord rec{};
    rec.version = "2.0.0";
    rec.tag = "v2.0.0";
    rec.staging_dir = "/var/opt/client/staging";
    rec.backup_dir = "/var/opt/client/backup";
    rec.archive_sha256 = Str{kShaAbcUpper};
    rec.channel = "STABLE";
    const auto parsed = ParsePendingUpdateToml(SerializePendingUpdateToml(rec));
    REQUIRE((parsed && ValidatePendingUpdate(*parsed).has_value()));
    auto bad_trav = *parsed;
    bad_trav.staging_dir = "/var/opt/client/../escape";
    CHECK_FALSE(ValidatePendingUpdate(bad_trav).has_value());
    auto bad_win = *parsed;
    bad_win.staging_dir = R"(C:\App\Staging)";
    bad_win.backup_dir = "c:/app/staging/OLD";
    CHECK_FALSE(ValidatePendingUpdate(bad_win).has_value());
}

TEST_CASE("updater: component manifest planner and fail-closed signature/downgrade/repair verification") {
    const Str toml = std::format(
        "schema = 1\nchannel = \"stable\"\n"
        "[[components]]\nid = \"core-engine\"\nkind = \"engine\"\nversion = \"2.0.0\"\ntarget = \"linux-x64\"\n"
        "url = \"https://example.invalid/engine.tar.gz\"\nsha256 = \"{}\"\narchive = true\n"
        "[[components]]\nid = \"sample-game\"\nkind = \"game_module\"\nversion = \"1.2.0\"\ntarget = \"linux-x64\"\n"
        "abi_version = 2\nurl = \"https://example.invalid/libsample.so\"\nsha256 = \"{}\"\ndestination = "
        "\"modules/libsample.so\"\n",
        kShaAbc, kShaEmpty);
    const auto manifest = ParseComponentManifestToml(toml, true);
    REQUIRE((manifest && manifest->components.size() == 2u));
    const std::array<InstalledComponent, 1u> installed{
        {{.id = "core-engine", .kind = ComponentKind::Engine, .version = "1.9.0", .sha256 = Str{kShaEmpty}}}};
    const auto plan = PlanComponentUpdates(*manifest, installed, "linux-x64", {}, {}, 2u, true);
    CHECK((plan.ok && plan.items.size() == 2u && plan.items[0].action == ComponentPlanAction::Upgrade &&
           plan.items[1].action == ComponentPlanAction::Install));
    CHECK_FALSE(PlanComponentUpdates(*manifest, installed, "linux-x64", {}, {}, 1u, true).ok); // ABI mismatch

    // Fail-closed signature verification, downgrade/swap rejection, and equal-version repair opt-in.
    constexpr StrView kPayload = "abc", kSig = "goodsig!", kSigHex = "676f6f6473696721";
    const SignedUpdateMetadata meta{.version = "2.0.0",
                                    .target_platform = "linux-x64",
                                    .component = "core-engine",
                                    .abi_version = 1u,
                                    .sha256_digest = Str{kShaAbc}};
    const auto canonical = CanonicalizeSignedUpdateMetadata(meta);
    REQUIRE(canonical.has_value());
    const UpdateSignatureVerifyFn verify = [&](ByteSpan p, ByteSpan s) {
        return StrView{reinterpret_cast<const char*>(p.data()), p.size()} == *canonical &&
               StrView{reinterpret_cast<const char*>(s.data()), s.size()} == kSig;
    };
    core::u32 commits = 0u;
    const ApplyStagedCommitFn commit = [&](const PendingUpdateRecord&, ByteSpan) -> core::Expected<void, Str> {
        ++commits;
        return {};
    };
    const ReadStagedBytesFn read_good = [&](StrView) -> core::Expected<Str, Str> { return Str{kPayload}; };
    const ReadStagedBytesFn read_swap = [&](StrView) -> core::Expected<Str, Str> { return Str{"abd"}; };

    PendingUpdateRecord pending{.version = "2.0.0",
                                .tag = "v2.0.0",
                                .staging_dir = "/var/opt/client/staging",
                                .backup_dir = "/var/opt/client/backup",
                                .archive_sha256 = Str{kShaAbc},
                                .forced = true,
                                .channel = "stable",
                                .target_platform = "linux-x64",
                                .component = "core-engine",
                                .abi_version = 1u,
                                .signature_hex = Str{kSigHex}};
    CHECK_FALSE(ApplyPendingUpdate(pending, "1.5.0", {}, read_good, commit, 1u).has_value());            // no verifier
    CHECK_FALSE(ApplyPendingUpdate(pending, "2.5.0", verify, read_good, commit, 1u).has_value());        // downgrade
    CHECK_FALSE(ApplyPendingUpdate(pending, "2.0.0", verify, read_good, commit, 1u, false).has_value()); // equal no opt
    CHECK_FALSE(ApplyPendingUpdate(pending, "1.5.0", verify, read_swap, commit, 1u).has_value()); // swapped bytes
    CHECK(commits == 0u);
    CHECK((ApplyPendingUpdate(pending, "2.0.0", verify, read_good, commit, 1u, true).has_value() && commits == 1u));
    CHECK((ApplyPendingUpdate(pending, "1.5.0", verify, read_good, commit, 1u).has_value() && commits == 2u));
    const UpdateApplyRequest direct_req{meta, "1.5.0", AsBytes(kPayload), AsBytes(kSig)};
    CHECK(ApplyUpdate(
              direct_req, verify,
              [&](const SignedUpdateMetadata&, ByteSpan) -> core::Expected<void, Str> { return {}; }, 1u)
              .has_value());
}

TEST_CASE("updater: mod store URL policy, catalog parsing, ModStoreService rollback, and InstallVerifiedMod") {
    CHECK((ValidateModStoreUrl("https://github.com/example/mods/releases/download/v1.0/pack.zip", false).has_value() &&
           !ValidateModStoreUrl("https://custom.example/pack.zip", false).has_value() &&
           ValidateModStoreUrl("http://127.0.0.1:8080/catalog.toml", true).has_value()));
    for (StrView bad : {"http://github.com/example/pack.zip", "file:///opt/mods/../secret.zip",
                        "https://github.com/example/%2e%2e/secret.zip", "https://github.com/example/pack.zip\n"})
        CHECK_FALSE(ValidateModStoreUrl(bad, true).has_value());
    CHECK((!IsSafeModId("../escape") && !IsSafeModId(".leading") && IsSafeModId("core.enhanced_modern-1")));
    CHECK_FALSE(ResolveModStoreUrl("../escape.zip", "https://mods.example.org/dir/catalog.toml").has_value());

    // Multi-catalog merge, dependency/conflict/cycle resolution, atomic batch rollback, and mod_state.toml.
    const ScopedTempDir tmp{"mod-store-service"};
    const std::filesystem::path mods_dir = tmp.path / "mods";
    const Str zip_a_v1 = BuildTestModZip("pack.toml", "[pack]\nid = \"dep-a\"\nversion = \"1.0.0\"\n");
    const Str zip_a_v2 = BuildTestModZip("pack.toml", "[pack]\nid = \"dep-a\"\nversion = \"2.0.0\"\n");
    const Str pk4_b_v1 = BuildTestModZip("mod.toml", "schema = 1\nid = \"mid-b\"\nversion = \"1.0.0\"\n");
    const Str zip_c_v1 = BuildTestModZip("pack.toml", "[pack]\nid = \"top-c\"\nversion = \"1.0.0\"\n");
    const Str zip_alt = BuildTestModZip("pack.toml", "[pack]\nid = \"alt-conflict\"\nversion = \"1.0.0\"\n");
    WriteBinaryFile(mods_dir / "legacy-solo.pk4",
                    BuildTestModZip("mod.toml", "schema = 1\nid = \"legacy-solo\"\nversion = \"1.0.0\"\n"));

    bool serve_v2 = false, corrupt_c = false;
    const Str cat_v1 =
        std::format("schema = 1\n"
                    "[[packs]]\nid = \"dep-a\"\nversion = \"1.0.0\"\nurl = \"dep-a.zip\"\nsha256 = \"{}\"\nbytes = {}\n"
                    "[[packs]]\nid = \"mid-b\"\nversion = \"1.0.0\"\nurl = \"mid-b.pk4\"\nsha256 = \"{}\"\nbytes = "
                    "{}\ndependencies = [\"dep-a\"]\n"
                    "[[packs]]\nid = \"top-c\"\nversion = \"1.0.0\"\nurl = \"top-c.zip\"\nsha256 = \"{}\"\nbytes = "
                    "{}\ndependencies = [\"mid-b\"]\n"
                    "[[packs]]\nid = \"alt-conflict\"\nversion = \"1.0.0\"\nurl = \"alt.zip\"\nsha256 = \"{}\"\nbytes "
                    "= {}\nconflicts = [\"top-c\"]\n"
                    "[[packs]]\nid = \"cyc-x\"\nversion = \"1.0.0\"\nurl = \"cx.zip\"\nsha256 = \"{}\"\nbytes = "
                    "16\ndependencies = [\"cyc-y\"]\n"
                    "[[packs]]\nid = \"cyc-y\"\nversion = \"1.0.0\"\nurl = \"cy.zip\"\nsha256 = \"{}\"\nbytes = "
                    "16\ndependencies = [\"cyc-x\"]\n",
                    core::Sha256Hex(AsBytes(zip_a_v1)), zip_a_v1.size(), core::Sha256Hex(AsBytes(pk4_b_v1)),
                    pk4_b_v1.size(), core::Sha256Hex(AsBytes(zip_c_v1)), zip_c_v1.size(),
                    core::Sha256Hex(AsBytes(zip_alt)), zip_alt.size(), kShaAbc, kShaAbc);
    const Str cat_v2 = std::format("schema = 1\n[[packs]]\nid = \"dep-a\"\nversion = \"2.0.0\"\nurl = "
                                   "\"dep-a-v2.zip\"\nsha256 = \"{}\"\nbytes = {}\n",
                                   core::Sha256Hex(AsBytes(zip_a_v2)), zip_a_v2.size());

    const UpdateFetchFn mock = [&](StrView url, usize) {
        UpdateFetchResponse r{};
        r.ok = true;
        r.status_code = kHttpStatusOk;
        r.final_url = Str{url};
        if (url.ends_with("catalog.toml"))
            r.body = serve_v2 ? cat_v2 : cat_v1;
        else if (url.ends_with("dep-a.zip"))
            r.body = zip_a_v1;
        else if (url.ends_with("dep-a-v2.zip"))
            r.body = zip_a_v2;
        else if (url.ends_with("mid-b.pk4"))
            r.body = pk4_b_v1;
        else if (url.ends_with("top-c.zip")) {
            r.body = zip_c_v1;
            if (corrupt_c) r.body.back() ^= static_cast<core::c8>(0x55);
        } else {
            r.ok = false;
        }
        return r;
    };

    ModStoreService svc{
        ModStoreConfig{.mods_dir = mods_dir.string(),
                       .engine_version = "1.4.0",
                       .catalogs = {{.url = "https://mods.example.org/p/catalog.toml", .allow_custom_source = true}},
                       .fetch_fn = mock,
                       .allow_custom_sources = true}};
    svc.AddCatalogSource({.url = "https://mods.example.org/p/catalog.toml", .allow_custom_source = true});
    REQUIRE((svc.ScanInstalled().has_value() && svc.RefreshCatalogs().ok));
    svc.ToggleSelected("top-c");
    svc.ClearSelection();
    const auto plan = svc.ResolveInstallPlan(std::array<Str, 1u>{"top-c"});
    REQUIRE((plan && plan->ordered_ids == std::vector<Str>{"dep-a", "mid-b", "top-c"}));
    CHECK_FALSE(svc.ResolveInstallPlan(std::array<Str, 1u>{"cyc-x"}).has_value());
    CHECK_FALSE(svc.ResolveInstallPlan(std::array<Str, 2u>{"top-c", "alt-conflict"}).has_value());

    // Atomic batch rollback on corrupt top-c.
    corrupt_c = true;
    svc.SetSelected("top-c", true);
    const auto failed = svc.InstallSelected();
    CHECK((!failed.ok && failed.rolled_back && svc.FindInstalled("dep-a") == nullptr &&
           svc.FindInstalled("legacy-solo") != nullptr));

    // Valid install + disable + UpdateAll preserves disabled state across restart.
    corrupt_c = false;
    REQUIRE(svc.InstallSelected().ok);
    REQUIRE(svc.SetEnabled("dep-a", false).has_value());
    CHECK(svc.MoveLoadOrder("dep-a", 0).has_value());
    CHECK(svc.SetLoadOrder(std::array<Str, 2u>{"dep-a", "mid-b"}).has_value());
    serve_v2 = true;
    REQUIRE((svc.RefreshCatalogs().ok && svc.UpdateAll().ok));
    ModStoreService reloaded{ModStoreConfig{.mods_dir = mods_dir.string()}};
    REQUIRE((reloaded.ScanInstalled().has_value() && reloaded.FindInstalled("dep-a") != nullptr));
    CHECK((reloaded.FindInstalled("dep-a")->version == "2.0.0" && !reloaded.FindInstalled("dep-a")->enabled));

    // InstallVerifiedMod: native/stale rejection, manifest ID mismatch, and legacy .pk4 cleanup.
    const std::filesystem::path mdir = tmp.path / "verify-mods";
    WriteBinaryFile(mdir / "mod-hd-ui.pk4", "LEGACY");
    WriteBinaryFile(mdir / "mod-storage/hd-ui/save.dat", "KEEP");
    const Str valid_zip = BuildTestModZip("pack.toml", "id = \"hd-ui\"\nversion = \"1.2.0\"\n");
    ModCatalogEntry entry{.id = "hd-ui",
                          .version = "1.2.0",
                          .download_url = "https://github.com/example/mods/releases/download/v1.2.0/mod-hd-ui.zip",
                          .sha256 = core::Sha256Hex(AsBytes(valid_zip)),
                          .size_bytes = static_cast<core::u64>(valid_zip.size())};
    auto ok_fetch = [&](Str body) -> UpdateFetchFn {
        return [b = std::move(body)](StrView, usize) {
            UpdateFetchResponse r{};
            r.ok = true;
            r.status_code = kHttpStatusOk;
            r.body = b;
            return r;
        };
    };
    auto native = entry;
    native.has_native_payload = true;
    CHECK_FALSE(InstallVerifiedMod(native, mdir.string(), ok_fetch(valid_zip), 1u, 1u).has_value());
    CHECK_FALSE(InstallVerifiedMod(entry, mdir.string(), ok_fetch(valid_zip), 1u, 2u).has_value());
    const Str wrong_id = BuildTestModZip("pack.toml", "id = \"other\"\nversion = \"1.2.0\"\n");
    auto we = entry;
    we.sha256 = core::Sha256Hex(AsBytes(wrong_id));
    we.size_bytes = wrong_id.size();
    CHECK_FALSE(InstallVerifiedMod(we, mdir.string(), ok_fetch(wrong_id), 2u, 2u).has_value());
    const auto out = InstallVerifiedMod(entry, mdir.string(), ok_fetch(valid_zip), 3u, 3u);
    CHECK((out && out->removed_legacy_pk4 && !std::filesystem::exists(mdir / "mod-hd-ui.pk4") &&
           ReadBinaryFile(mdir / "mod-storage/hd-ui/save.dat") == "KEEP"));
}

TEST_CASE("updater: protected user-data paths, atomic swap, rollback, and stale cleanup") {
    for (StrView prot : {"saves/slot1.sav", "SETTINGS.TOML", "./states/quick.state", "/mods/c.zip",
                         "mod-storage/p/d.bin", "config/p.toml", "input.toml", "\\Logs\\s.log"})
        CHECK(IsProtectedUserDataPath(prot));
    CHECK_FALSE(IsProtectedUserDataPath("bin/client"));

    const ScopedTempDir tmp{"protected-swap"};
    const auto install_dir = tmp.path / "install", staging_dir = tmp.path / "staging", backup_dir = tmp.path / "backup";
    WriteBinaryFile(install_dir / "saves/slot01.sav", "SAVE_BYTES");
    WriteBinaryFile(install_dir / "settings.toml", "volume = 0.8\n");
    WriteBinaryFile(install_dir / "bin/client", "OLD_V1");
    WriteBinaryFile(install_dir / "assets/legacy.pak", "STALE");
    WriteBinaryFile(staging_dir / "bin/client", "NEW_V2");
    WriteBinaryFile(staging_dir / "assets/extra.pak", "EXTRA_V2");

    const std::vector<Str> owned_v2{"bin/client", "assets/extra.pak"};
    const std::vector<Str> owned_v1{"bin/client", "assets/legacy.pak"};
    for (const Str& bad : std::array<Str, 4>{"saves/slot01.sav", "../escape.bin", "/etc/passwd", ""}) {
        const std::vector<Str> bad_list{bad};
        CHECK_FALSE(ExecuteProtectedUpdateSwap(install_dir.string(), staging_dir.string(), backup_dir.string(),
                                               bad_list, owned_v1)
                        .has_value());
    }

    const auto rolled = ExecuteProtectedUpdateSwap(install_dir.string(), staging_dir.string(), backup_dir.string(),
                                                   owned_v2, owned_v1, true);
    CHECK((rolled && !rolled->committed && rolled->rolled_back &&
           ReadBinaryFile(install_dir / "bin/client") == "OLD_V1" &&
           ReadBinaryFile(install_dir / "saves/slot01.sav") == "SAVE_BYTES"));

    const auto swapped = ExecuteProtectedUpdateSwap(install_dir.string(), staging_dir.string(), backup_dir.string(),
                                                    owned_v2, owned_v1, false);
    CHECK((swapped && swapped->committed && swapped->removed_stale_files == 1u &&
           ReadBinaryFile(install_dir / "bin/client") == "NEW_V2" &&
           !std::filesystem::exists(install_dir / "assets/legacy.pak") &&
           ReadBinaryFile(install_dir / "saves/slot01.sav") == "SAVE_BYTES" &&
           ReadBinaryFile(install_dir / "settings.toml") == "volume = 0.8\n"));
}

} // namespace
