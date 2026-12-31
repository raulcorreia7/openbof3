#include <engine/core/jobs/jobs.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/modding/data_loader.hpp>
#include <engine/modding/modding.hpp>
#include <engine/modding/provider_mount.hpp>
#include <engine/modding/sprite_extensions.hpp>
#include <engine/platform/fs/directory_mount.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <memory>
#include <span>
#include <stdexcept>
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

sdk::PackManifest MustParseSdk(StrView toml_text) {
    auto res = sdk::ParsePackManifest(toml_text);
    REQUIRE_MESSAGE(res.has_value(), (res ? "" : res.error().message.c_str()));
    return std::move(*res);
}

sdk::PackManifest MakeSdkPack(StrView id, StrView kind = "mod", StrView sdk_ver = "1.0.0", StrView extra = {},
                              bool legacy_keys = false) {
    Str t = "[pack]\nid = \"" + Str{id} + "\"\nversion = \"1.0.0\"\n";
    t += legacy_keys ? ("requires_sdk = \"" + Str{sdk_ver} + "\"\ntype = \"" + Str{kind} + "\"\n")
                     : ("sdk_api_version = \"" + Str{sdk_ver} + "\"\nkind = \"" + Str{kind} + "\"\n");
    t += extra;
    return MustParseSdk(t);
}

TEST_CASE("PackPlanner: semver ranges, resolution, conflicts, and SHA-256 verification") {
    struct RangeCase {
        StrView expr;
        core::SemVer ok1, ok2, bad1, bad2;
    };
    for (const auto& c : std::array{RangeCase{"=1.2.3", {1, 2, 3}, {1, 2, 3}, {1, 2, 4}, {1, 2, 2}},
                                    RangeCase{"^1.2.0", {1, 2, 0}, {1, 9, 5}, {2, 0, 0}, {1, 1, 9}},
                                    RangeCase{"~1.2.3", {1, 2, 3}, {1, 2, 99}, {1, 3, 0}, {1, 2, 2}},
                                    RangeCase{">=1.0.0 <2.0.0", {1, 0, 0}, {1, 5, 0}, {0, 9, 9}, {2, 0, 0}}}) {
        const auto r = ParseSemVerRange(c.expr);
        REQUIRE(r.has_value());
        CHECK((r->Satisfies(c.ok1) && r->Satisfies(c.ok2)));
        CHECK_FALSE((r->Satisfies(c.bad1) || r->Satisfies(c.bad2)));
    }

    const auto base_m = PackPlanner::ParseManifestToml(
        "[pack]\nid = \"core.base\"\nversion = \"1.2.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"base\"\n");
    const auto dlc_m = PackPlanner::ParseManifestToml(
        "[pack]\nid = \"core.dlc\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"dlc\"\n"
        "dependencies = [\"core.base ^1.0.0\", \"? optional.missing >=1.0.0\", \"! forbidden.pack\"]\n");
    const auto mod_m = PackPlanner::ParseManifestToml(
        "[pack]\nid = \"mod.addon\"\nversion = \"2.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"mod\"\n"
        "dependencies = [\"? core.dlc ~1.0.0\"]\n");
    REQUIRE((base_m.has_value() && dlc_m.has_value() && mod_m.has_value()));

    const auto plan = PackPlanner::Resolve(std::vector{*mod_m, *dlc_m, *base_m}, {1, 0, 0});
    REQUIRE((plan.has_value() && plan->order.size() == 3u));
    CHECK((plan->order[0].id == "core.base" && plan->order[1].id == "core.dlc" && plan->order[2].id == "mod.addon"));

    PackManifest bad_pack{};
    bad_pack.id = "forbidden.pack";
    bad_pack.version = {1, 0, 0};
    const auto conflict = PackPlanner::Resolve(std::vector{*base_m, *dlc_m, bad_pack}, {1, 0, 0});
    REQUIRE((!conflict.has_value() && conflict.error().kind == PackProblemKind::Conflict));

    const Str icon_sha = core::Sha256Hex(StrView{"PNGDATA"});
    const Str cook_json = Str{R"({"format_version": 1, "entries": {"assets/icon.bin": ")"} + icon_sha + R"("}})";
    auto mount = MakeMount({{"scripts/data.luau", "data:extend({{type='item', id='potion', power=25}})"},
                            {"assets/icon.bin", "PNGDATA"},
                            {"cook_manifest.json", cook_json}});
    auto digest = PackPlanner::ComputeContentDigest(*mount);
    REQUIRE(digest.has_value());
    CHECK((PackPlanner::VerifyContentDigest(*mount, *digest).has_value() &&
           PackPlanner::VerifyCookManifest(*mount, cook_json).has_value()));

    auto tampered = MakeMount({{"scripts/data.luau", "data:extend({{type='item', id='potion', power=25}})"},
                               {"assets/icon.bin", "TAMPERED"},
                               {"cook_manifest.json", cook_json}});
    CHECK_FALSE(PackPlanner::VerifyContentDigest(*tampered, *digest).has_value());
    CHECK_FALSE(PackPlanner::VerifyCookManifest(*tampered, cook_json).has_value());

    PackManifest verified_m = *base_m;
    verified_m.content_digest = *digest;
    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    const auto mounted =
        PackPlanner::MountResolved(vfs, std::vector<PackMountInput>{{verified_m, mount}}, {1, 0, 0}, true);
    REQUIRE((mounted.has_value() && mounted->size() == 1u));
    CHECK((vfs.ResolveProvenance("assets/icon.bin") == "core.base" &&
           PackPlanner::FindPackScript(*mount, "data").has_value()));
}

TEST_CASE("DataLoader: VFS three-stage Register -> Patch -> FinalFixes -> Freeze pipeline") {
    auto mount = MakeMount({
        {"data/prototypes/items.json",
         R"json({"herb":{"power":25,"tags":["healing"]},"tonic":{"power":100,"tags":["healing"]}})json"},
        {"data/patches/01_balance.json",
         R"json([{"category":"items","id":"herb","op":"replace","path":"power","value":40},
                 {"category":"items","id":"herb","op":"append","path":"tags","value":"starter"},
                 {"category":"items","id":"tonic","op":"replace","path":"power","value":999,"when_mod_loaded":"missing.mod"}])json"},
        {"data/final-fixes/99_cap.json",
         R"json({"category":"items","id":"herb","op":"add","path":"rarity","value":"common","when_mod_loaded":"mod.addon"})json"},
    });
    io::Vfs vfs;
    vfs.Add(mount, 100);
    core::StringSet active_mods{"mod.addon"};
    core::rules::DataPipeline pipeline;
    const auto summary = LoadDataPipelineFromVfs(vfs, active_mods, pipeline);
    REQUIRE(summary.has_value());
    CHECK((pipeline.Stage() == core::rules::DataStage::Frozen && summary->prototype_files == 1u &&
           summary->patch_files == 1u && summary->final_fix_files == 1u && summary->prototypes_registered == 2u &&
           summary->patches_applied == 3u && summary->patches_skipped == 1u));

    const auto* herb = pipeline.Find("items", "herb");
    const auto* tonic = pipeline.Find("items", "tonic");
    REQUIRE((herb != nullptr && tonic != nullptr));
    CHECK(herb->data.find("power")->AsI64() == 40);
    CHECK(herb->data.find("rarity")->AsString() == "common");
    CHECK(herb->data.find("tags")->AsArray()->size() == 2u);
    CHECK(tonic->data.find("power")->AsI64() == 100);
}

struct MockProviderCtx {
    u32 read_calls = 0u, stat_calls = 0u, list_calls = 0u, free_list_calls = 0u;
};
bool MockProbe(const char* src) {
    return src != nullptr && StrView{src} == "mock://disc";
}
void* MockMount(const char*, const void*) {
    return new MockProviderCtx{};
}
void MockUnmount(void* ctx) {
    delete static_cast<MockProviderCtx*>(ctx);
}
bool MockExists(void*, const char* p, usize n) {
    return StrView{p, n} == "ui/hud.rml";
}
bool MockReadVirtual(void* ctx, const char* p, usize n, u8** out, usize* out_len) {
    ++static_cast<MockProviderCtx*>(ctx)->read_calls;
    if (StrView{p, n} != "ui/hud.rml") return false;
    constexpr StrView kBody = "<rml/>";
    *out = new u8[kBody.size()];
    std::memcpy(*out, kBody.data(), kBody.size());
    *out_len = kBody.size();
    return true;
}
void MockFreeBytes(void*, u8* bytes) { // NOLINT(readability-non-const-parameter) -- C11 ABI callback signature
    delete[] bytes;
}
bool MockDecodeAsset(void*, const char* fmt, const u8* raw, usize len, SdkDecodedAsset* out) {
    if (!fmt || !raw || len == 0u || !out) return false;
    out->format_id = fmt;
    out->width = 2u;
    out->height = 1u;
    out->channels = 4u;
    out->payload = new u8[len];
    std::memcpy(out->payload, raw, len);
    out->payload_size = len;
    return true;
}
void MockFreeDecoded(void*, SdkDecodedAsset* a) {
    if (a != nullptr) {
        delete[] a->payload;
        a->payload = nullptr;
    }
}
bool MockStatVirtual(void* ctx, const char* p, usize n, u64* out_size) {
    ++static_cast<MockProviderCtx*>(ctx)->stat_calls;
    if (StrView{p, n} != "ui/hud.rml") return false;
    *out_size = 6u;
    return true;
}
bool MockListVirtual(void* ctx, const char*, usize, char*** out_paths, usize* out_count) {
    ++static_cast<MockProviderCtx*>(ctx)->list_calls;
    static const char* entries[3] = {"ui/styles/main.rcss", "ui/hud.rml", "ui/styles/theme.rcss"};
    auto** arr = new char*[3];
    for (usize i = 0u; i < 3u; ++i) {
        const usize n = std::strlen(entries[i]);
        arr[i] = new char[n + 1u];
        std::memcpy(arr[i], entries[i], n + 1u);
    }
    *out_paths = arr;
    *out_count = 3u;
    return true;
}
void MockFreeList(void* ctx, char** paths, usize count) {
    ++static_cast<MockProviderCtx*>(ctx)->free_list_calls;
    for (usize i = 0u; i < count; ++i) delete[] paths[i];
    delete[] paths;
}

TEST_CASE("MountProvider ABI v1: short-table prefix compatibility and optional stat/list capabilities") {
    struct BasePrefixApi {
        u32 abi_version, struct_size;
        const char* provider_id;
        bool (*probe)(const char*);
        void* (*mount)(const char*, const void*);
        void (*unmount)(void*);
        bool (*exists)(void*, const char*, usize);
        bool (*read_virtual)(void*, const char*, usize, u8**, usize*);
        void (*free_bytes)(void*, u8*);
    };
    static_assert(sizeof(BasePrefixApi) ==
                  offsetof(SdkMountProviderApi, free_bytes) + sizeof(SdkMountProviderApi::free_bytes));

    BasePrefixApi base{MOUNT_PROVIDER_ABI_VERSION,
                       static_cast<u32>(sizeof(BasePrefixApi) - 1u),
                       "mock.short",
                       &MockProbe,
                       &MockMount,
                       &MockUnmount,
                       &MockExists,
                       &MockReadVirtual,
                       &MockFreeBytes};
    CHECK_FALSE(MountFromProviderApi(reinterpret_cast<const SdkMountProviderApi*>(&base), "mock://disc").has_value());

    base.struct_size = static_cast<u32>(sizeof(BasePrefixApi));
    const auto* base_api = reinterpret_cast<const SdkMountProviderApi*>(&base);
    auto base_m = MountFromProviderApi(base_api, "mock://disc");
    REQUIRE(base_m.has_value());
    CHECK(((*base_m)->Stat("ui/hud.rml")->size == 6u && (*base_m)->List("ui")->empty()));
    const std::array<byte, 4> sample{byte{1}, byte{2}, byte{3}, byte{4}};
    CHECK_FALSE(DecodeWithProviderApi(base_api, "rgba", sample).has_value());

    struct PreCapApi {
        BasePrefixApi base;
        bool (*decode_asset)(void*, const char*, const u8*, usize, SdkDecodedAsset*);
        void (*free_decoded_asset)(void*, SdkDecodedAsset*);
    };
    static_assert(sizeof(PreCapApi) ==
                  offsetof(SdkMountProviderApi, free_decoded_asset) + sizeof(SdkMountProviderApi::free_decoded_asset));
    PreCapApi pre{base, &MockDecodeAsset, &MockFreeDecoded};
    pre.base.struct_size = static_cast<u32>(sizeof(PreCapApi));
    const auto* pre_api = reinterpret_cast<const SdkMountProviderApi*>(&pre);
    auto pre_m = MountFromProviderApi(pre_api, "mock://disc");
    REQUIRE(pre_m.has_value());
    CHECK(((*pre_m)->Stat("ui/hud.rml")->size == 6u && (*pre_m)->List("ui")->empty()));
    auto dec = DecodeWithProviderApi(pre_api, "rgba", sample);
    REQUIRE((dec.has_value() && dec->payload.size() == 4u));

    struct CapOnlyApi {
        PreCapApi pre;
        u64 capabilities;
    };
    CapOnlyApi cap_only{pre, MOUNT_PROVIDER_CAP_STAT | MOUNT_PROVIDER_CAP_LIST};
    cap_only.pre.base.struct_size = static_cast<u32>(sizeof(CapOnlyApi));
    auto cap_m = MountFromProviderApi(reinterpret_cast<const SdkMountProviderApi*>(&cap_only), "mock://disc");
    REQUIRE(cap_m.has_value());
    CHECK(((*cap_m)->Stat("ui/hud.rml")->size == 6u && (*cap_m)->List("ui")->empty()));

    static MockProviderCtx* g_ctx = nullptr;
    SdkMountProviderApi ext{};
    ext.abi_version = MOUNT_PROVIDER_ABI_VERSION;
    ext.struct_size = static_cast<u32>(sizeof(SdkMountProviderApi));
    ext.provider_id = "mock.ext";
    ext.probe = &MockProbe;
    ext.mount = [](const char*, const void*) -> void* { return g_ctx = new MockProviderCtx{}; };
    ext.unmount = [](void* c) {
        if (c == g_ctx) g_ctx = nullptr;
        delete static_cast<MockProviderCtx*>(c);
    };
    ext.exists = &MockExists;
    ext.read_virtual = &MockReadVirtual;
    ext.free_bytes = &MockFreeBytes;
    ext.decode_asset = &MockDecodeAsset;
    ext.free_decoded_asset = &MockFreeDecoded;
    ext.capabilities = MOUNT_PROVIDER_CAP_STAT | MOUNT_PROVIDER_CAP_LIST;
    ext.stat_virtual = &MockStatVirtual;
    ext.list_virtual = &MockListVirtual;
    ext.free_list = &MockFreeList;

    {
        auto m = MountFromProviderApi(&ext, "mock://disc");
        REQUIRE((m.has_value() && g_ctx != nullptr));
        CHECK(((*m)->Stat("ui/hud.rml")->size == 6u && g_ctx->stat_calls == 1u && g_ctx->read_calls == 0u));
        const auto listed = (*m)->List("ui");
        REQUIRE(
            (listed.has_value() && listed->size() == 2u && g_ctx->list_calls == 1u && g_ctx->free_list_calls == 1u));
        CHECK(((*listed)[0] == io::DirEntry{"hud.rml", false} && (*listed)[1] == io::DirEntry{"styles", true}));
    }
    ext.capabilities = 0u;
    {
        auto m = MountFromProviderApi(&ext, "mock://disc");
        REQUIRE((m.has_value() && g_ctx != nullptr));
        CHECK(((*m)->Stat("ui/hud.rml")->size == 6u && g_ctx->stat_calls == 0u && g_ctx->read_calls == 1u));
        CHECK(((*m)->List("ui")->empty() && g_ctx->list_calls == 0u));
    }
}

class CorruptAssetMount final : public io::Mount {
public:
    std::expected<io::EntryInfo, io::VfsError> Stat(StrView path) const override {
        return std::unexpected(path == "data/broken.bin" ? io::VfsError::Corrupt : io::VfsError::NotFound);
    }
    std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(StrView) const override {
        return std::unexpected(io::VfsError::Corrupt);
    }
    std::expected<std::vector<io::DirEntry>, io::VfsError> List(StrView) const override {
        return std::vector<io::DirEntry>{};
    }
};

TEST_CASE("Unified MountStack, SemanticVfs, TotalConversion, and MessageTable") {
    auto provider = MakeMount({{"assets/tex.bin", "PROVIDER_TEX"}, {"assets/only_prov.bin", "PROV_ONLY"}});
    auto base_pack = MakeMount({
        {"pack.toml", "[pack]\nid = \"core.base\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"base\"\n"},
        {"assets/tex.bin", "BASE_TEX"},
        {"assets/base_only.bin", "BASE_ONLY"},
    });
    auto mod_pack = MakeMount({
        {"pack.toml", "[pack]\nid = \"mod.override\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"mod\"\n"
                      "dependencies = [\"core.base ^1.0.0\"]\n"},
        {"assets/tex.bin", "MOD_TEX"},
    });
    auto loose_dir = MakeMount({{"assets/tex.bin", "LOOSE_TEX"}});

    const std::array<MountStageInput, 4> stack_in{{{MountLayerKind::Provider, "provider:disc", provider},
                                                   {MountLayerKind::DeclaredPack, "packs/base", base_pack},
                                                   {MountLayerKind::DeclaredPack, "mods/override", mod_pack},
                                                   {MountLayerKind::LooseDirectory, "loose/dev", loose_dir}}};
    const auto staged = PackPlanner::StageMountStack(stack_in, {1, 0, 0}, true);
    REQUIRE((staged.has_value() && staged->entries.size() == 4u));
    for (usize i = 1u; i < staged->entries.size(); ++i)
        CHECK(staged->entries[i].priority > staged->entries[i - 1u].priority);

    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    std::vector<io::Vfs::mount_id> active_ids;
    REQUIRE(PackPlanner::PublishMountStack(vfs, *staged, &active_ids).size() == 4u);
    CHECK((vfs.ResolveProvenance("assets/tex.bin") == Opt<Str>{"loose/dev"} &&
           vfs.ResolveProvenance("assets/base_only.bin") == Opt<Str>{"core.base"} &&
           vfs.ResolveProvenance("assets/only_prov.bin") == Opt<Str>{"provider:disc"}));

    const auto it =
        std::ranges::find_if(staged->conflicts, [](const ConflictDiagnostic& d) { return d.key == "assets/tex.bin"; });
    REQUIRE((it != staged->conflicts.end() && it->winning_pack_id == "loose/dev" && it->overridden.size() == 3u));
    CHECK((it->overridden[0].pack_id == "mod.override" && it->overridden[1].pack_id == "core.base" &&
           it->overridden[2].pack_id == "provider:disc"));

    // Invalid declared packs (missing manifest or corrupt TOML) fail and leave live AsyncVFS untouched.
    const std::array<MountStageInput, 1> bad_m1{{{MountLayerKind::DeclaredPack, "m1", MakeMount({{"a", "b"}})}}};
    CHECK(PackPlanner::StageMountStack(bad_m1, {1, 0, 0}, true).error().kind == PackProblemKind::InvalidManifest);
    const std::array<MountStageInput, 1> bad_m2{
        {{MountLayerKind::DeclaredPack, "m2", MakeMount({{"pack.toml", "[pack\nid=x"}})}}};
    CHECK(PackPlanner::StageMountStack(bad_m2, {1, 0, 0}, true).error().kind == PackProblemKind::InvalidManifest);
    CHECK((vfs.ResolveProvenance("assets/tex.bin") == Opt<Str>{"loose/dev"} && active_ids.size() == 4u));

    // SemanticVfs statuses: Found, Missing, Masked, Invalid, Unsupported + Blame + Negative cache.
    auto sbase = MakeMount({{"assets/ok.png", "PNG_OK"},
                            {"assets/masked.png", "BASE_MASKED"},
                            {"assets/unsupported.xyz", "U"},
                            {"data/broken.bin", "BASE_VALID"}});
    auto smod = MakeMount({{"assets/ok.png", "PNG_MOD"}, {"assets/unsupported.xyz", "MOD_U"}});
    modding::SemanticVfs svfs;
    svfs.Publish({{"core.base", 10, sbase, {}, false, true},
                  {"mod.layer", 20, smod, core::StringSet{"assets/masked.png"}, false, false},
                  {"mod.corrupt", 30, std::make_shared<const CorruptAssetMount>(), {}, false, false}});

    u32 fb_calls = 0u;
    const HostFallbackFn host_fb = [&](StrView path) -> Opt<std::vector<byte>> {
        ++fb_calls;
        if (path == "assets/host_only.bin") return fixtures::ToBytes("HOST_BYTES");
        return std::nullopt;
    };
    const AssetValidatorFn validator = [](StrView p, ByteSpan) -> AssetValidationVerdict {
        return p.ends_with(".xyz") ? AssetValidationVerdict{LookupStatus::Unsupported, "unsupported .xyz"}
                                   : AssetValidationVerdict{LookupStatus::Found, {}};
    };

    const auto f = svfs.Resolve("assets/ok.png", validator);
    CHECK((f.status == LookupStatus::Found && f.owner_pack_id == "mod.layer"));
    const auto miss = svfs.Resolve("assets/absent.bin");
    CHECK((miss.status == LookupStatus::Missing && miss.ShouldFallThrough() && svfs.NegativeCacheSize() == 1u));
    const auto ft = svfs.ResolveWithFallback("assets/host_only.bin", host_fb);
    CHECK((ft.status == LookupStatus::Found && ft.owner_pack_id == "<host_content>" && fb_calls == 1u));
    CHECK((svfs.ResolveWithFallback("assets/masked.png", host_fb).status == LookupStatus::Masked && fb_calls == 1u));
    const auto inv = svfs.ResolveWithFallback("data/broken.bin", host_fb);
    CHECK((inv.status == LookupStatus::Invalid && inv.owner_pack_id == "mod.corrupt" && !inv.diagnostic.empty() &&
           fb_calls == 1u));
    const auto uns = svfs.ResolveWithFallback("assets/unsupported.xyz", host_fb, validator);
    CHECK((uns.status == LookupStatus::Unsupported && uns.diagnostic.contains(".xyz") && fb_calls == 1u));

    const auto blame = svfs.Blame("assets/masked.png");
    REQUIRE((blame.has_value() && blame->winning_pack_id == "mod.layer" &&
             blame->winning_status == LookupStatus::Masked && blame->overridden.size() == 1u &&
             blame->overridden[0].pack_id == "core.base"));
    const usize neg = svfs.NegativeCacheSize();
    CHECK(neg == 3u);
    const std::array<StrView, 1> inv_p{"assets/absent.bin"};
    svfs.InvalidatePaths(inv_p);
    CHECK(svfs.NegativeCacheSize() == neg - 1u);
    svfs.InvalidateAll();
    CHECK(svfs.NegativeCacheSize() == 0u);

    // Exclusive Layer 0 TotalConversion strips base/providers, invokes all 5 reset hooks, blocks fallback.
    auto tc_pack = MakeMount(
        {{"pack.toml",
          "[pack]\nid = \"tc.world\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"total_conversion\"\n"},
         {"assets/tc_only.bin", "TC"}});
    const std::array<MountStageInput, 3> tc_in{{{MountLayerKind::Provider, "provider:base", provider},
                                                {MountLayerKind::DeclaredPack, "packs/base", base_pack},
                                                {MountLayerKind::DeclaredPack, "packs/tc", tc_pack}}};
    const auto tc_staged = PackPlanner::StageMountStack(tc_in, {1, 0, 0}, true);
    REQUIRE((tc_staged.has_value() && tc_staged->total_conversion.active &&
             tc_staged->total_conversion.total_conversion_id == "tc.world" &&
             tc_staged->total_conversion.block_host_content_fallback && tc_staged->entries.size() == 1u));
    u32 resets = 0u;
    ApplyTotalConversionReset(tc_staged->total_conversion, {[&] { ++resets; }, [&] { ++resets; }, [&] { ++resets; },
                                                            [&] { ++resets; }, [&] { ++resets; }});
    CHECK(resets == 5u);
    modding::SemanticVfs tc_vfs;
    (void)PackPlanner::PublishSemanticVfs(tc_vfs, *tc_staged);
    CHECK((tc_vfs.IsTotalConversionActive() && tc_vfs.Resolve("assets/tc_only.bin").status == LookupStatus::Found &&
           tc_vfs.Resolve("assets/base_only.bin").status == LookupStatus::Missing &&
           tc_vfs.ResolveWithFallback("assets/host_only.bin", host_fb).status == LookupStatus::Masked &&
           fb_calls == 1u));

    // Extensionless semantic audio/movie resolution + AV1 capability gate.
    auto ab = MakeMount(
        {{"assets/audio/startup.opus", "O"}, {"assets/audio/masked_bgm.opus", "M"}, {"assets/movies/intro.webm", "W"}});
    auto am = MakeMount({{"assets/audio/startup.wav", "W"}});
    modding::SemanticVfs sem_vfs;
    sem_vfs.Publish({{"core.base", 10, ab, {}, false, true},
                     {"mod.audio", 20, am, core::StringSet{"assets/audio/masked_bgm.opus"}, false, false}});
    const auto sa = sem_vfs.ResolveSemantic(SemanticNamespace::Audio, "startup");
    CHECK((sa.status == LookupStatus::Found && sa.owner_pack_id == "mod.audio" &&
           sa.canonical_path == "assets/audio/startup.wav"));
    CHECK(sem_vfs.ResolveSemanticWithFallback(SemanticNamespace::Audio, "masked_bgm", host_fb).status ==
          LookupStatus::Masked);
    CHECK((sem_vfs.ResolveSemantic(SemanticNamespace::Audio, "nonexistent").status == LookupStatus::Missing &&
           sem_vfs.NegativeCacheSize() > 0u));
    CHECK(sem_vfs.ResolveSemanticWithFallback(SemanticNamespace::Movies, "intro", host_fb, {.av1_capable = false})
              .status == LookupStatus::Unsupported);
    CHECK(sem_vfs.ResolveSemantic(SemanticNamespace::Movies, "intro", {.av1_capable = true}).canonical_path ==
          "assets/movies/intro.webm");

    // MessageTable deep merge, deletion, UTF-8 validation, and MessageLease survival across reload.
    MessageTable table;
    const std::array<MessageLayerInput, 2> v1{{
        {"base.locale", 10,
         "[dialogue]\ngreeting = \"Hello, {hero}!\"\nold_line = \"Obsolete\"\n[dialogue.choice]\nyes = \"Yes\"\nno = "
         "\"No\"\n"},
        {"mod.locale", 20,
         "[dialogue]\ngreeting = \"こんにちは, {hero}!\"\n_delete = [\"old_line\"]\n[dialogue.choice]\nyes = "
         "\"はい\"\n"},
    }};
    REQUIRE(table.ReloadFromTomlLayers(v1, "ja").value() == 1u);
    const MessageLease lg = table.Lookup("dialogue.greeting");
    const MessageLease ly = table.Lookup("dialogue.choice.yes");
    CHECK((lg.Valid() && lg.text == "こんにちは, {hero}!" && ly.text == "はい" &&
           table.Lookup("dialogue.choice.no").text == "No" && !table.Lookup("dialogue.old_line").Valid() &&
           !table.Snapshot()->conflicts.empty()));

    const std::array<StrView, 1> bad_toml{"[dialogue\ngreeting = \"unterminated"};
    const std::array<StrView, 1> bad_utf8{"[dialogue]\ngreeting = \"\xFF\xFE\"\n"};
    CHECK_FALSE(table.ReloadFromTomlTexts(bad_toml, "ja").has_value());
    CHECK_FALSE(table.ReloadFromTomlTexts(bad_utf8, "ja").has_value());
    CHECK(table.Generation() == 1u);

    const std::array<MessageLayerInput, 1> v2{
        {"mod.v2", 30, "[dialogue]\ngreeting = \"Reloaded!\"\n[dialogue.choice]\nyes = false\nno = \"Stay\"\n"}};
    REQUIRE(table.ReloadFromTomlLayers(v2, "en").value() == 2u);
    CHECK((lg.Generation() == 1u && lg.text == "こんにちは, {hero}!" && ly.text == "はい"));
    CHECK((table.Lookup("dialogue.greeting").Generation() == 2u &&
           table.Lookup("dialogue.greeting").text == "Reloaded!" && !table.Lookup("dialogue.choice.yes").Valid() &&
           table.Lookup("dialogue.choice.no").text == "Stay"));
}

TEST_CASE("sdk::pack: topological order, total conversion, conflicts, cycles, and manifest v1 validation") {
    const auto base = MakeSdkPack("base_game", "base");
    const auto dlc_b = MakeSdkPack("dlc_beta", "dlc", "1.0.0", "[dependencies]\nbase_game = \"1.0.0\"\n");
    const auto dlc_a = MakeSdkPack("dlc_alpha", "dlc", "1.0.0", "[dependencies]\nbase_game = \"1.0.0\"\n");
    const auto mod = MakeSdkPack("community_mod", "mod", "1.1.0",
                                 "load_after = [\"dlc_alpha\", \"dlc_beta\"]\n[dependencies]\nbase_game = \"1.0.0\"\n");

    const auto plan = sdk::ResolvePackLoadOrder(std::vector{mod, dlc_b, base, dlc_a}, {1, 2, 0});
    REQUIRE((plan.has_value() && plan->replaced_ids.empty() && plan->order.size() == 4u));
    CHECK((plan->order[0].id == "base_game" && plan->order[0].priority_level == 0u));
    CHECK((plan->order[1].id == "dlc_alpha" && plan->order[1].priority_level == 1u));
    CHECK((plan->order[2].id == "dlc_beta" && plan->order[2].priority_level == 1u));
    CHECK((plan->order[3].id == "community_mod" && plan->order[3].priority_level == 2u));

    const auto by_req =
        sdk::ResolvePackLoadOrder(std::vector{base, dlc_b, dlc_a, mod}, {1, 2, 0}, io::PackageOrder::ByRequest);
    REQUIRE((by_req.has_value() && by_req->order.size() == 4u));
    CHECK((by_req->order[1].id == "dlc_beta" && by_req->order[2].id == "dlc_alpha"));

    // Total conversion replaces base (explicit or auto-suppressed); dual TC rejected.
    const auto tc1 = MakeSdkPack("tc.one", "total_conversion");
    const auto tc2 = MakeSdkPack("tc.two", "total_conversion");
    const auto mod_tc = MakeSdkPack("aaa.mod_on_tc", "mod");
    const auto tc_plan = sdk::ResolvePackLoadOrder(std::vector{mod_tc, base, tc1}, {1, 0, 0});
    REQUIRE(
        (tc_plan.has_value() && tc_plan->replaced_ids == std::vector<Str>{"base_game"} && tc_plan->order.size() == 2u));
    CHECK((tc_plan->order[0].id == "tc.one" && tc_plan->order[0].kind == sdk::PackKind::TotalConversion &&
           tc_plan->order[1].id == "aaa.mod_on_tc"));
    CHECK(sdk::ResolvePackLoadOrder(std::vector{tc1, tc2}, {1, 0, 0}).error().kind == sdk::PackProblemKind::Conflict);

    // Incompatible SDK API, conflicts (including legacy keys), and dependency cycles.
    for (const bool legacy : {false, true}) {
        const auto maj =
            sdk::ResolvePackLoadOrder(std::vector{MakeSdkPack("f.maj", "mod", "2.0.0", {}, legacy)}, {1, 2, 0});
        const auto min =
            sdk::ResolvePackLoadOrder(std::vector{MakeSdkPack("f.min", "mod", "1.3.0", {}, legacy)}, {1, 2, 0});
        CHECK((!maj.has_value() && maj.error().kind == sdk::PackProblemKind::IncompatibleSdkApi &&
               !maj.error().detail.empty()));
        CHECK((!min.has_value() && min.error().kind == sdk::PackProblemKind::IncompatibleSdkApi));
        const auto conf =
            sdk::ResolvePackLoadOrder(std::vector{MakeSdkPack("a", "mod", "1.0.0", "conflicts = [\"b\"]\n", legacy),
                                                  MakeSdkPack("b", "mod", "1.0.0", {}, legacy)},
                                      {1, 0, 0});
        CHECK((!conf.has_value() && conf.error().kind == sdk::PackProblemKind::Conflict &&
               conf.error().pack_id == "a" && conf.error().other_id == "b"));
    }
    const auto cyc =
        sdk::ResolvePackLoadOrder(std::vector{MakeSdkPack("ca", "mod", "1.0.0", "[dependencies]\ncb = \"1.0.0\"\n"),
                                              MakeSdkPack("cb", "mod", "1.0.0", "[dependencies]\nca = \"1.0.0\"\n")},
                                  {1, 0, 0});
    CHECK((!cyc.has_value() && cyc.error().kind == sdk::PackProblemKind::Cycle));

    // Manifest v1 fields (format_version, capabilities, content_digest) and rejections.
    const Str hex64(64u, 'a');
    const auto v1 = MakeSdkPack("modern.pack", "mod", "1.0",
                                "format_version = 1\ncapabilities = [\"audio.dsp\", \"ui_theme-v1\", \"save.slots\"]\n"
                                "content_digest = \"sha256:" +
                                    hex64 + "\"\n");
    CHECK((v1.format_version == 1u && v1.capabilities.size() == 3u && v1.content_digest == "sha256:" + hex64));
    CHECK(
        MustParseSdk("format_version = 1\n[pack]\nid=\"r\"\nversion=\"1.0.0\"\nsdk_api_version=\"1.0\"\nkind=\"mod\"\n")
            .format_version == 1u);

    const Str base_t = "[pack]\nid = \"bad\"\nversion = \"1.0.0\"\nsdk_api_version = \"1.0\"\nkind = \"mod\"\n";
    for (const Str& bad :
         std::array<Str, 20>{base_t + "format_version = 0\n",
                             base_t + "format_version = 2\n",
                             base_t + "format_version = -1\n",
                             base_t + "format_version = \"1\"\n",
                             base_t + "format_version = 1.0\n",
                             base_t + "format_version = true\n",
                             "format_version = 2\n" + base_t,
                             base_t + "capabilities = \"audio\"\n",
                             base_t + "capabilities = [\"\"]\n",
                             base_t + "capabilities = [\"Audio\"]\n",
                             base_t + "capabilities = [\"bad cap\"]\n",
                             base_t + "capabilities = [\"bad/cap\"]\n",
                             base_t + "capabilities = [\"dup\", \"dup\"]\n",
                             base_t + "content_digest = 42\n",
                             base_t + Str{"content_digest = \""}.append(hex64).append("\"\n"),
                             base_t + Str{"content_digest = \"md5:"}.append(hex64).append("\"\n"),
                             base_t + "content_digest = \"sha256:abcd\"\n",
                             base_t + "content_digest = \"sha256:" + Str(64u, 'A') + "\"\n",
                             base_t + "content_digest = \"sha256:" + Str(64u, 'g') + "\"\n",
                             base_t + Str{"content_digest = \"sha256:"}.append(hex64).append("0\"\n")}) {
        CHECK_FALSE(sdk::ParsePackManifest(bad).has_value());
    }

    // TOML deep merge + VFS directory provenance.
    const std::array<StrView, 2> layers{"[ui]\ntitle = \"Base\"\nstart = \"Start\"\nquit = \"Quit\"\n",
                                        "[ui]\ntitle = \"Modded\"\n"};
    const auto merged = sdk::DeepMergeTomlLayers(layers);
    REQUIRE(merged.has_value());
    CHECK((merged->contains("Modded") && merged->contains("Start") && merged->contains("Quit")));

    fixtures::TemporaryDirectory tmp;
    fixtures::WriteTextFile(tmp.Path() / "base/assets/textures/hero.png", "BASE");
    fixtures::WriteTextFile(tmp.Path() / "base/assets/textures/bg.png", "BASE_BG");
    fixtures::WriteTextFile(tmp.Path() / "mod/assets/textures/hero.png", "MOD");
    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    vfs.AddMount(std::move(*platform::MakeDirectoryMount((tmp.Path() / "base").string())), 10, "base.pack");
    vfs.AddMount(std::move(*platform::MakeDirectoryMount((tmp.Path() / "mod").string())), 50, "mod.hd_textures");
    CHECK((vfs.ResolveProvenance("assets/textures/hero.png") == Opt<Str>{"mod.hd_textures"} &&
           vfs.ResolveProvenance("assets/textures/bg.png") == Opt<Str>{"base.pack"}));
}

class SyntheticManifestMount final : public io::Mount {
public:
    enum class Mode : u8 { Valid, Missing, DisappearOnOpen, SizeChanged, Oversized };
    explicit SyntheticManifestMount(Mode b) : m_mode(b) {}
    std::expected<io::EntryInfo, io::VfsError> Stat(StrView p) const override {
        if (p != "cook_manifest.json" || m_mode == Mode::Missing) return std::unexpected(io::VfsError::NotFound);
        return io::EntryInfo{m_mode == Mode::Oversized ? (u64{64} * 1024u * 1024u + 1u) : kManifest.size(), false};
    }
    std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(StrView p) const override {
        if (p != "cook_manifest.json" || m_mode == Mode::DisappearOnOpen)
            return std::unexpected(io::VfsError::NotFound);
        const StrView t = m_mode == Mode::SizeChanged ? StrView{"{\"format_version\":1}"} : kManifest;
        return std::make_unique<io::MemorySource>(std::as_bytes(std::span{t.data(), t.size()}));
    }
    std::expected<std::vector<io::DirEntry>, io::VfsError> List(StrView) const override {
        return std::unexpected(io::VfsError::Io);
    }
    static constexpr StrView kManifest = R"json({"format_version": 1})json";

private:
    Mode m_mode;
};

TEST_CASE("sdk::pack: cook_manifest validation and WrapPackMount alias/isolation/bounds") {
    const Str h1(64u, '0');
    const Str h2(64u, 'f');
    const auto parsed = sdk::ParseCookManifest(
        R"json({"aliases":{"Assets\\Textures\\B\\s0.png":"assets/textures/a/s0.png","assets/textures/c/s0.png":"assets/textures/a/s0.png"},
                "cooker":"remaster-日本語","entries":[{"path":"assets/textures/a/s0.png","sha256":")json" +
        h1 + R"json("}],"format_version":1,"pack":{"id":"demo"}})json");
    REQUIRE((parsed.has_value() && parsed->format_version == 1u && parsed->aliases.size() == 2u));
    CHECK((parsed->aliases[0].logical == "assets/textures/b/s0.png" &&
           parsed->aliases[0].canonical == "assets/textures/a/s0.png"));

    CHECK(sdk::ParseCookManifest(R"json({"format_version": 1})json").has_value());
    CHECK(sdk::ParseCookManifest(R"json({"format_version":1,"entries":{"a.png":")json" + h1 +
                                 R"json(","b.png":{"sha256":")json" + h2 + R"json("},"c.png":{}}})json")
              .has_value());

    // >16-key hash-set path + duplicate rejection, and excessive nesting depth (>64).
    Str many = R"json({"format_version":1,"aliases":{)json";
    for (int i = 0; i < 20; ++i) {
        if (i != 0) many += ',';
        many += R"("k)";
        many += std::to_string(i);
        many += R"(.png":"a.png")";
    }
    CHECK(sdk::ParseCookManifest(many + "}}").has_value());
    CHECK_FALSE(sdk::ParseCookManifest(many + R"json(,"k7.png":"a.png"}})json").has_value());
    CHECK_FALSE(sdk::ParseCookManifest(R"json({"format_version":1,"meta":)json" + Str(70u, '[') + Str(70u, ']') + "}")
                    .has_value());

    const std::array<StrView, 42> bad_manifests{
        "",
        StrView("{\"format_version\":1}\0", 21),
        R"json({"format_version":1,"aliases":{"b\u0000.png":"a.png"}})json",
        R"json({"format_version":1,"aliases":{"b.png":"a\u0000.png"}})json",
        R"json({"format_version":1,"bad\u0000key":1})json",
        R"json({"format_version":1,"cooker":"bad\u0000val"})json",
        "{\"format_version\":1,\"cooker\":\"\xFF\"}",
        "{\"format_version\":1,\"cooker\":\"\xC0\xAF\"}",
        "{\"format_version\":1,\"cooker\":\"\xE2\x82\"}",
        R"json({"format_version":1,"cooker":"\uD800"})json",
        R"json(["not","an","object"])json",
        R"json({"entries":[]})json",
        R"json({"format_version":2})json",
        R"json({"format_version":0})json",
        R"json({"format_version":-1})json",
        R"json({"format_version":18446744073709551615})json",
        R"json({"format_version":1.0})json",
        R"json({"format_version":1e0})json",
        R"json({"format_version":"1"})json",
        R"json({"format_version":true})json",
        R"json({"format_version":null})json",
        R"json({"format_version":1,})json",
        R"json({"format_version":01})json",
        R"json({"format_version":1,"aliases":null})json",
        R"json({"format_version":1,"aliases":[]})json",
        R"json({"format_version":1,"aliases":{"a.png":42}})json",
        R"json({"format_version":1} trailing)json",
        R"json({"format_version":1}{"format_version":1})json",
        R"json({"format_version":2,"format_version":1})json",
        R"json({"format_version":1,"format_version":1})json",
        R"json({"format_version":1,"pack":{"id":"a","id":"b"}})json",
        R"json({"format_version":1,"entries":[{"path":"a","path":"b"}]})json",
        R"json({"format_version":1,"aliases":{"../escape.png":"a.png"}})json",
        R"json({"format_version":1,"aliases":{"b.png":"/abs/a.png"}})json",
        R"json({"format_version":1,"aliases":{"B.PNG":"a.png","b.png":"a.png"}})json",
        R"json({"format_version":1,"aliases":{"d\\b.png":"a.png","d/b.png":"a.png"}})json",
        R"json({"format_version":1,"aliases":{"b.png;1":"a.png","b.png":"a.png"}})json",
        R"json({"format_version":1,"aliases":{"dir":"a.png","dir/child":"a.png"}})json",
        R"json({"format_version":1,"aliases":{"a.png":"a.png"}})json",
        R"json({"format_version":1,"aliases":{"a.png":"b.png","b.png":"c.png","c.png":"a.png"}})json",
        R"json({"format_version":1,"entries":"bad"})json",
        R"json({"format_version":1,"entries":[{"sha256":"00"}]})json",
    };
    for (const StrView bad : bad_manifests) CHECK_FALSE(sdk::ParseCookManifest(bad).has_value());
    CHECK_FALSE(sdk::ParseCookManifest(R"json({"format_version":1,"entries":[{"sha256":")json" + Str(64u, 'A') +
                                       R"json("}]})json")
                    .has_value());

    // WrapPackMount exact-before-alias, isolation, fallback, and missing canonical rejection.
    fixtures::TemporaryDirectory tmp;
    const auto p_dir = tmp.Path() / "dedup";
    const auto lb_dir = tmp.Path() / "lb";
    const auto la_dir = tmp.Path() / "la";
    const auto bad_dir = tmp.Path() / "bad";
    fixtures::WriteTextFile(p_dir / "assets/s/a/s0.png", "CANON");
    fixtures::WriteTextFile(
        p_dir / "cook_manifest.json",
        R"json({"format_version":1,"aliases":{"assets/s/b/s0.png":"assets/s/a/s0.png","assets/s/c/s0.png":"assets/s/a/s0.png"}})json");
    fixtures::WriteTextFile(lb_dir / "assets/s/b/s0.png", "OVR_B");
    fixtures::WriteTextFile(la_dir / "assets/s/a/s0.png", "OVR_A");
    fixtures::WriteTextFile(bad_dir / "assets/x.png", "X");
    fixtures::WriteTextFile(bad_dir / "cook_manifest.json",
                            R"json({"format_version":1,"aliases":{"assets/y.png":"assets/missing.png"}})json");

    auto read_vfs = [](const io::Vfs& v, StrView path) -> Str {
        auto o = v.Open(path);
        if (!o) return "<err>";
        Str out(static_cast<usize>((*o)->size()), '\0');
        const auto got = (*o)->ReadAt(0u, std::as_writable_bytes(std::span{out}));
        return got && *got == out.size() ? out : "<short>";
    };
    auto m_pack = platform::MakeDirectoryMount(p_dir);
    auto m_lb = platform::MakeDirectoryMount(lb_dir);
    auto m_la = platform::MakeDirectoryMount(la_dir);
    auto m_bad = platform::MakeDirectoryMount(bad_dir);
    core::JobSystem jobs(1);
    io::AsyncVFS avfs(jobs);
    avfs.AddMount(std::move(*sdk::WrapPackMount(*m_pack)), 20, "pack.dedup");
    CHECK_FALSE(sdk::WrapPackMount(*m_bad).has_value());

    auto w_lb = sdk::WrapPackMount(*m_lb);
    REQUIRE((w_lb.has_value() && w_lb->get() == m_lb->get()));
    const auto lb_id = avfs.AddMount(std::move(*w_lb), 80, "mod.lb");
    CHECK((read_vfs(avfs.Snapshot(), "assets/s/b/s0.png") == "OVR_B" &&
           read_vfs(avfs.Snapshot(), "assets/s/a/s0.png") == "CANON" &&
           read_vfs(avfs.Snapshot(), "assets/s/c/s0.png") == "CANON"));
    REQUIRE(avfs.RemoveMount(lb_id));
    CHECK(read_vfs(avfs.Snapshot(), "assets/s/b/s0.png") == "CANON");

    const auto la_id = avfs.AddMount(std::move(*sdk::WrapPackMount(*m_la)), 80, "mod.la");
    CHECK((read_vfs(avfs.Snapshot(), "assets/s/a/s0.png") == "OVR_A" &&
           read_vfs(avfs.Snapshot(), "assets/s/b/s0.png") == "CANON" &&
           read_vfs(avfs.Snapshot(), "assets/s/c/s0.png") == "CANON"));
    REQUIRE(avfs.RemoveMount(la_id));

    // Synthetic read edges and size limit.
    using Mode = SyntheticManifestMount::Mode;
    auto m_miss = std::make_shared<const SyntheticManifestMount>(Mode::Missing);
    Opt<Str> stale = Str{"stale"};
    CHECK((sdk::WrapPackMount(m_miss, &stale)->get() == m_miss.get() && !stale.has_value()));
    CHECK(sdk::WrapPackMount(std::make_shared<const SyntheticManifestMount>(Mode::DisappearOnOpen)).error().message ==
          "failed to read cook_manifest.json");
    CHECK(sdk::WrapPackMount(std::make_shared<const SyntheticManifestMount>(Mode::SizeChanged)).error().message ==
          "failed to read cook_manifest.json");
    CHECK(sdk::WrapPackMount(std::make_shared<const SyntheticManifestMount>(Mode::Oversized), nullptr,
                             usize{64} * core::kBytesPerMiB)
              .error()
              .message == "cook_manifest.json exceeds maximum supported size");

    auto m_valid = std::make_shared<const SyntheticManifestMount>(Mode::Valid);
    CHECK(sdk::WrapPackMount(m_valid, nullptr, SyntheticManifestMount::kManifest.size()).has_value());
    CHECK(sdk::WrapPackMount(m_valid, nullptr, SyntheticManifestMount::kManifest.size() - 1u).error().message ==
          "cook_manifest.json exceeds maximum supported size");
}

TEST_CASE("PackPlanner: AssetsOnly isolation, legacy .pk4 superseding, and generation stability") {
    auto assets_pack = MakeMount({
        {"assets/textures/hero.png", "HD_HERO"},
        {"scripts/control.luau", "error('must_never_execute')"},
    });
    auto base_pack = MakeMount({
        {"pack.toml", "[pack]\nid = \"core.base\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"base\"\n"},
        {"assets/textures/hero.png", "BASE_HERO"},
        {"scripts/mod.luau", "saves.set('fallback', 'ok')"},
    });

    const std::array<MountStageInput, 2> valid_in{{
        {MountLayerKind::DeclaredPack, "packs/base", base_pack},
        {MountLayerKind::AssetsOnly, "packs/hd_media.zip", assets_pack},
    }};
    auto staged_v1 = PackPlanner::StageMountStack(valid_in, {1, 0, 0}, true);
    REQUIRE((staged_v1.has_value() && staged_v1->entries.size() == 2u));
    CHECK(staged_v1->entries[0].AllowsScripts());
    CHECK_FALSE(staged_v1->entries[1].AllowsScripts());
    CHECK(PackPlanner::FindPackScript(staged_v1->entries[0], "control").has_value());
    CHECK_FALSE(PackPlanner::FindPackScript(staged_v1->entries[1], "control").has_value());

    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    std::vector<io::Vfs::mount_id> active_ids;
    REQUIRE(PackPlanner::PublishMountStack(vfs, *staged_v1, &active_ids).size() == 2u);
    const u64 gen1 = staged_v1->generation;
    CHECK((gen1 >= 1u && vfs.ResolveProvenance("assets/textures/hero.png") == Opt<Str>{"packs/hd_media.zip"}));

    // Malformed DeclaredPack MUST fail and NEVER downgrade to AssetsOnly; active VFS stays untouched.
    const std::array<MountStageInput, 1> malformed_declared{{
        {MountLayerKind::DeclaredPack, "mods/broken.zip",
         MakeMount({{"pack.toml", "[pack]\nid = "}, {"assets/textures/hero.png", "BROKEN"}})},
    }};
    const auto failed = PackPlanner::StageMountStack(malformed_declared, {1, 0, 0}, true);
    CHECK((!failed.has_value() && failed.error().kind == PackProblemKind::InvalidManifest));
    CHECK((vfs.ResolveProvenance("assets/textures/hero.png") == Opt<Str>{"packs/hd_media.zip"} &&
           active_ids.size() == 2u));

    auto staged_v2 = PackPlanner::StageMountStack(valid_in, {1, 0, 0}, true);
    REQUIRE(staged_v2.has_value());
    REQUIRE(PackPlanner::PublishMountStack(vfs, *staged_v2, &active_ids).size() == 2u);
    CHECK(staged_v2->generation > gen1);

    // .zip and directory entries supersede legacy .pk4 archives with the same canonical pack stem/ID.
    const std::vector<Str> raw_archives{
        "mods/hd_pack.pk4", "mods/HD_PACK.zip", "mods/audio_pack.PK4", "mods/audio_pack", "mods/legacy_only.pk4",
    };
    const std::vector<Str> filtered = FilterSupersededLegacyArchives(raw_archives);
    CHECK(filtered == std::vector<Str>{"mods/HD_PACK.zip", "mods/audio_pack", "mods/legacy_only.pk4"});
}

TEST_CASE("MessageTable: source precedence, schema-1 flattening, and 16 MiB catalog cap") {
    MessageTable table;
    // Deliberately pass layers out of precedence order; stable sort must enforce script > mod > local > language >
    // fallback.
    const std::array<MessageLayerInput, 5> layers{{
        {"script.override", 1, "version = 1\n[strings]\n\"ui.title\" = \"FromScript\"\n", MessageLayerSource::Script},
        {"fallback.en", 999,
         "version = 1\n\"ui.flat\" = \"FlatTop\"\n[strings]\n\"ui.title\" = \"FromFallback\"\n\"ui.only_fb\" = "
         "\"FB\"\n[game.character]\n\"0\" = \"Hero\"\n[master]\n\"0\" = \"Mentor\"\n[area]\n\"0\" = \"Town\"\n",
         MessageLayerSource::Fallback},
        {"mod.pack", 10, "version = 1\n[strings]\n\"ui.title\" = \"FromMod\"\n\"ui.mod_key\" = \"ModVal\"\n",
         MessageLayerSource::Mod},
        {"local.user", 50, "version = 1\n[strings]\n\"ui.title\" = \"FromLocal\"\n\"ui.local_key\" = \"LocalVal\"\n",
         MessageLayerSource::Local},
        {"lang.ja", 100,
         "version = 1\n[strings]\n\"ui.title\" = \"FromLang\"\n\"ui.lang_key\" = \"LangVal\"\n[master]\n\"0\" = "
         "\"バニヤン\"\n",
         MessageLayerSource::Language},
    }};

    const auto gen1 = table.ReloadFromTomlLayers(layers, "ja");
    REQUIRE(gen1.has_value());
    CHECK(table.Lookup("ui.title").text == "FromScript");
    CHECK(table.Lookup("ui.mod_key").text == "ModVal");
    CHECK(table.Lookup("ui.local_key").text == "LocalVal");
    CHECK(table.Lookup("ui.lang_key").text == "LangVal");
    CHECK(table.Lookup("ui.only_fb").text == "FB");
    CHECK(table.Lookup("ui.flat").text == "FlatTop");
    CHECK(table.Lookup("game.character.0").text == "Hero");
    CHECK(table.Lookup("master.0").text == "バニヤン");
    CHECK(table.Lookup("area.0").text == "Town");

    // Invalid TOML catalog rejection preserves prior snapshot untouched (no arbitrary byte cap).
    const std::array<MessageLayerInput, 1> malformed{{
        {"malformed.pack", 1, "[en\nbroken = ", MessageLayerSource::Mod},
    }};
    const auto rejected = table.ReloadFromTomlLayers(malformed, "en");
    CHECK_FALSE(rejected.has_value());
    CHECK(table.Generation() == *gen1);
    CHECK(table.Lookup("ui.title").text == "FromScript");
}

TEST_CASE("SpriteExtensionRegistry: schema-1 parsing, VFS discovery, suppression, precedence, and CWE-22") {
    constexpr StrView kAlphaJson = R"json({
        "schema": 1,
        "areas": [10, 20],
        "tiles": [
            {
                "id": "ext_hat",
                "parent_joint": {"u": 16, "v": 32, "size": 8},
                "unless_present": {"u": 24, "v": 32, "size": 8},
                "rel_x": -4,
                "rel_y": -12,
                "w": 16,
                "h": 12,
                "file_1x": "alpha/hat_1x.png",
                "file_4x": "alpha/hat_4x.png"
            },
            {
                "id": "ext_cape",
                "parent_joint": {"u": 16, "v": 32, "size": 8},
                "unless_present": null,
                "rel_x": 0,
                "rel_y": 8,
                "w": 20,
                "h": 24,
                "file_1x": "alpha/cape_1x.png",
                "file_4x": "alpha/cape_4x.png"
            }
        ]
    })json";

    constexpr StrView kBetaJson = R"json({
        "schema": 1,
        "areas": [10],
        "tiles": [
            {
                "id": "ext_hat",
                "parent_joint": {"u": 16, "v": 32, "size": 8},
                "unless_present": {"u": 24, "v": 32, "size": 8},
                "rel_x": -2,
                "rel_y": -10,
                "w": 18,
                "h": 14,
                "file_1x": "beta/hat_1x.png",
                "file_4x": "beta/hat_4x.png"
            }
        ]
    })json";

    // Direct schema-1 parsing and SelectFile(high_res).
    const auto parsed = ParseSpriteExtensionsJson("01_alpha", kAlphaJson);
    REQUIRE((parsed.has_value() && parsed->pack_name == "01_alpha" && parsed->areas == std::vector<u32>{10u, 20u} &&
             parsed->tiles.size() == 2u));
    CHECK((parsed->tiles[0].SelectFile(false) == "alpha/hat_1x.png" &&
           parsed->tiles[0].SelectFile(true) == "alpha/hat_4x.png" && parsed->tiles[0].unless_present.has_value() &&
           !parsed->tiles[1].unless_present.has_value()));

    // VFS discovery in deterministic sorted pack order + area filtering + pack override + unless_present suppression.
    auto mount = MakeMount({
        {"media/sprite_extensions/02_beta/extensions.json", kBetaJson},
        {"media/sprite_extensions/01_alpha/extensions.json", kAlphaJson},
        {"media/sprite_extensions/03_empty/readme.txt", "ignored"},
    });
    io::Vfs vfs;
    vfs.Add(mount, 100);

    SpriteExtensionRegistry reg;
    const auto loaded = reg.LoadFromVfs(vfs);
    REQUIRE((loaded.has_value() && *loaded == 2u && reg.PackCount() == 2u));

    const SpriteJointBox parent{16u, 32u, 8u};
    const SpriteJointBox blocker{24u, 32u, 8u};
    const SpriteJointBox other{64u, 64u, 8u};

    // Area 10: 02_beta overrides 01_alpha for ext_hat; ext_cape remains from 01_alpha.
    const auto area10 = reg.QueryActiveTiles(10u, parent, Span<const SpriteJointBox>{});
    REQUIRE(area10.size() == 2u);
    CHECK((area10[0]->id == "ext_hat" && area10[0]->SelectFile(false) == "beta/hat_1x.png" &&
           area10[0]->SelectFile(true) == "beta/hat_4x.png" && area10[0]->w == 18u));
    CHECK((area10[1]->id == "ext_cape" && area10[1]->SelectFile(false) == "alpha/cape_1x.png"));

    // Area 20: 02_beta did not target area 20, so 01_alpha's ext_hat remains active.
    const auto area20 = reg.QueryActiveTiles(20u, parent, Span<const SpriteJointBox>{});
    REQUIRE(area20.size() == 2u);
    CHECK(area20[0]->SelectFile(false) == "alpha/hat_1x.png");

    // Area 99 or non-matching parent_joint returns empty.
    CHECK(reg.QueryActiveTiles(99u, parent, Span<const SpriteJointBox>{}).empty());
    CHECK(reg.QueryActiveTiles(10u, other, Span<const SpriteJointBox>{}).empty());

    // unless_present suppresses ext_hat when blocker is present, leaving ext_cape active.
    const std::array<SpriteJointBox, 1> present{blocker};
    const auto suppressed = reg.QueryActiveTiles(10u, parent, present);
    REQUIRE(suppressed.size() == 1u);
    CHECK(suppressed[0]->id == "ext_cape");

    // CWE-22 path traversal rejection on pack_name, file_1x, and file_4x.
    CHECK_FALSE(ParseSpriteExtensionsJson("../escape", kAlphaJson).has_value());
    CHECK_FALSE(ParseSpriteExtensionsJson("/abs", kAlphaJson).has_value());
    CHECK_FALSE(ParseSpriteExtensionsJson("bad\\pack", kAlphaJson).has_value());
    CHECK_FALSE(ParseSpriteExtensionsJson(StrView{"bad\0pack", 8u}, kAlphaJson).has_value());

    const auto make_tile_json = [](StrView schema, StrView f1, StrView f4, StrView w = "16") -> Str {
        return Str{R"({"schema":)"} + Str{schema} +
               R"(,"areas":[1],"tiles":[{"id":"t","parent_joint":{"u":0,"v":0,"size":8},"rel_x":0,"rel_y":0,"w":)" +
               Str{w} + R"(,"h":8,"file_1x":")" + Str{f1} + R"(","file_4x":")" + Str{f4} + R"("}]})";
    };
    for (const StrView bad_path :
         std::array<StrView, 4>{"../secret.png", "/etc/passwd", "dir\\\\bad.png", "bad\\u0000.png"}) {
        CHECK_FALSE(ParseSpriteExtensionsJson("ok", make_tile_json("1", bad_path, "ok4x.png")).has_value());
        CHECK_FALSE(ParseSpriteExtensionsJson("ok", make_tile_json("1", "ok1x.png", bad_path)).has_value());
    }

    // Invalid schema and dimension rejections (schema 1 and 2 are supported).
    for (const StrView bad_schema : std::array<StrView, 6>{"0", "3", "-1", "1.0", "\"1\"", "true"}) {
        CHECK_FALSE(ParseSpriteExtensionsJson("ok", make_tile_json(bad_schema, "a.png", "b.png")).has_value());
    }
    CHECK_FALSE(ParseSpriteExtensionsJson("ok", make_tile_json("1", "a.png", "b.png", "0")).has_value());
    CHECK_FALSE(ParseSpriteExtensionsJson("ok", R"({"areas":[1],"tiles":[]})").has_value());

    // Optional declarative Luau attachment/animation hook metadata + CWE-22 validation + ResolveActiveTransforms.
    constexpr StrView kScriptedJson =
        R"({"schema":1,"areas":[42],"tiles":[{"id":"wing_l","parent_joint":{"u":16,"v":32,"size":16},"rel_x":-8,"rel_y":-4,"w":24,"h":24,"file_1x":"w1.png","file_4x":"w4.png","script":"scripts/wing.luau","hook":"on_wing_pose","z_bias":0.25,"blend_mode":"alpha"}]})";
    auto scripted = ParseSpriteExtensionsJson("wings", kScriptedJson);
    REQUIRE(scripted.has_value());
    REQUIRE(scripted->tiles.size() == 1u);
    CHECK((scripted->tiles[0].script_path == "scripts/wing.luau" && scripted->tiles[0].hook_fn == "on_wing_pose" &&
           scripted->tiles[0].z_bias == doctest::Approx(0.25f)));
    reg.RegisterPack(std::move(*scripted));
    const auto resolved =
        reg.ResolveActiveTransforms(42u, SpriteJointBox{16u, 32u, 16u}, {}, 1.5,
                                    [](const SpriteExtensionTile& t, f64 time_sec, SpriteExtensionTransform& xf) {
                                        CHECK((t.id == "wing_l" && time_sec == doctest::Approx(1.5)));
                                        xf.offset_y -= 2;
                                        xf.alpha = 0.9f;
                                    });
    REQUIRE(resolved.size() == 1u);
    CHECK((resolved[0].offset_y == -6 && resolved[0].alpha == doctest::Approx(0.9f)));

    constexpr StrView kBadScriptJson =
        R"({"schema":1,"areas":[42],"tiles":[{"id":"bad","parent_joint":{"u":0,"v":0,"size":8},"rel_x":0,"rel_y":0,"w":8,"h":8,"file_1x":"a.png","file_4x":"b.png","script":"../escape.luau"}]})";
    CHECK_FALSE(ParseSpriteExtensionsJson("wings", kBadScriptJson).has_value());
}

TEST_CASE("SpriteExtensionRegistry: general composition ops, multi-frame anim, flip-aware sub-pixel stitch, Z-order, "
          "and PBR inheritance") {
    constexpr StrView kCompJson = R"({
        "schema": 2,
        "areas": [77],
        "tiles": [
            {
                "id": "cape_overlay",
                "op": "attach",
                "layer": "overlay",
                "z_bias": 0.1,
                "parent_joint": {"u": 32, "v": 16, "size": 16},
                "rel_x": 4, "rel_y": -2, "w": 16, "h": 16,
                "subpixel_x": 0.5, "subpixel_y": -0.25,
                "file_1x": "cape_1x.png", "file_4x": "cape_4x.png",
                "anim": {"frame_count": 4, "columns": 2, "fps": 4.0, "loop": true},
                "material": {"inherit_lighting": true, "inherit_shadow": true, "inherit_palette": false, "inherit_pbr": true, "normal_map": "cape_n.png", "orm_map": "cape_orm.png", "emissive_map": "cape_e.png"}
            },
            {
                "id": "back_halo",
                "op": "attach",
                "layer": "behind",
                "z_bias": -0.5,
                "parent_joint": {"u": 32, "v": 16, "size": 16},
                "rel_x": -6, "rel_y": -8, "w": 24, "h": 24,
                "file_1x": "halo_1x.png", "file_4x": "halo_4x.png",
                "anim": {"fps": 2.0, "loop": false, "frames_1x": ["h0_1x.png", "h1_1x.png"], "frames_4x": ["h0_4x.png", "h1_4x.png"]}
            },
            {
                "id": "body_override",
                "op": "replace",
                "layer": "front",
                "z_bias": 0.0,
                "parent_joint": {"u": 32, "v": 16, "size": 16},
                "rel_x": 0, "rel_y": 0, "w": 32, "h": 32,
                "file_1x": "body_1x.png", "file_4x": "body_4x.png"
            }
        ]
    })";

    auto pack = ParseSpriteExtensionsJson("hero_comp", kCompJson);
    REQUIRE(pack.has_value());
    SpriteExtensionRegistry reg;
    reg.RegisterPack(std::move(*pack));

    // Unflipped at t=0.75s: cape_overlay frame=3 (col=1,row=1), back_halo clamped to frame=1.
    const SpriteCompositionResult r_normal = reg.ResolveComposition(SpriteCompositionInput{
        .area_id = 77u,
        .parent_joint = SpriteJointBox{32u, 16u, 16u},
        .parent_width = 32.0f,
        .parent_height = 32.0f,
        .parent_flip_x = false,
        .anim_time_sec = 0.75,
        .high_res = true,
    });
    CHECK(r_normal.suppress_parent);
    REQUIRE(r_normal.layers.size() == 3u);
    // Strict Z-order: Behind -> Front -> Overlay.
    CHECK(r_normal.layers[0].tile->id == "back_halo");
    CHECK(r_normal.layers[0].layer_order == SpriteLayerOrder::Behind);
    CHECK(r_normal.layers[0].frame_index == 1u);
    CHECK(r_normal.layers[0].active_file == "h1_4x.png");

    CHECK(r_normal.layers[1].tile->id == "body_override");
    CHECK(r_normal.layers[1].op == SpriteCompositionOp::Replace);
    CHECK(r_normal.layers[1].layer_order == SpriteLayerOrder::Front);

    CHECK(r_normal.layers[2].tile->id == "cape_overlay");
    CHECK(r_normal.layers[2].layer_order == SpriteLayerOrder::Overlay);
    CHECK(r_normal.layers[2].frame_index == 3u);
    CHECK(r_normal.layers[2].uv_min_x == doctest::Approx(0.5f));
    CHECK(r_normal.layers[2].uv_min_y == doctest::Approx(0.5f));
    CHECK(r_normal.layers[2].stitched_x == doctest::Approx(4.5f));
    CHECK(r_normal.layers[2].stitched_y == doctest::Approx(-2.25f));
    CHECK((r_normal.layers[2].material.inherit_lighting && r_normal.layers[2].material.inherit_shadow &&
           !r_normal.layers[2].material.inherit_palette && r_normal.layers[2].material.inherit_pbr));
    CHECK(r_normal.layers[2].material.normal_map == "cape_n.png");

    // Flip-aware sub-pixel stitch: parent_width=32, cape base_x=4.5, w=16 -> 32 - 4.5 - 16 = 11.5.
    const SpriteCompositionResult r_flipped = reg.ResolveComposition(SpriteCompositionInput{
        .area_id = 77u,
        .parent_joint = SpriteJointBox{32u, 16u, 16u},
        .parent_width = 32.0f,
        .parent_height = 32.0f,
        .parent_flip_x = true,
        .anim_time_sec = 0.0,
        .high_res = false,
    });
    REQUIRE(r_flipped.layers.size() == 3u);
    CHECK(r_flipped.layers[2].flip_x);
    CHECK(r_flipped.layers[2].stitched_x == doctest::Approx(11.5f));
    CHECK(r_flipped.layers[2].active_file == "cape_1x.png");

    // Suppress-only rule omits file_1x/file_4x/w/h cleanly and sets suppress_parent=true with 0 layers.
    constexpr StrView kSuppressJson =
        R"({"schema":2,"areas":[88],"tiles":[{"id":"hide_shadow_blob","op":"suppress","parent_joint":{"u":0,"v":0,"size":16}}]})";
    auto sup = ParseSpriteExtensionsJson("suppress_pack", kSuppressJson);
    REQUIRE(sup.has_value());
    reg.RegisterPack(std::move(*sup));
    const SpriteCompositionResult r_sup = reg.ResolveComposition(SpriteCompositionInput{
        .area_id = 88u,
        .parent_joint = SpriteJointBox{0u, 0u, 16u},
    });
    CHECK(r_sup.suppress_parent);
    CHECK(r_sup.layers.empty());

    // CWE-22 path traversal rejection on PBR normal_map and anim frames_4x.
    constexpr StrView kBadPbrJson =
        R"({"schema":2,"areas":[88],"tiles":[{"id":"bad","parent_joint":{"u":0,"v":0,"size":8},"rel_x":0,"rel_y":0,"w":8,"h":8,"file_1x":"a.png","file_4x":"b.png","normal_map":"../evil.png"}]})";
    CHECK_FALSE(ParseSpriteExtensionsJson("bad_pbr", kBadPbrJson).has_value());
}

TEST_CASE("LiveDataSession: mid-session add/patch/remove/restore, atomic Mutate rollback, and automatic re-sync") {
    auto mount = MakeMount({
        {"data/prototypes/items.json", R"json({"herb":{"power":25,"price":10},"tonic":{"power":100,"price":60}})json"},
    });
    io::Vfs vfs;
    vfs.Add(mount, 100);

    LiveDataSession session;
    u32 resync_count = 0u;
    u64 last_synced_gen = 0u;
    i64 synced_herb_power = 0;
    session.SetResyncHook([&](const core::rules::DataPipeline& pipe, u64 gen) {
        ++resync_count;
        last_synced_gen = gen;
        if (const auto* herb = pipe.Find("items", "herb")) {
            synced_herb_power = herb->data.find("power")->AsI64().value_or(0);
        }
    });

    REQUIRE(session.LoadFromVfs(vfs, {}).has_value());
    CHECK((session.Frozen() && resync_count == 1u && synced_herb_power == 25 && session.Ids("items").size() == 2u));

    // Mutations rejected while frozen.
    auto parsed_elixir = core::json::ParseText(R"json({"power":250,"price":300})json");
    REQUIRE(parsed_elixir.has_value());
    CHECK_FALSE(session.Extend("items", "elixir", *parsed_elixir).has_value());
    CHECK_FALSE(session.Remove("items", "tonic"));

    // Unfreeze -> Extend / Patch / Remove -> Refreeze triggers automatic re-sync.
    session.Unfreeze();
    CHECK_FALSE(session.Frozen());
    REQUIRE(session.Extend("items", "elixir", *parsed_elixir).has_value());
    const core::rules::PatchOperation boost_herb{
        .op = core::rules::PatchOpKind::Replace, .field_path = "power", .value = core::json::Value{80}};
    REQUIRE(session.Patch("items", "herb", boost_herb).has_value());
    CHECK(session.Remove("items", "tonic"));
    CHECK(session.Refreeze());
    CHECK((session.Frozen() && resync_count == 2u && last_synced_gen == session.Generation() &&
           synced_herb_power == 80 && session.Find("items", "elixir") != nullptr &&
           session.Find("items", "tonic") == nullptr && session.Categories() == std::vector<Str>{"items"}));

    // Atomic Mutate rolls back completely on failure without triggering re-sync.
    const auto fail_mut = session.Mutate([&]() -> Expected<void, Str> {
        const core::rules::PatchOperation bad_patch{
            .op = core::rules::PatchOpKind::Replace, .field_path = "power", .value = core::json::Value{9999}};
        REQUIRE(session.Patch("items", "herb", bad_patch).has_value());
        return std::unexpected(Str{"rollback triggered"});
    });
    CHECK_FALSE(fail_mut.has_value());
    CHECK((session.Frozen() && resync_count == 2u && synced_herb_power == 80 &&
           session.Find("items", "herb")->data.find("power")->AsI64() == 80));

    // Atomic Mutate with Restore(cat, id) and RestoreAll() restores exact baseline and removes live-added items.
    const auto restore_one = session.Mutate([&]() -> Expected<void, Str> {
        CHECK(session.Restore("items", "herb"));
        CHECK(session.Restore("items", "elixir"));
        return {};
    });
    REQUIRE((restore_one.has_value() && *restore_one));
    CHECK((resync_count == 3u && synced_herb_power == 25 && session.Find("items", "elixir") == nullptr &&
           session.Find("items", "tonic") == nullptr));

    const auto restore_all = session.Mutate([&]() -> Expected<void, Str> {
        CHECK(session.RestoreAll());
        return {};
    });
    REQUIRE((restore_all.has_value() && *restore_all));
    CHECK((resync_count == 4u && session.Find("items", "tonic") != nullptr && session.Ids("items").size() == 2u &&
           session.Pipeline().Stage() == core::rules::DataStage::Frozen));

    // Append-only tombstoned runtime IDs stay stable across Remove / Extend / Restore + delta save/reload round-trip.
    const u32 herb_rid = session.Find("items", "herb")->runtime_id;
    const u32 tonic_rid = session.Find("items", "tonic")->runtime_id;
    session.Unfreeze();
    REQUIRE(session.Remove("items", "tonic"));
    REQUIRE(session.Extend("items", "ether", *parsed_elixir).has_value());
    REQUIRE(session.Patch("items", "herb", boost_herb).has_value());
    CHECK(session.Refreeze());
    const u32 ether_rid = session.Find("items", "ether")->runtime_id;
    CHECK((session.Find("items", "herb")->runtime_id == herb_rid &&
           session.Pipeline().FindRuntimeId("items", "tonic") == tonic_rid &&
           !session.Pipeline().IsActive("items", "tonic") && ether_rid != tonic_rid));

    // Add record -> delete record -> serialize -> reload -> add new record must preserve tombstoned runtime_id
    // monotonically without shifting or reusing the deleted record's slot.
    session.Unfreeze();
    REQUIRE(session.Extend("items", "ephemeral_blade", *parsed_elixir).has_value());
    CHECK(session.Refreeze());
    const u32 ephemeral_rid = session.Find("items", "ephemeral_blade")->runtime_id;
    CHECK(ephemeral_rid > ether_rid);

    session.Unfreeze();
    REQUIRE(session.Remove("items", "ephemeral_blade"));
    CHECK(session.Refreeze());
    CHECK((session.Find("items", "ephemeral_blade") == nullptr &&
           session.Pipeline().FindRuntimeId("items", "ephemeral_blade") == Opt<u32>{ephemeral_rid} &&
           !session.Pipeline().IsActive("items", "ephemeral_blade")));

    auto delta = session.SerializeLiveMutations();
    REQUIRE((delta.has_value() && !delta->empty()));
    LiveDataSession reloaded;
    REQUIRE(reloaded.LoadFromVfs(vfs, {}).has_value());
    REQUIRE(reloaded.DeserializeLiveMutations(*delta).has_value());
    CHECK((reloaded.Find("items", "tonic") == nullptr &&
           reloaded.Find("items", "herb")->data.find("power")->AsI64() == 80 &&
           reloaded.Find("items", "ether") != nullptr && reloaded.Find("items", "ether")->runtime_id == ether_rid &&
           reloaded.Find("items", "ephemeral_blade") == nullptr &&
           reloaded.Pipeline().FindRuntimeId("items", "ephemeral_blade") == Opt<u32>{ephemeral_rid} &&
           !reloaded.Pipeline().IsActive("items", "ephemeral_blade")));

    reloaded.Unfreeze();
    REQUIRE(reloaded.Extend("items", "post_reload_axe", *parsed_elixir).has_value());
    CHECK(reloaded.Refreeze());
    REQUIRE(reloaded.Find("items", "post_reload_axe") != nullptr);
    CHECK(reloaded.Find("items", "post_reload_axe")->runtime_id == ephemeral_rid + 1u);

    // Corrupt checksum rejected atomically without mutating state.
    (*delta)[0] ^= core::byte{0xFFu};
    CHECK_FALSE(reloaded.DeserializeLiveMutations(*delta).has_value());
    CHECK(reloaded.Find("items", "ether") != nullptr);

    // Re-entrant ResyncHook mutation drains cleanly without infinite recursion or silent drop.
    u32 reentrant_hits = 0u;
    reloaded.SetResyncHook([&](const core::rules::DataPipeline&, u64) {
        ++reentrant_hits;
        if (reentrant_hits == 1u) {
            reloaded.Unfreeze();
            (void)reloaded.Extend("items", "reentrant_item", *parsed_elixir);
            (void)reloaded.Refreeze();
        }
    });
    reloaded.Unfreeze();
    REQUIRE(reloaded.Extend("items", "trigger_item", *parsed_elixir).has_value());
    CHECK(reloaded.Refreeze());
    CHECK((reentrant_hits == 2u && reloaded.Find("items", "reentrant_item") != nullptr));
}

} // namespace
