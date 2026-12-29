#include <engine/core/jobs/jobs.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/modding/data_loader.hpp>
#include <engine/modding/modding.hpp>
#include <engine/modding/provider_mount.hpp>

#include <cstring>
#include <doctest/doctest.h>
#include <memory>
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
    const Str cook_json = Str{R"({"format_version": 1, "entries": {"assets/icon.bin": ")"} + icon_sha + R"("}})";
    auto mount = MakeMount({
        {"scripts/data.luau", "data:extend({{type='item', id='potion', power=25}})"},
        {"assets/icon.bin", "PNGDATA"},
        {"cook_manifest.json", cook_json},
    });

    auto digest = PackPlanner::ComputeContentDigest(*mount);
    REQUIRE(digest.has_value());
    CHECK(PackPlanner::VerifyContentDigest(*mount, *digest).has_value());
    CHECK(PackPlanner::VerifyCookManifest(*mount, cook_json).has_value());

    auto tampered = MakeMount({
        {"scripts/data.luau", "data:extend({{type='item', id='potion', power=25}})"},
        {"assets/icon.bin", "TAMPERED"},
        {"cook_manifest.json", cook_json},
    });
    CHECK_FALSE(PackPlanner::VerifyContentDigest(*tampered, *digest).has_value());
    CHECK_FALSE(PackPlanner::VerifyCookManifest(*tampered, cook_json).has_value());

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

struct MockProviderCtx {
    u32 read_calls = 0u;
    u32 stat_calls = 0u;
    u32 list_calls = 0u;
    u32 free_list_calls = 0u;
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
bool MockExists(void*, const char* path, usize len) {
    return StrView{path, len} == "ui/hud.rml";
}
bool MockReadVirtual(void* ctx, const char* path, usize len, u8** out_bytes, usize* out_len) {
    auto* m = static_cast<MockProviderCtx*>(ctx);
    ++m->read_calls;
    if (StrView{path, len} != "ui/hud.rml") return false;
    constexpr StrView kBody = "<rml/>";
    auto* buf = new u8[kBody.size()];
    std::memcpy(buf, kBody.data(), kBody.size());
    *out_bytes = buf;
    *out_len = kBody.size();
    return true;
}
void MockFreeBytes(void*, u8* bytes) { // NOLINT(readability-non-const-parameter) -- C11 ABI callback signature
    delete[] bytes;
}
bool MockDecodeAsset(void*, const char* fmt, const u8* raw, usize raw_len, SdkDecodedAsset* out) {
    if (!fmt || !raw || raw_len == 0u || !out) return false;
    out->format_id = fmt;
    out->width = 2u;
    out->height = 1u;
    out->channels = 4u;
    out->payload = new u8[raw_len];
    std::memcpy(out->payload, raw, raw_len);
    out->payload_size = raw_len;
    return true;
}
void MockFreeDecoded(void*, SdkDecodedAsset* asset) {
    if (asset != nullptr) {
        delete[] asset->payload;
        asset->payload = nullptr;
    }
}
bool MockStatVirtual(void* ctx, const char* path, usize len, u64* out_size) {
    auto* m = static_cast<MockProviderCtx*>(ctx);
    ++m->stat_calls;
    if (StrView{path, len} != "ui/hud.rml") return false;
    *out_size = 6u;
    return true;
}
bool MockListVirtual(void* ctx, const char*, usize, char*** out_paths, usize* out_count) {
    auto* m = static_cast<MockProviderCtx*>(ctx);
    ++m->list_calls;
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
    auto* m = static_cast<MockProviderCtx*>(ctx);
    ++m->free_list_calls;
    for (usize i = 0u; i < count; ++i) delete[] paths[i];
    delete[] paths;
}

TEST_CASE("MountProvider ABI v1: short-table prefix compatibility and optional stat/list capabilities") {
    // 1. Frozen v1 base-prefix-only table (stops right after free_bytes; shorter than full struct).
    struct BasePrefixApi {
        u32 abi_version;
        u32 struct_size;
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

    BasePrefixApi too_short{
        MOUNT_PROVIDER_ABI_VERSION,
        static_cast<u32>(sizeof(BasePrefixApi) - 1u),
        "mock.short",
        &MockProbe,
        &MockMount,
        &MockUnmount,
        &MockExists,
        &MockReadVirtual,
        &MockFreeBytes,
    };
    CHECK_FALSE(
        MountFromProviderApi(reinterpret_cast<const SdkMountProviderApi*>(&too_short), "mock://disc").has_value());

    BasePrefixApi base_only = too_short;
    base_only.struct_size = static_cast<u32>(sizeof(BasePrefixApi));
    const auto* base_api = reinterpret_cast<const SdkMountProviderApi*>(&base_only);
    auto base_mount = MountFromProviderApi(base_api, "mock://disc");
    REQUIRE(base_mount.has_value());
    const auto base_stat = (*base_mount)->Stat("ui/hud.rml");
    REQUIRE(base_stat.has_value());
    CHECK(base_stat->size == 6u);
    const auto base_list = (*base_mount)->List("ui");
    REQUIRE(base_list.has_value());
    CHECK(base_list->empty());
    const std::array<byte, 4> sample{byte{1}, byte{2}, byte{3}, byte{4}};
    CHECK_FALSE(DecodeWithProviderApi(base_api, "rgba", sample).has_value());

    // 2. Pre-capability table (stops right after free_decoded_asset; no capabilities field).
    struct PreCapApi {
        BasePrefixApi base;
        bool (*decode_asset)(void*, const char*, const u8*, usize, SdkDecodedAsset*);
        void (*free_decoded_asset)(void*, SdkDecodedAsset*);
    };
    static_assert(sizeof(PreCapApi) ==
                  offsetof(SdkMountProviderApi, free_decoded_asset) + sizeof(SdkMountProviderApi::free_decoded_asset));
    PreCapApi pre_cap{base_only, &MockDecodeAsset, &MockFreeDecoded};
    pre_cap.base.struct_size = static_cast<u32>(sizeof(PreCapApi));
    const auto* pre_cap_api = reinterpret_cast<const SdkMountProviderApi*>(&pre_cap);
    auto pre_cap_mount = MountFromProviderApi(pre_cap_api, "mock://disc");
    REQUIRE(pre_cap_mount.has_value());
    CHECK((*pre_cap_mount)->Stat("ui/hud.rml")->size == 6u);
    CHECK((*pre_cap_mount)->List("ui")->empty());
    auto decoded = DecodeWithProviderApi(pre_cap_api, "rgba", sample);
    REQUIRE(decoded.has_value());
    CHECK(decoded->payload.size() == 4u);

    // 3. Capabilities-only prefix: bits set, but struct_size does NOT cover stat_virtual/list_virtual -> safe fallback.
    struct CapOnlyApi {
        PreCapApi pre;
        u64 capabilities;
    };
    CapOnlyApi cap_only{pre_cap, MOUNT_PROVIDER_CAP_STAT | MOUNT_PROVIDER_CAP_LIST};
    cap_only.pre.base.struct_size = static_cast<u32>(sizeof(CapOnlyApi));
    auto cap_only_mount = MountFromProviderApi(reinterpret_cast<const SdkMountProviderApi*>(&cap_only), "mock://disc");
    REQUIRE(cap_only_mount.has_value());
    CHECK((*cap_only_mount)->Stat("ui/hud.rml")->size == 6u);
    CHECK((*cap_only_mount)->List("ui")->empty());

    // 4. Full v1 extended table with stat_virtual + list_virtual + free_list.
    static MockProviderCtx* g_last_ctx = nullptr;
    SdkMountProviderApi ext{};
    ext.abi_version = MOUNT_PROVIDER_ABI_VERSION;
    ext.struct_size = static_cast<u32>(sizeof(SdkMountProviderApi));
    ext.provider_id = "mock.ext";
    ext.probe = &MockProbe;
    ext.mount = [](const char*, const void*) -> void* {
        g_last_ctx = new MockProviderCtx{};
        return g_last_ctx;
    };
    ext.unmount = [](void* ctx) {
        if (ctx == g_last_ctx) g_last_ctx = nullptr;
        delete static_cast<MockProviderCtx*>(ctx);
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
        auto ext_mount = MountFromProviderApi(&ext, "mock://disc");
        REQUIRE(ext_mount.has_value());
        REQUIRE(g_last_ctx != nullptr);
        const auto st = (*ext_mount)->Stat("ui/hud.rml");
        REQUIRE(st.has_value());
        CHECK(st->size == 6u);
        CHECK(g_last_ctx->stat_calls == 1u);
        CHECK(g_last_ctx->read_calls == 0u);

        const auto listed = (*ext_mount)->List("ui");
        REQUIRE(listed.has_value());
        CHECK(g_last_ctx->list_calls == 1u);
        CHECK(g_last_ctx->free_list_calls == 1u);
        REQUIRE(listed->size() == 2u);
        CHECK((*listed)[0] == io::DirEntry{"hud.rml", false});
        CHECK((*listed)[1] == io::DirEntry{"styles", true});
    }

    // Without capability bits set, extended pointers are ignored and fallback path is used.
    ext.capabilities = 0u;
    {
        auto fallback_mount = MountFromProviderApi(&ext, "mock://disc");
        REQUIRE(fallback_mount.has_value());
        REQUIRE(g_last_ctx != nullptr);
        CHECK((*fallback_mount)->Stat("ui/hud.rml")->size == 6u);
        CHECK(g_last_ctx->stat_calls == 0u);
        CHECK(g_last_ctx->read_calls == 1u);
        CHECK((*fallback_mount)->List("ui")->empty());
        CHECK(g_last_ctx->list_calls == 0u);
    }
}

class CorruptAssetMount final : public io::Mount {
public:
    std::expected<io::EntryInfo, io::VfsError> Stat(StrView path) const override {
        if (path == "data/broken.bin") return std::unexpected(io::VfsError::Corrupt);
        return std::unexpected(io::VfsError::NotFound);
    }
    std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(StrView) const override {
        return std::unexpected(io::VfsError::Corrupt);
    }
    std::expected<std::vector<io::DirEntry>, io::VfsError> List(StrView) const override {
        return std::vector<io::DirEntry>{};
    }
};

TEST_CASE("Unified MountStack: monotonic priorities, desktop/headless parity, and invalid-pack rejection/rollback") {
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

    // Stage providers + packs + mods + explicit loose dirs in ONE unified pass (never restarting priority at 10).
    const std::vector<MountStageInput> inputs{
        {MountLayerKind::Provider, "provider:disc", provider},
        {MountLayerKind::DeclaredPack, "packs/base", base_pack},
        {MountLayerKind::DeclaredPack, "mods/override", mod_pack},
        {MountLayerKind::LooseDirectory, "loose/dev", loose_dir},
    };
    const auto staged = PackPlanner::StageMountStack(inputs, {1, 0, 0}, true);
    REQUIRE(staged.has_value());
    REQUIRE(staged->entries.size() == 4u);
    CHECK(staged->entries[0].id == "provider:disc");
    CHECK(staged->entries[1].id == "core.base");
    CHECK(staged->entries[2].id == "mod.override");
    CHECK(staged->entries[3].id == "loose/dev");
    for (usize i = 1u; i < staged->entries.size(); ++i) {
        CHECK(staged->entries[i].priority > staged->entries[i - 1u].priority);
    }

    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    std::vector<io::Vfs::mount_id> active_ids;
    const auto mounted = PackPlanner::PublishMountStack(vfs, *staged, &active_ids);
    REQUIRE(mounted.size() == 4u);
    CHECK(vfs.ResolveProvenance("assets/tex.bin") == Opt<Str>{"loose/dev"});
    CHECK(vfs.ResolveProvenance("assets/base_only.bin") == Opt<Str>{"core.base"});
    CHECK(vfs.ResolveProvenance("assets/only_prov.bin") == Opt<Str>{"provider:disc"});

    // ConflictDiagnostic blame reports winner and all overridden packs in priority order.
    REQUIRE_FALSE(staged->conflicts.empty());
    const auto it =
        std::ranges::find_if(staged->conflicts, [](const ConflictDiagnostic& d) { return d.key == "assets/tex.bin"; });
    REQUIRE(it != staged->conflicts.end());
    CHECK(it->winning_pack_id == "loose/dev");
    REQUIRE(it->overridden.size() == 3u);
    CHECK(it->overridden[0].pack_id == "mod.override");
    CHECK(it->overridden[1].pack_id == "core.base");
    CHECK(it->overridden[2].pack_id == "provider:disc");

    // Invalid declared packs (missing manifest or corrupt TOML) MUST be rejected, never degraded to raw mounts.
    auto missing_manifest = MakeMount({{"assets/tex.bin", "RAW_NO_MANIFEST"}});
    const std::vector<MountStageInput> bad_missing{
        {MountLayerKind::DeclaredPack, "mods/no_manifest", missing_manifest},
    };
    const auto miss_res = PackPlanner::StageMountStack(bad_missing, {1, 0, 0}, true);
    REQUIRE_FALSE(miss_res.has_value());
    CHECK(miss_res.error().kind == PackProblemKind::InvalidManifest);

    auto broken_toml = MakeMount({{"pack.toml", "[pack\nid = broken"}, {"assets/tex.bin", "BAD"}});
    const std::vector<MountStageInput> bad_toml{
        {MountLayerKind::DeclaredPack, "mods/broken_toml", broken_toml},
    };
    const auto broken_res = PackPlanner::StageMountStack(bad_toml, {1, 0, 0}, true);
    REQUIRE_FALSE(broken_res.has_value());
    CHECK(broken_res.error().kind == PackProblemKind::InvalidManifest);

    // Failed staging leaves the live AsyncVFS completely untouched (atomic rollback guarantee).
    CHECK(vfs.ResolveProvenance("assets/tex.bin") == Opt<Str>{"loose/dev"});
    CHECK(active_ids.size() == 4u);
}

TEST_CASE("SemanticVfs: LookupStatus {Found, Missing, Masked, Invalid, Unsupported}, Blame, and TotalConversion") {
    auto base = MakeMount({
        {"assets/ok.png", "PNG_OK"},
        {"assets/masked.png", "BASE_MASKED"},
        {"assets/unsupported.xyz", "UNSUPPORTED_BYTES"},
        {"data/broken.bin", "BASE_VALID_FALLBACK"},
    });
    auto mod = MakeMount({
        {"pack.toml", "[pack]\nid = \"mod.layer\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"mod\"\n"
                      "masks = [\"assets/masked.png\"]\n"},
        {"assets/ok.png", "PNG_MOD"},
        {"assets/unsupported.xyz", "MOD_UNSUPPORTED"},
    });
    auto corrupt = std::make_shared<const CorruptAssetMount>();

    modding::SemanticVfs svfs;
    core::StringSet masks;
    masks.emplace("assets/masked.png");
    svfs.Publish({
        SemanticLayer{"core.base", 10, base, {}, false, true},
        SemanticLayer{"mod.layer", 20, mod, masks, false, false},
        SemanticLayer{"mod.corrupt", 30, corrupt, {}, false, false},
    });

    u32 fallback_calls = 0u;
    const HostFallbackFn host_fallback = [&](StrView path) -> Opt<std::vector<byte>> {
        ++fallback_calls;
        if (path == "assets/host_only.bin") {
            const StrView payload = "HOST_BYTES";
            const auto raw = std::as_bytes(std::span{payload});
            return std::vector<byte>(raw.begin(), raw.end());
        }
        return std::nullopt;
    };

    const AssetValidatorFn validator = [](StrView path, ByteSpan) -> AssetValidationVerdict {
        if (path.ends_with(".xyz")) {
            return AssetValidationVerdict{LookupStatus::Unsupported, "unsupported asset extension .xyz"};
        }
        return AssetValidationVerdict{LookupStatus::Found, {}};
    };

    // 1. Found: winning layer resolves cleanly.
    const auto found = svfs.Resolve("assets/ok.png", validator);
    CHECK(found.status == LookupStatus::Found);
    CHECK(found.owner_pack_id == "mod.layer");

    // 2. Missing: ONLY status that falls through automatically to host fallback.
    const auto missing = svfs.Resolve("assets/absent.bin");
    CHECK(missing.status == LookupStatus::Missing);
    CHECK(missing.ShouldFallThrough());
    CHECK(svfs.NegativeCacheSize() == 1u);

    const auto fell_through = svfs.ResolveWithFallback("assets/host_only.bin", host_fallback);
    CHECK(fell_through.status == LookupStatus::Found);
    CHECK(fell_through.owner_pack_id == "<host_content>");
    CHECK(fallback_calls == 1u);

    // 3. Masked: stops resolution immediately; does NOT fall through to base or host fallback.
    const auto masked = svfs.ResolveWithFallback("assets/masked.png", host_fallback);
    CHECK(masked.status == LookupStatus::Masked);
    CHECK(masked.owner_pack_id == "mod.layer");
    CHECK(fallback_calls == 1u);

    // 4. Invalid: corrupt upper mount stops immediately; does NOT silently fall through to base!
    const auto invalid = svfs.ResolveWithFallback("data/broken.bin", host_fallback);
    CHECK(invalid.status == LookupStatus::Invalid);
    CHECK(invalid.owner_pack_id == "mod.corrupt");
    CHECK_FALSE(invalid.diagnostic.empty());
    CHECK(fallback_calls == 1u);

    // 5. Unsupported: explicit diagnostic; does NOT fall through to base or host fallback!
    const auto unsupported = svfs.ResolveWithFallback("assets/unsupported.xyz", host_fallback, validator);
    CHECK(unsupported.status == LookupStatus::Unsupported);
    CHECK(unsupported.owner_pack_id == "mod.layer");
    CHECK(unsupported.diagnostic.contains(".xyz"));
    CHECK(fallback_calls == 1u);

    // 6. Blame reports masked override and normal override.
    const auto blame_masked = svfs.Blame("assets/masked.png");
    REQUIRE(blame_masked.has_value());
    CHECK(blame_masked->winning_pack_id == "mod.layer");
    CHECK(blame_masked->winning_status == LookupStatus::Masked);
    REQUIRE(blame_masked->overridden.size() == 1u);
    CHECK(blame_masked->overridden[0].pack_id == "core.base");

    // 7. Negative-cache invalidation clears cached misses/masks.
    const usize before_inv = svfs.NegativeCacheSize();
    CHECK(before_inv == 3u);
    const std::array<StrView, 1> inv_paths{"assets/absent.bin"};
    svfs.InvalidatePaths(inv_paths);
    CHECK(svfs.NegativeCacheSize() == before_inv - 1u);
    svfs.InvalidateAll();
    CHECK(svfs.NegativeCacheSize() == 0u);

    // 8. Exclusive Layer 0 TotalConversion isolation strips base/providers, resets subsystems, and blocks fallback.
    auto tc_pack = MakeMount({
        {"pack.toml",
         "[pack]\nid = \"tc.world\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"total_conversion\"\n"},
        {"assets/tc_only.bin", "TC_DATA"},
    });
    auto base_pack = MakeMount({
        {"pack.toml", "[pack]\nid = \"core.base\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"base\"\n"},
        {"assets/base_only.bin", "BASE_DATA"},
    });
    auto prov_mount = MakeMount({{"assets/prov_only.bin", "PROV_DATA"}});

    const std::vector<MountStageInput> tc_inputs{
        {MountLayerKind::Provider, "provider:base", prov_mount},
        {MountLayerKind::DeclaredPack, "packs/base", base_pack},
        {MountLayerKind::DeclaredPack, "packs/tc", tc_pack},
    };
    const auto tc_staged = PackPlanner::StageMountStack(tc_inputs, {1, 0, 0}, true);
    REQUIRE(tc_staged.has_value());
    CHECK(tc_staged->total_conversion.active);
    CHECK(tc_staged->total_conversion.total_conversion_id == "tc.world");
    CHECK(tc_staged->total_conversion.block_host_content_fallback);
    REQUIRE(tc_staged->entries.size() == 1u);
    CHECK(tc_staged->entries[0].id == "tc.world");

    u32 reset_count = 0u;
    ApplyTotalConversionReset(tc_staged->total_conversion, TotalConversionResetHooks{
                                                               .reset_catalogs = [&] { ++reset_count; },
                                                               .reset_scripts = [&] { ++reset_count; },
                                                               .reset_overlays = [&] { ++reset_count; },
                                                               .reset_caches = [&] { ++reset_count; },
                                                               .reset_locales = [&] { ++reset_count; },
                                                           });
    CHECK(reset_count == 5u);

    modding::SemanticVfs tc_vfs;
    (void)PackPlanner::PublishSemanticVfs(tc_vfs, *tc_staged);
    CHECK(tc_vfs.IsTotalConversionActive());
    CHECK(tc_vfs.Resolve("assets/tc_only.bin").status == LookupStatus::Found);
    CHECK(tc_vfs.Resolve("assets/base_only.bin").status == LookupStatus::Missing);
    CHECK(tc_vfs.Resolve("assets/prov_only.bin").status == LookupStatus::Missing);

    const u32 fallback_before = fallback_calls;
    const auto blocked = tc_vfs.ResolveWithFallback("assets/host_only.bin", host_fallback);
    CHECK(blocked.status == LookupStatus::Masked);
    CHECK(fallback_calls == fallback_before);

    // 9. Mount-first extensionless semantic lookup: high-priority WAV beats lower-priority Opus,
    // masks stop lower mounts, negative cache invalidates cleanly, and AV1 capability fallback returns Unsupported.
    auto audio_base = MakeMount({
        {"assets/audio/startup.opus", "BASE_OPUS"},
        {"assets/audio/masked_bgm.opus", "BASE_MASKED_OPUS"},
        {"assets/movies/intro.webm", "BASE_WEBM"},
    });
    auto audio_mod = MakeMount({
        {"assets/audio/startup.wav", "MOD_WAV"},
    });
    modding::SemanticVfs sem_vfs;
    core::StringSet sem_masks;
    sem_masks.emplace("assets/audio/masked_bgm.opus");
    sem_vfs.Publish({
        SemanticLayer{"core.base", 10, audio_base, {}, false, true},
        SemanticLayer{"mod.audio", 20, audio_mod, sem_masks, false, false},
    });

    const auto sem_audio = sem_vfs.ResolveSemantic(SemanticNamespace::Audio, "startup");
    CHECK(sem_audio.status == LookupStatus::Found);
    CHECK(sem_audio.owner_pack_id == "mod.audio");
    CHECK(sem_audio.canonical_path == "assets/audio/startup.wav");

    const auto sem_masked = sem_vfs.ResolveSemanticWithFallback(SemanticNamespace::Audio, "masked_bgm", host_fallback);
    CHECK(sem_masked.status == LookupStatus::Masked);
    CHECK(sem_masked.owner_pack_id == "mod.audio");

    const auto sem_missing = sem_vfs.ResolveSemantic(SemanticNamespace::Audio, "nonexistent");
    CHECK(sem_missing.status == LookupStatus::Missing);
    CHECK(sem_vfs.NegativeCacheSize() > 0u);
    const std::array<StrView, 1> inv_wav{"assets/audio/nonexistent.wav"};
    sem_vfs.InvalidatePaths(inv_wav);

    const auto av1_off = sem_vfs.ResolveSemanticWithFallback(SemanticNamespace::Movies, "intro", host_fallback,
                                                             MovieResolveOptions{.av1_capable = false});
    CHECK(av1_off.status == LookupStatus::Unsupported);
    const auto av1_on =
        sem_vfs.ResolveSemantic(SemanticNamespace::Movies, "intro", MovieResolveOptions{.av1_capable = true});
    CHECK(av1_on.status == LookupStatus::Found);
    CHECK(av1_on.canonical_path == "assets/movies/intro.webm");
}

TEST_CASE(
    "MessageTable: key-level deep merge, key deletion, UTF-8 validation, and MessageLease survival across reload") {
    MessageTable table;
    const std::array<MessageLayerInput, 2> v1_layers{{
        {"base.locale", 10,
         "[dialogue]\ngreeting = \"Hello, {hero}!\"\nold_line = \"Obsolete\"\n[dialogue.choice]\nyes = \"Yes\"\nno = "
         "\"No\"\n"},
        {"mod.locale", 20,
         "[dialogue]\ngreeting = \"こんにちは, {hero}!\"\n_delete = [\"old_line\"]\n[dialogue.choice]\nyes = "
         "\"はい\"\n"},
    }};

    const auto g1 = table.ReloadFromTomlLayers(v1_layers, "ja");
    REQUIRE(g1.has_value());
    CHECK(*g1 == 1u);

    // Acquire scoped leases before a hot-reload swaps snapshots.
    const MessageLease leased_greeting = table.Lookup("dialogue.greeting");
    const MessageLease leased_choice_yes = table.Lookup("dialogue.choice.yes");
    const MessageLease leased_choice_no = table.Lookup("dialogue.choice.no");
    REQUIRE(leased_greeting.Valid());
    REQUIRE(leased_choice_yes.Valid());
    REQUIRE(leased_choice_no.Valid());
    CHECK(leased_greeting.text == "こんにちは, {hero}!");
    CHECK(leased_choice_yes.text == "はい");
    CHECK(leased_choice_no.text == "No");                   // sibling key preserved by deep-merge
    CHECK_FALSE(table.Lookup("dialogue.old_line").Valid()); // deleted key removed

    // ConflictDiagnostic blame records overridden & deleted keys.
    const auto snap1 = table.Snapshot();
    REQUIRE(snap1 != nullptr);
    CHECK_FALSE(snap1->conflicts.empty());

    // Invalid reload (corrupt TOML or invalid UTF-8) preserves prior snapshot untouched.
    const std::array<StrView, 1> bad_toml{"[dialogue\ngreeting = \"unterminated"};
    CHECK_FALSE(table.ReloadFromTomlTexts(bad_toml, "ja").has_value());
    const std::array<StrView, 1> bad_utf8{"[dialogue]\ngreeting = \"\xFF\xFE\"\n"};
    CHECK_FALSE(table.ReloadFromTomlTexts(bad_utf8, "ja").has_value());
    CHECK(table.Generation() == 1u);

    // Hot-reload swaps to generation 2, updating greeting and deleting choice.yes.
    const std::array<MessageLayerInput, 1> v2_layers{{
        {"mod.v2", 30, "[dialogue]\ngreeting = \"Reloaded!\"\n[dialogue.choice]\nyes = false\nno = \"Stay\"\n"},
    }};
    const auto g2 = table.ReloadFromTomlLayers(v2_layers, "en");
    REQUIRE(g2.has_value());
    CHECK(*g2 == 2u);

    // Previously acquired MessageLease objects remain 100% alive and readable after reload!
    CHECK(leased_greeting.Generation() == 1u);
    CHECK(leased_greeting.text == "こんにちは, {hero}!");
    CHECK(leased_choice_yes.text == "はい");

    // New lookups see the new immutable snapshot.
    const MessageLease new_greeting = table.Lookup("dialogue.greeting");
    REQUIRE(new_greeting.Valid());
    CHECK(new_greeting.Generation() == 2u);
    CHECK(new_greeting.text == "Reloaded!");
    CHECK_FALSE(table.Lookup("dialogue.choice.yes").Valid());
    CHECK(table.Lookup("dialogue.choice.no").text == "Stay");
}

} // namespace
