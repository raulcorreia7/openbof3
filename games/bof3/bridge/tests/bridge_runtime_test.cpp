#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/i18n/catalog.hpp>
#include <engine/core/scalars.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include "compat/state/snapshot.h"
#include "games/bof3/bridge/decomp_module_host.hpp"
#include "games/bof3/bridge/emi_bridge.hpp"
#include "games/bof3/bridge/extended_state.hpp"
#include "games/bof3/bridge/hook_bridge.hpp"
#include "games/bof3/bridge/mod_hook_bridge.hpp"
#include "games/bof3/bridge/openbof_video_bridge.hpp"
#include "games/bof3/bridge/text_i18n_bridge.hpp"
#include "games/bof3/disc_catalog.h"
#include "games/bof3/mod_hook_table.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <sdk/contract.hpp>
#include <sdk/game_api.h>
#include <span>
#include <vector>

namespace {

using namespace bof3::bridge;
using ::core::f32;
using ::core::i32;
using ::core::i64;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

void AppendU32Le(std::vector<u8>& out, u32 v) {
    out.push_back(static_cast<u8>(v & 0xFFu));
    out.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<u8>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<u8>((v >> 24u) & 0xFFu));
}

void AppendU16Le(std::vector<u8>& out, u16 v) {
    out.push_back(static_cast<u8>(v & 0xFFu));
    out.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
}

// Builds a minimal two-entry sector-aligned EMI archive matching ParseEmiToc layout.
std::vector<u8> MakeTestEmiArchive(std::span<const u8> entry0, std::span<const u8> entry1) {
    constexpr usize kSector = 2048u;
    std::vector<u8> buf(kSector, 0u);
    buf.clear();
    // Header: entry count at 0, "MATH_TBL" tag at 8, 16-byte TOC descriptors starting at 16, padded to 2048.
    AppendU32Le(buf, 2u);
    AppendU32Le(buf, 0u);
    constexpr StrView kTag = "MATH_TBL";
    buf.insert(buf.end(), kTag.begin(), kTag.end());

    auto write_desc = [&](std::span<const u8> data, u32 load_arg, u16 type) {
        AppendU32Le(buf, static_cast<u32>(data.size()));
        AppendU32Le(buf, load_arg);
        const u32 first_word = data.size() >= 4u
                                   ? (static_cast<u32>(data[0]) | (static_cast<u32>(data[1]) << 8u) |
                                      (static_cast<u32>(data[2]) << 16u) | (static_cast<u32>(data[3]) << 24u))
                                   : 0u;
        AppendU32Le(buf, first_word);
        AppendU16Le(buf, type);
        AppendU16Le(buf, 0u);
    };
    write_desc(entry0, 0x80010000u, 1u);
    write_desc(entry1, 0x80020000u, 2u);
    buf.resize(kSector, 0u);

    auto append_aligned = [&](std::span<const u8> data) {
        buf.insert(buf.end(), data.begin(), data.end());
        const usize rem = data.size() % kSector;
        if (rem != 0u) buf.resize(buf.size() + (kSector - rem), 0u);
    };
    append_aligned(entry0);
    append_aligned(entry1);
    return buf;
}

struct StubRenderCapture {
    u32 texture_uploads = 0u;
    u32 camera_sets = 0u;
    u32 env_sets = 0u;
    u32 mesh_draws = 0u;
    u32 sprite_draws = 0u;
    u32 meta_submits = 0u;
    bool last_allow_widescreen = false;
};

struct TextDrawCapture {
    u32 calls = 0u;
    TextDrawCell last{};
};

bool CaptureTextDraw(void* user_data, const TextDrawCell& cell) {
    auto* cap = static_cast<TextDrawCapture*>(user_data);
    ++cap->calls;
    cap->last = cell;
    return true;
}

TEST_CASE("ExtendedState manages entities, counts, enemy scaling, spawn queue, limits, and serialization") {
    ExtendedState state;
    auto& hero = state.UpsertEntity("hero.0", "party");
    hero.stats.hp = 1200;
    hero.stats.max_hp = 2000;
    hero.stats.SetAttr("custom_bonus", 12.5);
    REQUIRE(state.FindEntity("hero.0") != nullptr);
    CHECK(state.FindEntity("hero.0")->stats.GetAttr("custom_bonus") == doctest::Approx(12.5));
    CHECK(state.FindEntity("hero.0")->stats.RemoveAttr("custom_bonus"));
    CHECK(state.FindEntity("hero.0")->stats.GetAttr("custom_bonus", -1.0) == doctest::Approx(-1.0));

    state.SetAbilityCount(42u, 3);
    state.SetInventoryCount(7u, 250);
    CHECK((state.GetAbilityCount(42u) == 3 && state.GetInventoryCount(7u) == 250));
    CHECK((state.GetAbilityCount(99u) == 0 && state.GetInventoryCount(99u) == 0));

    EnemyScaleSpec global{};
    global.hp.mult = 2.0;
    global.phys_out_mult = 1.5;
    global.exp_mult = 2.0;
    global.zenny_flat = 50;
    state.SetGlobalEnemyScale(global);

    EnemyScaleSpec boss{};
    boss.hp.mult = 3.0;
    boss.hp.flat = 100;
    boss.mag_in_mult = 0.5;
    boss.exp_mult = 4.0;
    boss.zenny_mult = 2.0;
    state.SetEnemyScale(14u, boss);

    ExtendedStats boss_stats{};
    boss_stats.hp = 100;
    boss_stats.max_hp = 100;
    state.ApplyEnemyScaleToStats(14u, boss_stats);
    CHECK((boss_stats.hp == 400 && boss_stats.max_hp == 400));
    CHECK(state.ScaleEnemyDamage(14u, 200, false, true) == 100);
    CHECK(state.ScaleEnemyDamage(99u, 100, true, false) == 150);
    CHECK((state.ScaleEnemyExp(14u, 25) == 100 && state.ScaleEnemyZenny(14u, 30) == 60));
    CHECK((state.ScaleEnemyExp(99u, 25) == 50 && state.ScaleEnemyZenny(99u, 30) == 80));

    state.QueueEnemySpawn({.enemy_id = 14u, .slot = 2, .x = 10, .y = 20});
    EnemySpawnRequest popped{};
    REQUIRE(state.PopEnemySpawn(popped));
    CHECK((popped.enemy_id == 14u && popped.slot == 2 && popped.x == 10 && popped.y == 20));
    CHECK_FALSE(state.PopEnemySpawn(popped));

    state.Limits().max_party = 6;
    state.Limits().max_damage = 99999;
    CHECK(state.ResolveLimit("party", 3, true) == 3);
    CHECK(state.ResolveLimit("party", 3, false) == 6);
    CHECK(state.ResolveLimit("damage", 9999, true) == 9999);
    CHECK(state.ResolveLimit("damage", 9999, false) == 99999);

    state.QueueEnemySpawn({.enemy_id = 77u, .slot = 1, .x = 5, .y = 6});
    std::vector<u8> bytes;
    state.Serialize(bytes);
    REQUIRE_FALSE(bytes.empty());

    ExtendedState loaded;
    REQUIRE(loaded.Deserialize(bytes));
    REQUIRE(loaded.FindEntity("hero.0") != nullptr);
    CHECK((loaded.FindEntity("hero.0")->stats.hp == 1200 && loaded.GetAbilityCount(42u) == 3 &&
           loaded.GetInventoryCount(7u) == 250 && loaded.PendingSpawns().empty() &&
           loaded.ScaleEnemyExp(14u, 25) == 100 && loaded.ScaleEnemyZenny(99u, 30) == 80));

    // Reject truncated and bad-magic payloads.
    CHECK_FALSE(loaded.Deserialize(std::span<const u8>{bytes.data(), 4u}));
    bytes[0] ^= 0xFFu;
    CHECK_FALSE(loaded.Deserialize(bytes));
    CHECK(state.RemoveEntity("hero.0"));
    CHECK(state.FindEntity("hero.0") == nullptr);
}

TEST_CASE("EmiBridge parses TOC, resolves entries, validates replacements, and builds virtual EMI archives") {
    const std::array<u8, 8> entry0{0x11u, 0x22u, 0x33u, 0x44u, 0xAAu, 0xBBu, 0xCCu, 0xDDu};
    const std::array<u8, 4> entry1{0x55u, 0x66u, 0x77u, 0x88u};
    const auto archive = MakeTestEmiArchive(entry0, entry1);

    std::vector<EmiTocEntry> entries;
    REQUIRE(ParseEmiToc(archive, entries));
    REQUIRE(entries.size() == 2u);
    CHECK((entries[0].size == 8u && entries[0].load_arg == 0x80010000u && entries[0].type == 1u &&
           entries[0].data_offset == 2048u));
    CHECK((entries[1].size == 4u && entries[1].load_arg == 0x80020000u && entries[1].type == 2u &&
           entries[1].data_offset == 4096u));

    u32 offset = 0u;
    u32 size = 0u;
    REQUIRE(ResolveEmiAsset("BIN/TEST.EMI", 1u, archive, offset, size));
    CHECK((offset == 4096u && size == 4u));
    CHECK_FALSE(ResolveEmiAsset("BIN/TEST.EMI", 2u, archive, offset, size));

    const std::array<u8, 8> good_repl{0x10u, 0x20u, 0x30u, 0x40u, 0x01u, 0x02u, 0x03u, 0x04u};
    const std::array<u8, 4> bad_size_repl{0x10u, 0x20u, 0x30u, 0x40u};
    CHECK(ValidateEmiAsset(entry0, good_repl));
    CHECK_FALSE(ValidateEmiAsset(entry0, bad_size_repl));

    std::vector<u8> rebuilt;
    Str error;
    const std::array<EmiEntryReplacement, 1> repls{{{.entry = 0u, .bytes = good_repl}}};
    REQUIRE_MESSAGE(BuildVirtualEmi(archive, repls, rebuilt, error), error);
    std::vector<EmiTocEntry> rebuilt_entries;
    REQUIRE(ParseEmiToc(rebuilt, rebuilt_entries));
    REQUIRE(rebuilt_entries.size() == 2u);
    CHECK(std::memcmp(rebuilt.data() + rebuilt_entries[0].data_offset, good_repl.data(), good_repl.size()) == 0);
    CHECK(std::memcmp(rebuilt.data() + rebuilt_entries[1].data_offset, entry1.data(), entry1.size()) == 0);

    const std::array<EmiEntryReplacement, 1> oob_repls{{{.entry = 9u, .bytes = good_repl}}};
    CHECK_FALSE(BuildVirtualEmi(archive, oob_repls, rebuilt, error));
}

TEST_CASE("HookSystem enforces vanilla bypass, toggle layering, UI suppression, tables, and caps") {
    HookSystem::ResetAll();

    HookSystem::SetToggle(HookToggleDomain::Fix, HookToggleLayer::User, 3, true);
    CHECK(HookSystem::IsToggleEnabled(HookToggleDomain::Fix, 3));
    HookSystem::SetToggle(HookToggleDomain::Fix, HookToggleLayer::Mod, 3, false);
    CHECK_FALSE(HookSystem::IsToggleEnabled(HookToggleDomain::Fix, 3));
    HookSystem::ClearModToggles();
    CHECK(HookSystem::IsToggleEnabled(HookToggleDomain::Fix, 3));

    HookSystem::SetVanillaMode(true);
    CHECK(HookSystem::IsVanillaMode());

    HookSystem::SetReplacedUiScreensMask((1u << static_cast<u32>(UiScreenId::BattleHud)) |
                                         (1u << static_cast<u32>(UiScreenId::CampMenu)));
    CHECK_FALSE(HookSystem::ShouldSuppressUiScreen(UiScreenId::BattleHud));
    HookSystem::SetVanillaMode(false);
    CHECK(HookSystem::ShouldSuppressUiScreen(UiScreenId::BattleHud));
    CHECK(HookSystem::ShouldSuppressUiScreen(UiScreenId::CampMenu));
    CHECK_FALSE(HookSystem::ShouldSuppressUiScreen(UiScreenId::FieldHud));

    int dummy_table = 42;
    HookSystem::TableBases::Set("items", &dummy_table);
    CHECK(HookSystem::TableBases::Find("items") == &dummy_table);
    HookSystem::TableCounts::Set("items", 256u);
    CHECK(HookSystem::TableCounts::Get("items", 64u) == 256u);
    HookSystem::Caps::Set("custom_cap", 50000);
    CHECK(HookSystem::Caps::Get("custom_cap", 999) == 50000);
    CHECK(HookSystem::Caps::Get("hp", 999) == 99999);
    HookSystem::SetVanillaMode(true);
    CHECK(HookSystem::Caps::Get("custom_cap", 999) == 999);
    CHECK(HookSystem::Caps::Get("hp", 999) == 999);
    HookSystem::SetVanillaMode(false);

    HookSystem::ResetAll();
    CHECK_FALSE(HookSystem::TableBases::HasAny());
    CHECK_FALSE(HookSystem::Caps::HasAny());
    CHECK(HookSystem::ReplacedUiScreensMask() == 0u);
}

TEST_CASE("ModHookBridge maps rule pipelines, resolves ranges, and binds live LuauHost bof3_game API") {
    HookSystem::ResetAll();
    ResetExtendedState();

    CHECK(RulePipelineForHookApi("battle.damage") == "battle.damage");
    CHECK(RulePipelineForHookApi("battle.crit_chance") == "battle.crit");
    CHECK(RulePipelineForHookApi("battle.drop_chance") == "battle.drop_pity");
    CHECK(RulePipelineForHookApi("limit.hp") == "bof3.stat_clamp_hp");
    CHECK(RulePipelineForHookApi("unknown.hook").empty());

    REQUIRE_FALSE(bof3::kModHooks.empty());
    const ModHook* drop_hook = FindModHook(14);
    REQUIRE(drop_hook != nullptr);
    CHECK(StrView{drop_hook->api} == "battle.drop_chance");
    const ModHookRange range = ResolveModHookRange(*drop_hook, {});
    CHECK((range.low == 0 && range.high == 255));
    CHECK(FindModHook(-1) == nullptr);
    CHECK(FindModFunc(-1) == nullptr);
    CHECK(FindModFix(-1) == nullptr);
    CHECK(FindModFeature(-1) == nullptr);

    sim::SimRuntime runtime;
    auto& rules = runtime.Rules();
    bof3::core::RegisterLuauRulePipelines(rules);
    sim::LuauHost luau{runtime};
    RegisterBof3GameLuauApi(luau);

    std::array<sim::ModScriptSet, 1> mods{};
    mods[0].mod_id = "bridge_test_mod";
    mods[0].control_luau = R"(
        rules.add("bof3.stat_clamp_hp", "lift_hp", "after", 10, function(value, cancelled)
            return math.max(value, 12345), cancelled
        end)
        bof3_game.set_limit("party", 5)
    )";
    REQUIRE(luau.RunStage1Data(mods).has_value());
    REQUIRE(luau.RunStage2Control(mods).has_value());

    // Without vanilla mode: Luau rule & bof3_game.set_limit apply.
    BindModHost({.luau = &luau, .rules = &rules, .vanilla = false});
    CHECK(DispatchModCap("hp", 999) == 99999);
    CHECK(DispatchModCap("party", 3) == 5);
    CHECK(ActiveExtendedState().Limits().max_party == 5);

    // Under vanilla mode: strict bypass returns vanilla defaults unmodified.
    BindModHost({.luau = &luau, .rules = &rules, .vanilla = true});
    CHECK(DispatchModCap("hp", 999) == 999);
    CHECK(DispatchModCap("party", 3) == 3);

    ClearModHost();
    ResetExtendedState();
    HookSystem::ResetAll();
}

TEST_CASE("TextI18nBridge resolves area-specific and fallback keys, measures, wraps, draws, and obeys vanilla") {
    ::core::i18n::LocalizationCatalog catalog;
    REQUIRE(catalog
                .RegisterLocaleToml(::core::i18n::LocaleId::Parse("en").value(),
                                    "version = 1\n[game.text.1.2.24]\n0 = \"Dauna Mine Line\"\n[game.text.1.2]\n0 = "
                                    "\"Fallback Line\"\n")
                .has_value());
    REQUIRE(catalog.SetActiveLocaleTag("en"));

    TextI18nBridge bridge;
    bridge.Attach(&catalog, false);
    bridge.SetViewportRight(100);
    TextDrawCapture capture{};
    bridge.SetGlyphDrawCallback(&CaptureTextDraw, &capture);

    const std::array<u8, 4> src_a{1u, 2u, 3u, 4u};
    const std::array<u8, 4> src_b{5u, 6u, 7u, 8u};
    bridge.Observe(src_a.data(), 1, 2, 0, 24);
    bridge.Observe(src_b.data(), 1, 2, 0, 99);

    CHECK(bridge.ResolveTranslation({.family = 1, .group = 2, .slot = 0, .area = 24}) == "Dauna Mine Line");
    CHECK(bridge.ResolveTranslation({.family = 1, .group = 2, .slot = 0, .area = 99}) == "Fallback Line");
    CHECK(bridge.MeasureAdvance(src_a.data(), 0, 0, 8) > 8);
    CHECK(bridge.ShouldWrap(src_a.data(), 80, 10, 8, 0));
    REQUIRE(bridge.Draw(src_a.data(), 12, 24, 0x41, 0, 1, 2));
    CHECK((capture.calls == 1u && capture.last.utf8 == "Dauna Mine Line" && capture.last.x == 12 &&
           capture.last.y == 24));

    bridge.SetVanillaMode(true);
    CHECK(bridge.ResolveTranslation({.family = 1, .group = 2, .slot = 0, .area = 24}).empty());
    CHECK(bridge.MeasureAdvance(src_a.data(), 0, 0, 8) == 8);
    CHECK_FALSE(bridge.ShouldWrap(src_a.data(), 80, 10, 8, 0));
    CHECK_FALSE(bridge.Draw(src_a.data(), 12, 24, 0x41, 0, 1, 2));
}

TEST_CASE("DiscCatalog contains valid non-overlapping NTSC-U entries including SLUS_004.22") {
    REQUIRE(bof3::kDiscCatalog.size() == 887u);
    bool found_exe = false;
    u32 prev_lba = 0u;
    for (const auto& entry : bof3::kDiscCatalog) {
        CHECK_FALSE(entry.path.empty());
        CHECK(entry.size > 0u);
        CHECK(entry.lba >= prev_lba);
        CHECK(entry.sha1.size() == 40u);
        prev_lba = entry.lba;
        if (entry.path == "SLUS_004.22") found_exe = true;
    }
    CHECK(found_exe);
}

TEST_CASE("SnapshotWriter and SnapshotReader round-trip chunks and reject corrupt payloads") {
    struct TestPod {
        u32 magic = 0xCAFEBABEu;
        i32 frame = 77;
    };
    psx::SnapshotWriter writer(1234u, 7u);
    const std::array<u8, 5> blob{1u, 2u, 3u, 4u, 5u};
    REQUIRE(writer.AddChunk(psx::kChunkRam, blob, 2u) == psx::SnapshotError::Ok);
    REQUIRE(writer.AddPod(psx::kChunkMeta, TestPod{}, 1u) == psx::SnapshotError::Ok);
    CHECK(writer.AddChunk(psx::kChunkRam, blob, 2u) == psx::SnapshotError::DuplicateChunk);
    CHECK(writer.ChunkCount() == 2u);

    std::vector<u8> bytes = writer.Finish();
    psx::SnapshotReader reader;
    REQUIRE(psx::SnapshotReader::Open(bytes, reader) == psx::SnapshotError::Ok);
    CHECK((reader.Header().vsync_count == 1234u && reader.Header().flags == 7u && reader.Header().chunk_count == 2u));

    const auto ram = reader.FindChunk(psx::kChunkRam);
    REQUIRE(ram.has_value());
    CHECK((ram->version == 2u && ram->data.size() == 5u && ram->data[4] == 5u));

    TestPod pod{};
    u32 ver = 0u;
    REQUIRE(reader.ReadPod(psx::kChunkMeta, pod, &ver));
    CHECK((pod.magic == 0xCAFEBABEu && pod.frame == 77 && ver == 1u));

    psx::SnapshotReader bad_reader;
    CHECK(psx::SnapshotReader::Open(std::span<const u8>{bytes.data(), 4u}, bad_reader) ==
          psx::SnapshotError::TruncatedHeader);
    std::vector<u8> bad_magic = bytes;
    bad_magic[0] = 'X';
    CHECK(psx::SnapshotReader::Open(bad_magic, bad_reader) == psx::SnapshotError::BadMagic);
}

TEST_CASE("VideoBridge manages canonical VRAM, GP0 primitives, snapshots, widescreen, and FlushToEngine") {
    VideoBridge video;
    video.Reset();
    video.DisplayEnable(true);
    video.DisplayArea(0u, 0u);
    video.SetDisplayMode({.horizontal_resolution = 1u, .vertical_resolution = 0u, .rgb24 = 0u});
    video.SetAreaStart(0, 0);
    video.SetAreaEnd(319, 239);

    // ClearImage + LoadImage + MoveImage + ReadVram canonical 1024x512 verification.
    video.ClearImage({.x = 0, .y = 0, .w = 8, .h = 8}, 0xF8u, 0x00u, 0x00u);
    std::array<u16, 4> readback{};
    video.ReadVram(0u, 0u, 2u, 2u, readback.data());
    CHECK(readback[0] == 0x001Fu);

    const std::array<u32, 2> packed_pixels{0x03E0001Fu, 0x7C007FFFu};
    video.LoadImage({.x = 16, .y = 0, .w = 2, .h = 2}, packed_pixels.data());
    video.MoveImage({.x = 16, .y = 0, .w = 2, .h = 2}, 24u, 0u);
    video.ReadVram(24u, 0u, 2u, 2u, readback.data());
    CHECK((readback[0] == 0x001Fu && readback[1] == 0x03E0u && readback[2] == 0x7FFFu && readback[3] == 0x7C00u));

    // StoreImage round-trips uploaded halfwords.
    std::array<u32, 2> stored{};
    video.StoreImage({.x = 24, .y = 0, .w = 2, .h = 2}, stored.data());
    CHECK((stored[0] == packed_pixels[0] && stored[1] == packed_pixels[1]));

    // GP0 flat triangle (0x20) + textured quad (0x2C) with CLUT + tile rect (0x60).
    video.BeginFrame();
    const std::array<u32, 4> flat_tri{0x20804020u, 0x00100010u, 0x00100050u, 0x00500010u};
    CHECK(video.PushPrim(flat_tri.data(), static_cast<i32>(flat_tri.size())) == 4);
    const std::array<u32, 9> tex_quad{
        0x2C808080u, 0x00200020u, 0x00000000u, 0x00200060u, 0x0001000F,
        0x00600020u, 0x00000F00u, 0x00600060u, 0x00000F0Fu,
    };
    CHECK(video.PushPrim(tex_quad.data(), static_cast<i32>(tex_quad.size())) == 9);
    const std::array<u32, 3> flat_rect{0x600000FFu, 0x00040004u, 0x00080008u};
    CHECK(video.PushPrim(flat_rect.data(), static_cast<i32>(flat_rect.size())) == 3);
    video.EndFrame();

    // Snapshot capture/validate/restore round-trip.
    std::vector<u8> vram_snap;
    std::vector<u8> gpu_snap;
    REQUIRE(video.CaptureSnapshot(vram_snap, gpu_snap));
    CHECK(video.ValidateSnapshot(vram_snap, gpu_snap));
    video.ClearImage({.x = 24, .y = 0, .w = 2, .h = 2}, 0u, 0u, 0u);
    REQUIRE(video.RestoreSnapshot(vram_snap, gpu_snap));
    video.ReadVram(24u, 0u, 2u, 2u, readback.data());
    CHECK((readback[0] == 0x001Fu && readback[3] == 0x7C00u));

    // FlushToEngine against stub render service table (both widescreen and --vanilla).
    StubRenderCapture cap{};
    sdk::RenderServiceTable render{};
    render.abi_version = sdk::kContractABIVersion;
    render.struct_size = sizeof(sdk::RenderServiceTable);
    render.upload_texture = [](void* h, const sdk::TextureUpload* t) -> bool {
        if (t == nullptr) return false;
        ++static_cast<StubRenderCapture*>(h)->texture_uploads;
        return true;
    };
    render.set_camera = [](void* h, const sdk::CameraView* c) -> bool {
        if (c == nullptr) return false;
        auto* s = static_cast<StubRenderCapture*>(h);
        ++s->camera_sets;
        s->last_allow_widescreen = c->allow_widescreen;
        return true;
    };
    render.set_environment = [](void* h, const sdk::SceneEnvironment* e) -> bool {
        if (e == nullptr) return false;
        ++static_cast<StubRenderCapture*>(h)->env_sets;
        return true;
    };
    render.draw_meshes = [](void* h, const sdk::MeshDraw*, usize count) -> bool {
        static_cast<StubRenderCapture*>(h)->mesh_draws += static_cast<u32>(count);
        return true;
    };
    render.draw_sprites = [](void* h, const sdk::SpriteDraw*, usize count) -> bool {
        static_cast<StubRenderCapture*>(h)->sprite_draws += static_cast<u32>(count);
        return true;
    };
    render.submit_draw_meta = [](void* h, const sdk::DrawMeta*, usize count) -> bool {
        static_cast<StubRenderCapture*>(h)->meta_submits += static_cast<u32>(count);
        return true;
    };

    sdk::HostServiceTable services{};
    services.abi_version = sdk::kContractABIVersion;
    services.struct_size = sizeof(sdk::HostServiceTable);
    services.capability_flags = sdk::kServiceCapRender;
    services.host = &cap;
    services.render = &render;

    video.ConfigureWidescreen(1280u, 720u, false);
    video.FlushToEngine(&services, 1280u, 720u, false);
    CHECK((cap.camera_sets >= 1u && cap.last_allow_widescreen && cap.texture_uploads >= 1u && cap.mesh_draws >= 1u));

    video.ConfigureWidescreen(1280u, 720u, true);
    video.FlushToEngine(&services, 1280u, 720u, true);
    CHECK((cap.camera_sets >= 2u && !cap.last_allow_widescreen));
}

TEST_CASE("DecompGameHost rejects snapshots with mismatched build fingerprint") {
    DecompGameHost host;
    std::vector<::core::byte> snap;
    REQUIRE(host.SaveModuleState(snap));
    CHECK(host.LoadModuleState(snap));

    // Locate the META chunk payload inside the inner BOF3SNAP archive and flip one fingerprint byte.
    const std::array<u8, 4> meta_id{'M', 'E', 'T', 'A'};
    const auto* raw = reinterpret_cast<const u8*>(snap.data());
    const auto it = std::search(raw, raw + snap.size(), meta_id.begin(), meta_id.end());
    REQUIRE(it != raw + snap.size());
    const usize fp_offset = static_cast<usize>(it - raw) + 12u + 8u; // chunk header (12) + abi/ptr_w (8)
    REQUIRE(fp_offset < snap.size());

    std::vector<::core::byte> stale = snap;
    stale[fp_offset] ^= ::core::byte{0x01};
    CHECK_FALSE(host.LoadModuleState(stale));
}

TEST_CASE("VideoBridge shifts mirrored POLY_FT4 UVs +1 without double-shifting 255-wrapped cells") {
    struct UvCapture {
        f32 min_u = 10.0f;
        f32 max_u = -10.0f;
        u32 verts = 0u;
    };
    UvCapture uv{};
    sdk::RenderServiceTable render{};
    render.abi_version = sdk::kContractABIVersion;
    render.struct_size = sizeof(sdk::RenderServiceTable);
    render.upload_texture = [](void*, const sdk::TextureUpload*) -> bool { return true; };
    render.set_camera = [](void*, const sdk::CameraView*) -> bool { return true; };
    render.set_environment = [](void*, const sdk::SceneEnvironment*) -> bool { return true; };
    render.draw_sprites = [](void*, const sdk::SpriteDraw*, usize) -> bool { return true; };
    render.submit_draw_meta = [](void*, const sdk::DrawMeta*, usize) -> bool { return true; };
    render.draw_meshes = [](void* h, const sdk::MeshDraw* meshes, usize count) -> bool {
        auto* c = static_cast<UvCapture*>(h);
        for (usize m = 0u; m < count; ++m) {
            for (usize i = 0u; i < meshes[m].vertex_count; ++i) {
                const f32 u = meshes[m].vertices[i].uv.x;
                c->min_u = std::min(c->min_u, u);
                c->max_u = std::max(c->max_u, u);
                ++c->verts;
            }
        }
        return true;
    };
    sdk::HostServiceTable services{};
    services.abi_version = sdk::kContractABIVersion;
    services.struct_size = sizeof(sdk::HostServiceTable);
    services.capability_flags = sdk::kServiceCapRender;
    services.host = &uv;
    services.render = &render;

    VideoBridge video;
    video.Reset();
    video.DisplayEnable(true);
    video.DisplayArea(0u, 0u);
    video.SetDisplayMode({.horizontal_resolution = 1u, .vertical_resolution = 0u, .rgb24 = 0u});
    video.SetAreaStart(0, 0);
    video.SetAreaEnd(319, 239);

    // Non-255 horizontally mirrored quad: [cell_u + w - 1, cell_u - 1] = [10, 6] -> expects [7/256, 11/256].
    video.BeginFrame();
    const std::array<u32, 9> mirrored_mid{
        0x2C808080u, 0x00140014u, 0x0000000Au, 0x00140018u, 0x00000006u,
        0x001C0014u, 0x0000080Au, 0x001C0018u, 0x00000806u,
    };
    REQUIRE(video.PushPrim(mirrored_mid.data(), static_cast<i32>(mirrored_mid.size())) == 9);
    video.EndFrame();
    video.FlushToEngine(&services, 1280u, 720u, true);
    REQUIRE(uv.verts >= 4u);
    CHECK(uv.min_u == doctest::Approx(7.0f / 256.0f).epsilon(1e-4));
    CHECK(uv.max_u == doctest::Approx(11.0f / 256.0f).epsilon(1e-4));

    // 255-wrapped horizontally mirrored quad: [3, 255] -> expects [0/256, 4/256] (shifted once, not [1, 5]).
    uv = {};
    video.BeginFrame();
    const std::array<u32, 9> mirrored_wrap{
        0x2C808080u, 0x00140028u, 0x00000003u, 0x0014002Cu, 0x000000FFu,
        0x001C0028u, 0x00000803u, 0x001C002Cu, 0x000008FFu,
    };
    REQUIRE(video.PushPrim(mirrored_wrap.data(), static_cast<i32>(mirrored_wrap.size())) == 9);
    video.EndFrame();
    video.FlushToEngine(&services, 1280u, 720u, true);
    REQUIRE(uv.verts >= 4u);
    CHECK(uv.min_u == doctest::Approx(0.0f / 256.0f).epsilon(1e-4));
    CHECK(uv.max_u == doctest::Approx(4.0f / 256.0f).epsilon(1e-4));
}

} // namespace
