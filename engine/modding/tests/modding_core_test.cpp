#include <engine/core/jobs/jobs.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/modding/data_loader.hpp>
#include <engine/modding/provider_mount.hpp>

#include <cstring>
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

} // namespace
