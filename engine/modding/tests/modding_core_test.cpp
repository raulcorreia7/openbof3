#include <engine/core/jobs/jobs.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/text.hpp>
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
#include <utility>
#include <vector>

namespace {

using namespace core;
using namespace modding;

std::shared_ptr<const io::Mount> MakeMount(std::initializer_list<std::pair<StrView, StrView>> files) {
    std::vector<io::NamedBytes> entries;
    for (const auto& [path, content] : files) {
        const auto raw = std::as_bytes(std::span{content});
        entries.push_back(io::NamedBytes{Str(path), std::vector<byte>(raw.begin(), raw.end())});
    }
    auto m = io::MakeMemoryMount(std::move(entries));
    REQUIRE(m.has_value());
    return std::move(*m);
}

sdk::PackManifest MakeSdkPack(StrView id, StrView kind = "mod", StrView sdk_ver = "1.0.0", StrView extra = {}) {
    Str t = "[pack]\nid = \"" + Str{id} + "\"\nversion = \"1.0.0\"\nsdk_api_version = \"" + Str{sdk_ver} +
            "\"\nkind = \"" + Str{kind} + "\"\n" + Str{extra};
    auto res = sdk::ParsePackManifest(t);
    REQUIRE_MESSAGE(res.has_value(), (res ? "" : res.error().message.c_str()));
    return std::move(*res);
}

TEST_CASE("PackPlanner & DataLoader: semver ranges, conflicts, SHA-256, and 3-stage pipeline") {
    for (const auto& [expr, ok, bad] : std::array<std::tuple<StrView, SemVer, SemVer>, 4>{{
             {"=1.2.3", {1, 2, 3}, {1, 2, 4}},
             {"^1.2.0", {1, 9, 5}, {2, 0, 0}},
             {"~1.2.3", {1, 2, 99}, {1, 3, 0}},
             {">=1.0.0 <2.0.0", {1, 5, 0}, {2, 0, 0}},
         }}) {
        const auto r = ParseSemVerRange(expr);
        REQUIRE(r.has_value());
        CHECK((r->Satisfies(ok) && !r->Satisfies(bad)));
    }

    const auto base_m = PackPlanner::ParseManifestToml(
        "[pack]\nid = \"core.base\"\nversion = \"1.2.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"base\"\n");
    const auto dlc_m = PackPlanner::ParseManifestToml(
        "[pack]\nid = \"core.dlc\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"dlc\"\n"
        "dependencies = [\"core.base ^1.0.0\", \"! forbidden.pack\"]\n");
    REQUIRE((base_m && dlc_m));
    const auto plan = PackPlanner::Resolve(std::vector{*dlc_m, *base_m}, {1, 0, 0});
    REQUIRE((plan && plan->order.size() == 2u && plan->order[0].id == "core.base"));
    PackManifest bad_p{};
    bad_p.id = "forbidden.pack";
    bad_p.version = {1, 0, 0};
    CHECK(PackPlanner::Resolve(std::vector{*base_m, *dlc_m, bad_p}, {1, 0, 0}).error().kind ==
          PackProblemKind::Conflict);

    // SHA-256 content digest & cook_manifest tamper rejection.
    const Str cook_json =
        Str{R"({"format_version":1,"entries":{"assets/icon.bin":")"} + core::Sha256Hex("PNGDATA") + R"("}})";
    auto mount = MakeMount({{"assets/icon.bin", "PNGDATA"}, {"cook_manifest.json", cook_json}});
    auto digest = PackPlanner::ComputeContentDigest(*mount);
    REQUIRE((digest && PackPlanner::VerifyContentDigest(*mount, *digest).has_value() &&
             PackPlanner::VerifyCookManifest(*mount, cook_json).has_value()));
    auto tampered = MakeMount({{"assets/icon.bin", "TAMPERED"}, {"cook_manifest.json", cook_json}});
    CHECK_FALSE((PackPlanner::VerifyContentDigest(*tampered, *digest).has_value() ||
                 PackPlanner::VerifyCookManifest(*tampered, cook_json).has_value()));

    // DataLoader 3-stage Register -> Patch -> FinalFixes -> Freeze.
    auto dm = MakeMount({
        {"data/prototypes/items.json", R"json({"herb":{"power":25,"tags":["healing"]},"tonic":{"power":100}})json"},
        {"data/patches/01.json",
         R"json([{"category":"items","id":"herb","op":"replace","path":"power","value":40},
                 {"category":"items","id":"tonic","op":"replace","path":"power","value":999,"when_mod_loaded":"missing"}])json"},
        {"data/final-fixes/99.json",
         R"json({"category":"items","id":"herb","op":"add","path":"rarity","value":"common","when_mod_loaded":"mod.addon"})json"},
    });
    io::Vfs vfs;
    vfs.Add(dm, 100);
    core::rules::DataPipeline pipe;
    const auto sum = LoadDataPipelineFromVfs(vfs, core::StringSet{"mod.addon"}, pipe);
    REQUIRE((sum && pipe.Stage() == core::rules::DataStage::Frozen));
    CHECK((pipe.Find("items", "herb")->data.find("power")->AsI64() == 40 &&
           pipe.Find("items", "herb")->data.find("rarity")->AsString() == "common" &&
           pipe.Find("items", "tonic")->data.find("power")->AsI64() == 100));
}

struct MockProviderCtx {
    u32 reads = 0u, stats = 0u, lists = 0u, frees = 0u;
};
bool MockProbe(const char* src) {
    return src && StrView{src} == "mock://disc";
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
    ++static_cast<MockProviderCtx*>(ctx)->reads;
    if (StrView{p, n} != "ui/hud.rml") return false;
    constexpr StrView kBody = "<rml/>";
    *out = new u8[kBody.size()];
    std::memcpy(*out, kBody.data(), kBody.size());
    *out_len = kBody.size();
    return true;
}
void MockFreeBytes(void*, u8* bytes) { // NOLINT(readability-non-const-parameter)
    delete[] bytes;
}
bool MockStatVirtual(void* ctx, const char* p, usize n, u64* out_size) {
    ++static_cast<MockProviderCtx*>(ctx)->stats;
    if (StrView{p, n} != "ui/hud.rml") return false;
    *out_size = 6u;
    return true;
}
bool MockListVirtual(void* ctx, const char*, usize, char*** out_paths, usize* out_count) {
    ++static_cast<MockProviderCtx*>(ctx)->lists;
    static const char* entries[2] = {"ui/hud.rml", "ui/styles/main.rcss"};
    auto** arr = new char*[2];
    for (usize i = 0u; i < 2u; ++i) {
        const usize n = std::strlen(entries[i]);
        arr[i] = new char[n + 1u];
        std::memcpy(arr[i], entries[i], n + 1u);
    }
    *out_paths = arr;
    *out_count = 2u;
    return true;
}
void MockFreeList(void* ctx, char** paths, usize count) {
    ++static_cast<MockProviderCtx*>(ctx)->frees;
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
    auto bm = MountFromProviderApi(reinterpret_cast<const SdkMountProviderApi*>(&base), "mock://disc");
    REQUIRE((bm && (*bm)->Stat("ui/hud.rml")->size == 6u && (*bm)->List("ui")->empty()));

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
    ext.capabilities = MOUNT_PROVIDER_CAP_STAT | MOUNT_PROVIDER_CAP_LIST;
    ext.stat_virtual = &MockStatVirtual;
    ext.list_virtual = &MockListVirtual;
    ext.free_list = &MockFreeList;

    auto m = MountFromProviderApi(&ext, "mock://disc");
    REQUIRE((m && g_ctx));
    CHECK(((*m)->Stat("ui/hud.rml")->size == 6u && g_ctx->stats == 1u && g_ctx->reads == 0u));
    const auto listed = (*m)->List("ui");
    CHECK((listed && listed->size() == 2u && g_ctx->lists == 1u && g_ctx->frees == 1u));
}

TEST_CASE("Manifest-only mods order dependencies without masking their assets") {
    const auto layer = [](const Str& id, const Str& deps, Str value) {
        const Str manifest = "[mod]\nid='" + id + "'\nversion='1.0.0'\ndependencies=[" + deps + "]\n";
        auto mount = value.empty() ? MakeMount({{"mod.toml", manifest}})
                                   : MakeMount({{"mod.toml", manifest}, {"ui/cursor_hand.png", value}});
        return MountStageInput{MountLayerKind::DeclaredPack, id + ".zip", mount};
    };
    const auto bundle = layer("bundle", "'art', '? contrast', '! other'", "");
    const auto art = layer("art", "", "low");
    const auto contrast = layer("contrast", "'art'", "high");
    const auto other = layer("other", "", "");
    const auto plan = [](const auto&... mods) {
        return PackPlanner::StageMountStack(std::array{mods...}, {1, 0, 0}, true);
    };
    CHECK_FALSE(plan(bundle));
    CHECK_FALSE(plan(bundle, art, other));
    REQUIRE(plan(bundle, art));
    const auto staged = plan(bundle, contrast, art);
    REQUIRE(staged);
    REQUIRE(staged->entries.size() == 3u);
    CHECK(staged->entries.back().id == "bundle");
    io::Vfs files;
    for (const auto& entry : staged->entries) files.Add(entry.mount, entry.priority);
    CHECK(io::ReadText(files, "ui/cursor_hand.png", 16).value() == "high");
}

TEST_CASE("Unified MountStack, SemanticVfs, TotalConversion, loose overrides, and MessageTable") {
    auto provider = MakeMount({{"assets/tex.bin", "PROV"}});
    const auto disc = MakePrefixedMount("disc", provider);
    const auto root = disc->Stat("disc");
    const auto file = disc->Stat("disc/assets/tex.bin");
    CHECK((root && root->directory && file && file->size == 4u && !disc->Stat("assets/tex.bin")));
    CHECK((disc->Open("disc/assets/tex.bin") && !disc->Open("disc2/assets/tex.bin")));
    const auto mod = MakePrefixedMount("mods/example", provider);
    const auto mods = mod->List("mods");
    const auto assets = mod->List("mods/example");
    CHECK((mods && mods->size() == 1u && mods->front().name == "example"));
    CHECK((assets && assets->size() == 1u && assets->front().name == "assets"));
    auto base_pack = MakeMount({
        {"pack.toml", "[pack]\nid = \"core.base\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"base\"\n"},
        {"assets/tex.bin", "BASE"},
        {"scripts/mod.luau", "local x = 1"},
    });
    auto loose_override = MakeMount({{"assets/tex.bin", "HD"}, {"scripts/control.luau", "error('no')"}});

    const std::array<MountStageInput, 3> stack_in{{{MountLayerKind::Provider, "provider:disc", provider},
                                                   {MountLayerKind::DeclaredPack, "packs/base", base_pack},
                                                   {MountLayerKind::LooseDirectory, "overrides/hd", loose_override}}};
    const auto staged = PackPlanner::StageMountStack(stack_in, {1, 0, 0}, true);
    REQUIRE((staged && staged->entries.size() == 3u && staged->entries[1].AllowsScripts() &&
             !staged->entries[2].AllowsScripts() && !PackPlanner::FindPackScript(staged->entries[2], "control")));

    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    std::vector<io::Vfs::mount_id> active_ids;
    REQUIRE(PackPlanner::PublishMountStack(vfs, *staged, &active_ids).size() == 3u);
    CHECK(vfs.ResolveProvenance("assets/tex.bin") == Opt<Str>{"overrides/hd"});
    PackManifest pm_base{};
    pm_base.id = "core.base";
    pm_base.version = {1, 0, 0};
    const std::array<PackMountInput, 1u> resolved_in{{{pm_base, base_pack}}};
    CHECK(PackPlanner::MountResolved(vfs, resolved_in, {1, 0, 0}).has_value());

    // Malformed DeclaredPack fails and never becomes a loose override.
    const std::array<MountStageInput, 1> bad_decl{
        {{MountLayerKind::DeclaredPack, "mods/bad.zip", MakeMount({{"pack.toml", "[pack\nid="}})}}};
    CHECK(PackPlanner::StageMountStack(bad_decl, {1, 0, 0}, true).error().kind == PackProblemKind::InvalidManifest);
    const std::vector<Str> raw_archives{"mods/hd.pk4", "mods/HD.zip", "mods/only.pk4"};
    CHECK(FilterSupersededLegacyArchives(raw_archives) == std::vector<Str>{"mods/HD.zip", "mods/only.pk4"});

    // SemanticVfs statuses (Found, Missing, Masked, Unsupported) + TotalConversion.
    auto sbase = MakeMount({{"assets/ok.png", "OK"}, {"assets/masked.png", "M"}, {"assets/movies/intro.webm", "W"}});
    modding::SemanticVfs svfs;
    svfs.Publish(
        {{"core.base", 10, sbase, {}, false, true},
         {"mod.layer", 20, MakeMount({{"assets/ok.png", "MOD"}}), core::StringSet{"assets/masked.png"}, false, false}});
    u32 fb_calls = 0u;
    const HostFallbackFn host_fb = [&](StrView p) -> Opt<std::vector<byte>> {
        ++fb_calls;
        return p == "assets/host.bin" ? Opt<std::vector<byte>>{fixtures::ToBytes("H")} : std::nullopt;
    };
    CHECK(
        (svfs.Resolve("assets/ok.png").owner_pack_id == "mod.layer" &&
         svfs.ResolveWithFallback("assets/host.bin", host_fb).owner_pack_id == "<host_content>" &&
         svfs.ResolveWithFallback("assets/masked.png", host_fb).status == LookupStatus::Masked && fb_calls == 1u &&
         svfs.ResolveSemanticWithFallback(SemanticNamespace::Movies, "intro", host_fb, {.av1_capable = false}).status ==
             LookupStatus::Unsupported &&
         !svfs.IsTotalConversionActive() && svfs.Blame("assets/ok.png").has_value() &&
         svfs.Resolve("assets/missing.png").ShouldFallThrough() && svfs.NegativeCacheSize() >= 1u));
    const std::array<StrView, 1u> inv_p{"assets/missing.png"};
    svfs.InvalidatePaths(inv_p);
    svfs.InvalidateAll();
    CHECK(svfs.NegativeCacheSize() == 0u);

    auto tc_pack = MakeMount(
        {{"pack.toml", "[pack]\nid=\"tc.w\"\nversion=\"1.0.0\"\nrequires_sdk=\"1.0.0\"\ntype=\"total_conversion\"\n"},
         {"assets/tc.bin", "TC"}});
    const std::array<MountStageInput, 2> tc_in{
        {{MountLayerKind::DeclaredPack, "packs/base", base_pack}, {MountLayerKind::DeclaredPack, "packs/tc", tc_pack}}};
    const auto tc_staged = PackPlanner::StageMountStack(tc_in, {1, 0, 0}, true);
    REQUIRE((tc_staged && tc_staged->total_conversion.active && tc_staged->entries.size() == 1u));
    u32 resets = 0u;
    ApplyTotalConversionReset(tc_staged->total_conversion, {[&] { ++resets; }, [&] { ++resets; }, [&] { ++resets; },
                                                            [&] { ++resets; }, [&] { ++resets; }});
    CHECK(resets == 5u);

    // MessageTable precedence, _delete, UTF-8 validation, and MessageLease survival.
    MessageTable table;
    const std::array<MessageLayerInput, 3> layers{{
        {"script", 1, "version = 1\n[strings]\n\"ui.title\" = \"FromScript\"\n", MessageLayerSource::Script},
        {"fallback", 999, "version = 1\n[strings]\n\"ui.title\" = \"FB\"\n\"ui.old\" = \"Old\"\n",
         MessageLayerSource::Fallback},
        {"mod", 10, "version = 1\n[strings]\n_delete = [\"ui.old\"]\n", MessageLayerSource::Mod},
    }};
    REQUIRE(table.ReloadFromTomlLayers(layers, "en").has_value());
    const MessageLease lease = table.Lookup("ui.title");
    CHECK((lease.text == "FromScript" && lease.Generation() == table.Generation() && !table.Lookup("ui.old").Valid()));
    const std::array<StrView, 1> bad_utf8{"[strings]\nx = \"\xFF\xFE\"\n"};
    CHECK_FALSE(table.ReloadFromTomlTexts(bad_utf8, "en").has_value());
    const std::array<MessageLayerInput, 1> v2{{"mod2", 20, "[strings]\n\"ui.title\" = \"V2\"\n"}};
    REQUIRE(table.ReloadFromTomlLayers(v2, "en").has_value());
    CHECK((lease.text == "FromScript" && table.Lookup("ui.title").text == "V2"));
}

TEST_CASE("sdk::pack: load order, manifest v1, cook_manifest security, and WrapPackMount") {
    const auto base = MakeSdkPack("base_game", "base");
    const auto dlc = MakeSdkPack("dlc_a", "dlc", "1.0.0", "[dependencies]\nbase_game = \"1.0.0\"\n");
    const auto mod =
        MakeSdkPack("mod_x", "mod", "1.1.0", "load_after = [\"dlc_a\"]\n[dependencies]\nbase_game = \"1.0.0\"\n");
    const auto plan = sdk::ResolvePackLoadOrder(std::vector{mod, base, dlc}, {1, 2, 0});
    REQUIRE((plan && plan->order.size() == 3u && plan->order[0].id == "base_game" && plan->order[2].id == "mod_x"));
    const std::array<StrView, 2u> toml_layers{"a = 1\n", "b = 2\n"};
    CHECK(sdk::DeepMergeTomlLayers(toml_layers).has_value());

    const auto cyc =
        sdk::ResolvePackLoadOrder(std::vector{MakeSdkPack("ca", "mod", "1.0.0", "[dependencies]\ncb = \"1.0.0\"\n"),
                                              MakeSdkPack("cb", "mod", "1.0.0", "[dependencies]\nca = \"1.0.0\"\n")},
                                  {1, 0, 0});
    CHECK(cyc.error().kind == sdk::PackProblemKind::Cycle);

    const Str base_t = "[pack]\nid = \"bad\"\nversion = \"1.0.0\"\nsdk_api_version = \"1.0\"\nkind = \"mod\"\n";
    for (const Str& bad : std::array<Str, 5>{base_t + "format_version = 2\n", base_t + "capabilities = [\"bad/cap\"]\n",
                                             base_t + "capabilities = [\"dup\",\"dup\"]\n",
                                             base_t + "content_digest = \"md5:" + Str(64u, 'a') + "\"\n",
                                             base_t + "content_digest = \"sha256:abcd\"\n"})
        CHECK_FALSE(sdk::ParsePackManifest(bad).has_value());

    // cook_manifest security & WrapPackMount alias isolation.
    for (const StrView bad : {StrView(""), StrView("{\"format_version\":1}\0", 21), StrView(R"({"format_version":2})"),
                              StrView(R"({"format_version":1,"aliases":{"../e":"a"}})"),
                              StrView(R"({"format_version":1,"aliases":{"b":"/abs"}})"),
                              StrView(R"({"format_version":1,"aliases":{"a":"b","b":"a"}})"),
                              StrView(R"({"format_version":1,"format_version":1})")})
        CHECK_FALSE(sdk::ParseCookManifest(bad).has_value());

    fixtures::TemporaryDirectory tmp;
    fixtures::WriteTextFile(tmp.Path() / "p/assets/a.png", "CANON");
    fixtures::WriteTextFile(tmp.Path() / "p/cook_manifest.json",
                            R"({"format_version":1,"aliases":{"assets/b.png":"assets/a.png"}})");
    fixtures::WriteTextFile(tmp.Path() / "ov/assets/a.png", "OVR_A");
    auto mp = sdk::WrapPackMount(*platform::MakeDirectoryMount(tmp.Path() / "p"));
    REQUIRE(mp);
    io::Vfs vfs;
    vfs.Add(*mp, 10);
    vfs.Add(*platform::MakeDirectoryMount(tmp.Path() / "ov"), 50);
    CHECK((io::ReadText(vfs, "assets/a.png", 16u) == "OVR_A" && io::ReadText(vfs, "assets/b.png", 16u) == "CANON"));
}

TEST_CASE("SpriteExtensionRegistry: CWE-22, composition ops, flip-aware stitch, and Z-order") {
    constexpr StrView kCompJson = R"({
        "schema": 2, "areas": [77],
        "tiles": [
            {"id":"cape","op":"attach","layer":"overlay","parent_joint":{"u":32,"v":16,"size":16},
             "rel_x":4,"rel_y":-2,"w":16,"h":16,"subpixel_x":0.5,"subpixel_y":-0.25,
             "file_1x":"cape_1x.png","file_4x":"cape_4x.png",
             "anim":{"frame_count":4,"columns":2,"fps":4.0,"loop":true},
             "material":{"inherit_lighting":true,"inherit_pbr":true,"normal_map":"cape_n.png"}},
            {"id":"halo","op":"attach","layer":"behind","parent_joint":{"u":32,"v":16,"size":16},
             "rel_x":-6,"rel_y":-8,"w":24,"h":24,"file_1x":"h1.png","file_4x":"h4.png"},
            {"id":"body","op":"replace","layer":"front","parent_joint":{"u":32,"v":16,"size":16},
             "rel_x":0,"rel_y":0,"w":32,"h":32,"file_1x":"b1.png","file_4x":"b4.png"}
        ]
    })";
    auto pack = ParseSpriteExtensionsJson("hero_comp", kCompJson);
    REQUIRE(pack);
    SpriteExtensionRegistry reg;
    reg.RegisterPack(std::move(*pack));

    const auto r_norm = reg.ResolveComposition({.area_id = 77u,
                                                .parent_joint = {32u, 16u, 16u},
                                                .parent_width = 32.0f,
                                                .parent_height = 32.0f,
                                                .anim_time_sec = 0.75,
                                                .high_res = true});
    REQUIRE((r_norm.suppress_parent && r_norm.layers.size() == 3u));
    CHECK((r_norm.layers[0].tile->id == "halo" && r_norm.layers[1].tile->id == "body" &&
           r_norm.layers[2].tile->id == "cape" && r_norm.layers[2].frame_index == 3u &&
           r_norm.layers[2].stitched_x == doctest::Approx(4.5f) &&
           r_norm.layers[2].material.normal_map == "cape_n.png"));

    const auto r_flip = reg.ResolveComposition({.area_id = 77u,
                                                .parent_joint = {32u, 16u, 16u},
                                                .parent_width = 32.0f,
                                                .parent_height = 32.0f,
                                                .parent_flip_x = true,
                                                .high_res = false});
    CHECK((r_flip.layers[2].flip_x && r_flip.layers[2].stitched_x == doctest::Approx(11.5f) &&
           r_flip.layers[2].active_file == "cape_1x.png" &&
           !reg.ResolveActiveTransforms(77u, {32u, 16u, 16u}, {}, 0.0, {}).empty()));

    // CWE-22 path traversal rejection on pack_name, file_1x, script, and PBR normal_map.
    CHECK_FALSE(ParseSpriteExtensionsJson("../escape", kCompJson).has_value());
    CHECK_FALSE(
        ParseSpriteExtensionsJson(
            "ok",
            R"({"schema":1,"areas":[1],"tiles":[{"id":"t","parent_joint":{"u":0,"v":0,"size":8},"rel_x":0,"rel_y":0,"w":8,"h":8,"file_1x":"../evil.png","file_4x":"b.png"}]})")
            .has_value());
    CHECK_FALSE(
        ParseSpriteExtensionsJson(
            "ok",
            R"({"schema":2,"areas":[1],"tiles":[{"id":"t","parent_joint":{"u":0,"v":0,"size":8},"rel_x":0,"rel_y":0,"w":8,"h":8,"file_1x":"a.png","file_4x":"b.png","normal_map":"../evil.png"}]})")
            .has_value());
}

TEST_CASE("LiveDataSession: atomic Mutate rollback, tombstoned runtime IDs, and delta round-trip") {
    auto mount = MakeMount({{"data/prototypes/items.json", R"json({"herb":{"power":25},"tonic":{"power":100}})json"}});
    io::Vfs vfs;
    vfs.Add(mount, 100);
    LiveDataSession session;
    u32 resyncs = 0u;
    session.SetResyncHook([&](const core::rules::DataPipeline&, u64) { ++resyncs; });
    REQUIRE((session.LoadFromVfs(vfs, {}).has_value() && session.Frozen() && resyncs == 1u));

    auto elixir = core::json::ParseText(R"json({"power":250})json");
    REQUIRE(elixir);
    CHECK_FALSE(session.Extend("items", "elixir", *elixir).has_value());

    const core::rules::PatchOperation boost{
        .op = core::rules::PatchOpKind::Replace, .field_path = "power", .value = core::json::Value{80}};
    CHECK_FALSE(session
                    .Mutate([&]() -> Expected<void, Str> {
                        REQUIRE(session.Patch("items", "herb", boost).has_value());
                        return std::unexpected(Str{"rollback"});
                    })
                    .has_value());
    CHECK((session.Frozen() && resyncs == 1u && session.Find("items", "herb")->data.find("power")->AsI64() == 25));

    const u32 tonic_rid = session.Find("items", "tonic")->runtime_id;
    session.Unfreeze();
    REQUIRE((session.Remove("items", "tonic") && session.Extend("items", "ether", *elixir).has_value() &&
             session.Patch("items", "herb", boost).has_value() && session.Refreeze()));
    const u32 ether_rid = session.Find("items", "ether")->runtime_id;
    CHECK((resyncs == 2u && session.Pipeline().FindRuntimeId("items", "tonic") == tonic_rid &&
           !session.Pipeline().IsActive("items", "tonic") && ether_rid != tonic_rid));

    auto delta = session.SerializeLiveMutations();
    REQUIRE((delta && !delta->empty()));
    LiveDataSession reloaded;
    REQUIRE((reloaded.LoadFromVfs(vfs, {}).has_value() && reloaded.DeserializeLiveMutations(*delta).has_value()));
    CHECK((reloaded.Find("items", "tonic") == nullptr &&
           reloaded.Find("items", "herb")->data.find("power")->AsI64() == 80 &&
           reloaded.Find("items", "ether")->runtime_id == ether_rid && reloaded.Generation() > 0u &&
           reloaded.Categories().size() == 1u && !reloaded.Ids("items").empty()));
    reloaded.Unfreeze();
    CHECK((reloaded.Restore("items", "tonic") && reloaded.RestoreAll() && reloaded.Refreeze()));
    (*delta)[0] ^= core::byte{0xFFu};
    CHECK_FALSE(reloaded.DeserializeLiveMutations(*delta).has_value());
}

} // namespace
