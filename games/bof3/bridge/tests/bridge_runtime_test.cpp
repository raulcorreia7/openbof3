#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/cook/asset_pipeline.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/i18n/catalog.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include "compat/kernel/kernel.h"
#include "compat/pad/pad_bits.h"
#include "compat/state/snapshot.h"
#include "games/bof3/bridge/ext/emi_bridge.hpp"
#include "games/bof3/bridge/ext/enhancement_policy.hpp"
#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/ext/mod_hook_bridge.hpp"
#include "games/bof3/bridge/ext/sprite_composition.hpp"
#include "games/bof3/bridge/ext/text_i18n_bridge.hpp"
#include "games/bof3/bridge/ext/ui_rml_bridge.hpp"
#include "games/bof3/bridge/host/decomp_module_host.hpp"
#include "games/bof3/bridge/host/dev_bridge.hpp"
#include "games/bof3/bridge/scene/aura_catalog.hpp"
#include "games/bof3/bridge/scene/biome_lighting.hpp"
#include "games/bof3/bridge/scene/scene_classifier.hpp"
#include "games/bof3/bridge/scene/scene_transition.hpp"
#include "games/bof3/bridge/state/extended_state.hpp"
#include "games/bof3/bridge/state/native_runtime.hpp"
#include "games/bof3/bridge/state/snapshot_codec.hpp"
#include "games/bof3/bridge/video/video_bridge.hpp"
#include "games/bof3/bridge/video/vram_texture_cache.hpp"
#include "games/bof3/disc_catalog.h"
#include "games/bof3/mod_hook_table.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <libapi.h>
#include <sdk/contract.hpp>
#include <sdk/game_api.h>
#include <span>
#include <sstream>
#include <type_traits>
#include <vector>

extern "C" {
#include "area/area.h"
#include "game/character.h"
#include "game/gene.h"
#include "game/state.h"
#include "match/bss_aliases.h"
#include "menu/save_data.h"
#include "slus/data.h"
#include "sys/actor.h"
}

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

struct CellCapture {
    struct UvCapture {
        sdk::DrawMeta owner{};
        f32 min_u = 10.0f;
        f32 max_u = -10.0f;
        u32 verts = 0u;
        u32 depth_write_draws = 0u;
        u32 depth_test_draws = 0u;
        u32 total_draws = 0u;
    };
    UvCapture uv{};
    sdk::RenderServiceTable render{};
    sdk::HostServiceTable services{};
    VideoBridge video;
    static constexpr std::array<u32, 9> kMirroredWrap{
        0x2C808080u, 0x00140028u, 0x00000003u, 0x0014002Cu, 0x000000FFu,
        0x001C0028u, 0x00000803u, 0x001C002Cu, 0x000008FFu,
    };

    CellCapture() {
        render.abi_version = sdk::kContractABIVersion;
        render.struct_size = sizeof(sdk::RenderServiceTable);
        render.upload_texture = [](void*, const sdk::TextureUpload*) -> bool { return true; };
        render.set_camera = [](void*, const sdk::CameraView*) -> bool { return true; };
        render.set_environment = [](void*, const sdk::SceneEnvironment*) -> bool { return true; };
        render.draw_sprites = [](void*, const sdk::SpriteDraw*, usize) -> bool { return true; };
        render.submit_draw_meta = [](void* h, const sdk::DrawMeta* meta, usize count) -> bool {
            if (count != 0u) static_cast<UvCapture*>(h)->owner = meta[0];
            return true;
        };
        render.draw_meshes = [](void* h, const sdk::MeshDraw* meshes, usize count) -> bool {
            auto* c = static_cast<UvCapture*>(h);
            for (usize m = 0u; m < count; ++m) {
                ++c->total_draws;
                if (meshes[m].depth_write) ++c->depth_write_draws;
                if (meshes[m].depth_test) ++c->depth_test_draws;
                for (usize i = 0u; i < meshes[m].vertex_count; ++i) {
                    const f32 u = meshes[m].vertices[i].uv.x;
                    c->min_u = std::min(c->min_u, u);
                    c->max_u = std::max(c->max_u, u);
                    ++c->verts;
                }
            }
            return true;
        };

        services.abi_version = sdk::kContractABIVersion;
        services.struct_size = sizeof(sdk::HostServiceTable);
        services.capability_flags = sdk::kServiceCapRender;
        services.host = &uv;
        services.render = &render;

        video.Reset();
        video.DisplayEnable(true);
        video.DisplayArea(0u, 0u);
        video.SetDisplayMode({.horizontal_resolution = 1u, .vertical_resolution = 0u, .rgb24 = 0u});
        video.SetAreaStart(0, 0);
        video.SetAreaEnd(319, 239);
    }
};

TEST_CASE_FIXTURE(CellCapture,
                  "VideoBridge shifts mirrored POLY_FT4 UVs +1 without double-shifting 255-wrapped cells") {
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
    REQUIRE(video.PushPrim(kMirroredWrap.data(), static_cast<i32>(kMirroredWrap.size())) == 9);
    video.EndFrame();
    video.FlushToEngine(&services, 1280u, 720u, true);
    REQUIRE(uv.verts >= 4u);
    CHECK(uv.min_u == doctest::Approx(0.0f / 256.0f).epsilon(1e-4));
    CHECK(uv.max_u == doctest::Approx(4.0f / 256.0f).epsilon(1e-4));
}

TEST_CASE_FIXTURE(CellCapture, "VideoBridge restores the airborne support of mirrored cells") {
    // The final opaque row is 25. Two transparent rows follow it, and the actor floats three pixels up.
    const std::array<u32, 2> palette{0x7fff0000u, 0u};
    const std::array<u32, 1> sole{0x1111u};
    video.LoadImage({.x = 0, .y = 0, .w = 4, .h = 1}, palette.data());
    video.LoadImage({.x = 0, .y = 5, .w = 2, .h = 1}, sole.data());
    video.BeginFrame();
    video.SetDrawBucket(psx::DrawBucket::BattleScene);
    psx::SetPrimitiveOwner(
        [](const void*, const ::core::i16** anchor) -> u64 {
            static constexpr ::core::i16 kOrigin[]{40, 22};
            *anchor = kOrigin;
            return 17u;
        },
        {.sprite_placement = [](const void*, psx::PrimitiveOwner* owner) {
            owner->clearance = 3.0f;
            owner->shadow_root = 41u;
        }});
    const auto pushed = video.PushPrim(kMirroredWrap.data(), static_cast<i32>(kMirroredWrap.size()));
    psx::SetPrimitiveOwner(nullptr);
    REQUIRE(pushed == 9);
    video.EndFrame();
    std::vector<u8> page;
    video.CaptureScene(page);
    REQUIRE(page.size() > sizeof(FieldEnvironment));
    video.RestoreScene(std::span{page}.first(sizeof(FieldEnvironment)));
    video.RestoreScene(page);
    video.FlushToEngine(&services, 1280u, 720u, false);
    CHECK(uv.owner.draw_id == ((1ULL << 61u) | 41u));
    CHECK((uv.owner.flags & ENGINE_DRAW_META_FLAG_SCREEN_SUPPORT) != 0u);
    CHECK((uv.owner.flags & ENGINE_DRAW_META_FLAG_GROUNDED) == 0u);
    CHECK(uv.owner.support_y == doctest::Approx(29.0f / 240.0f));
}

TEST_CASE_FIXTURE(CellCapture, "VideoBridge anchors crossed foliage at the common trunk") {
    // Crossed foliage panels share one vertical trunk. A forward leaf corner is below the trunk.
    video.BeginFrame();
    video.SetDrawBucket(psx::DrawBucket::FieldScene);
    psx::SetPrimitiveOwner([](const void*, const ::core::i16**) -> u64 { return 7ULL << 32u; },
                           {.raised = [](u64) { return true; }});
    for (const u32 offset : {0u, 3u, 8u}) {
        auto panel = kMirroredWrap;
        panel[1] += offset << 16u;
        panel[5] += offset << 16u;
        CHECK(video.PushPrim(panel.data(), static_cast<i32>(panel.size())) == 9);
    }
    psx::SetPrimitiveOwner(nullptr);
    video.EndFrame();
    video.FlushToEngine(&services, 1280u, 720u, false);
    CHECK(uv.owner.render_class == ENGINE_RENDER_CLASS_RAISED_PROP);
    CHECK(uv.owner.support_y == doctest::Approx(28.0f / 240.0f));
    CHECK(uv.depth_write_draws == uv.total_draws);
    CHECK(uv.depth_test_draws == 0u);
}

TEST_CASE_FIXTURE(CellCapture, "VideoBridge writes receiver depth only for opaque world geometry under HD lighting") {
    const std::array<u32, 4> opaque_tri{0x20804020u, 0x00100010u, 0x00100050u, 0x00500010u};
    const std::array<u32, 4> semi_tri{0x22804020u, 0x00100010u, 0x00100050u, 0x00500010u};

    video.BeginFrame();
    video.SetDrawBucket(psx::DrawBucket::FieldScene);
    REQUIRE(video.PushPrim(opaque_tri.data(), static_cast<i32>(opaque_tri.size())) == 4);
    REQUIRE(video.PushPrim(semi_tri.data(), static_cast<i32>(semi_tri.size())) == 4);
    video.SetDrawBucket(psx::DrawBucket::Effect);
    REQUIRE(video.PushPrim(opaque_tri.data(), static_cast<i32>(opaque_tri.size())) == 4);
    video.SetDrawBucket(psx::DrawBucket::GameUI);
    REQUIRE(video.PushPrim(opaque_tri.data(), static_cast<i32>(opaque_tri.size())) == 4);
    video.SetDrawBucket(psx::DrawBucket::Backdrop);
    REQUIRE(video.PushPrim(opaque_tri.data(), static_cast<i32>(opaque_tri.size())) == 4);
    video.EndFrame();

    // HD lighting enabled: only the single opaque FieldScene terrain triangle writes depth; depth_test stays false.
    video.FlushToEngine(&services, 1280u, 720u, false);
    CHECK(uv.total_draws == 5u);
    CHECK(uv.depth_write_draws == 1u);
    CHECK(uv.depth_test_draws == 0u);

    // Strict --vanilla: zero depth writes and zero depth tests.
    uv = {};
    video.FlushToEngine(&services, 1280u, 720u, true);
    CHECK(uv.total_draws == 5u);
    CHECK(uv.depth_write_draws == 0u);
    CHECK(uv.depth_test_draws == 0u);
}

TEST_CASE("VideoBridge maps all four PS1 ABR semi-transparent modes without writing depth") {
    struct AbrCapture {
        std::vector<u8> blends;
        std::vector<u8> abr_modes;
        std::vector<f32> alphas;
        u32 depth_writes = 0u;
    };
    AbrCapture cap{};
    sdk::RenderServiceTable render{};
    render.abi_version = sdk::kContractABIVersion;
    render.struct_size = sizeof(sdk::RenderServiceTable);
    render.upload_texture = [](void*, const sdk::TextureUpload*) -> bool { return true; };
    render.set_camera = [](void*, const sdk::CameraView*) -> bool { return true; };
    render.set_environment = [](void*, const sdk::SceneEnvironment*) -> bool { return true; };
    render.draw_sprites = [](void*, const sdk::SpriteDraw*, usize) -> bool { return true; };
    render.submit_draw_meta = [](void*, const sdk::DrawMeta*, usize) -> bool { return true; };
    render.draw_meshes = [](void* h, const sdk::MeshDraw* meshes, usize count) -> bool {
        auto* c = static_cast<AbrCapture*>(h);
        for (usize i = 0u; i < count; ++i) {
            c->blends.push_back(meshes[i].blend);
            c->abr_modes.push_back(meshes[i].abr_mode);
            c->alphas.push_back(meshes[i].vertex_count > 0u ? meshes[i].vertices[0].color.a : -1.0f);
            if (meshes[i].depth_write) ++c->depth_writes;
        }
        return true;
    };
    sdk::HostServiceTable services{};
    services.abi_version = sdk::kContractABIVersion;
    services.struct_size = sizeof(sdk::HostServiceTable);
    services.capability_flags = sdk::kServiceCapRender;
    services.host = &cap;
    services.render = &render;

    VideoBridge video;
    video.Reset();
    video.DisplayEnable(true);
    video.DisplayArea(0u, 0u);
    video.SetDisplayMode({.horizontal_resolution = 1u, .vertical_resolution = 0u, .rgb24 = 0u});
    video.SetAreaStart(0, 0);
    video.SetAreaEnd(319, 239);

    const std::array<u32, 4> semi_tri{0x228040C0u, 0x00100010u, 0x00100050u, 0x00500010u};
    video.BeginFrame();
    video.SetDrawBucket(psx::DrawBucket::FieldScene);
    for (u32 abr = 0u; abr < 4u; ++abr) {
        video.SetTexpageMode({.semi_transparency = abr});
        REQUIRE(video.PushPrim(semi_tri.data(), static_cast<i32>(semi_tri.size())) == 4);
    }
    video.EndFrame();
    video.FlushToEngine(&services, 1280u, 720u, false);

    REQUIRE(cap.blends.size() == 4u);
    CHECK(cap.blends[0] == sdk::kBlendAlpha);
    CHECK(cap.blends[1] == sdk::kBlendAdditive);
    CHECK(cap.blends[2] == sdk::kBlendSubtractive);
    CHECK(cap.blends[3] == sdk::kBlendQuarterAdditive);
    CHECK(cap.alphas[0] == doctest::Approx(0.5f));
    CHECK(cap.alphas[1] == doctest::Approx(1.0f));
    CHECK(cap.alphas[2] == doctest::Approx(1.0f));
    CHECK(cap.alphas[3] == doctest::Approx(1.0f));
    CHECK(cap.depth_writes == 0u);
}

TEST_CASE("CARD2 PsyQ compatibility ABI uses void signatures matching libcard") {
    static_assert(std::is_same_v<decltype(&InitCARD2), void (*)(psx_long_t)>);
    static_assert(std::is_same_v<decltype(&StartCARD2), void (*)()>);
    static_assert(std::is_same_v<decltype(&StopCARD2), void (*)()>);
    static_assert(std::is_same_v<decltype(&_ExitCard), void (*)()>);
    InitCARD2(1);
    StartCARD2();
    StopCARD2();
    _ExitCard();
    CHECK(true);
}

TEST_CASE("SpriteComposition supports v1/v2 JSON/TOML, animation, flipping, inheritance, callbacks, and vanilla") {
    SpriteCompositionRegistry reg;
    Str err;

    // Schema v1 dictionary compatibility (extensions.json).
    constexpr StrView kV1Json = R"({
        "schema": 1,
        "boss_wing_v1": {
            "area": 120,
            "encounter": 35,
            "suppress": false,
            "covered_sides": 2,
            "tiles": [
                {"id": 10, "rel_x": -8, "rel_y": -12, "w": 16, "h": 24, "side": "back", "layer": "behind", "indexed": true}
            ]
        }
    })";
    REQUIRE_MESSAGE(reg.LoadJson(kV1Json, &err), err);
    CHECK(reg.RuleCount() == 1u);

    // Schema v2 TOML with animation frames, subpixel anchoring, Z-bias, inheritance, and callback hook.
    constexpr StrView kV2Toml = R"(
schema = 2

[[rules]]
id = "entity_wings_v2"
priority = 10
op = "attach"
suppress_sides = "back"

[rules.match]
encounter = [35]
pose = [4]

[[rules.parts]]
id = 20
op = "attach"
layer = "behind"
z_bias = -2
anchor_x = 4
anchor_y = 6
rel_x = -2
rel_y = -4
sub_x = 0.25
sub_y = 0.5
w = 12
h = 16
flip_aware = true
indexed = true
texture_path = "sprites/wings.png"
inherit = ["clut", "hit_flash", "status_tint", "fade", "lighting", "shadow"]
ticks_per_frame = 2
luau_callback = "test.flap"
frames = [
    { u = 0, v = 0, w = 12, h = 16, rel_x = 0, rel_y = 0 },
    { u = 12, v = 0, w = 12, h = 16, rel_x = 1, rel_y = -1 }
]

[[rules.parts]]
id = 21
op = "replace"
layer = "overlay"
z_bias = 5
anchor_x = 0
anchor_y = 0
w = 8
h = 8
inherit = ["fade"]
)";
    REQUIRE_MESSAGE(reg.LoadToml(kV2Toml, &err), err);
    CHECK(reg.RuleCount() == 2u);

    struct CallbackSpy {
        u32 calls = 0u;
    } spy{};
    reg.SetCallback(
        [](void* ud, StrView name, const SpriteComposeContext&, const SpritePartSpec&, SpritePartAdjustment& out) {
            if (name != "test.flap") return false;
            ++static_cast<CallbackSpy*>(ud)->calls;
            out.offset_x = 0.5f;
            return true;
        },
        &spy);

    SpriteComposeContext ctx{};
    ctx.state = {.tick = 3u, .area = 120u, .pose = 4u, .encounter = 35u, .active = true};
    ctx.owner_name = 0x1234u;
    ctx.tpage = 0x15u;
    ctx.clut = 0x220u;
    ctx.parent_w = 32;
    ctx.parent_h = 40;
    ctx.flipped_x = true;
    ctx.entity = {
        .owner_name = 0x1234u,
        .tpage = 0x15u,
        .clut = 0x220u,
        .tint_r = 0.5f,
        .tint_g = 1.0f,
        .tint_b = 0.75f,
        .hit_flash = 0.8f,
        .fade_alpha = 0.5f,
        .view_z = 420.0f,
        .support_y = 180.0f,
        .battle_role = 2u,
        .flipped_x = true,
    };

    ResolvedSpriteComposition resolved;
    reg.Resolve(ctx, resolved);
    REQUIRE(resolved.parts.size() == 3u);
    CHECK(resolved.has_replacement);
    CHECK(resolved.suppressed_sides == static_cast<u8>(SpriteSideMask::Back));
    CHECK(spy.calls == 1u);

    // Ordered by layer then z_bias: part 20 (Behind/-2), part 10 (Behind/0), part 21 (Overlay/5).
    CHECK((resolved.parts[0].id == 20u && resolved.parts[0].frame_index == 1u));
    CHECK(resolved.parts[0].clut == 0x220u);
    CHECK(resolved.parts[0].hit_flash == doctest::Approx(0.8f));
    CHECK(resolved.parts[0].tint_r == doctest::Approx(0.5f));
    CHECK(resolved.parts[0].alpha == doctest::Approx(0.5f));
    // Flipped X: parent_w(32) - (anchor(4) + rel(-2+1) - pivot(0)) - part_w(12) - (sub(0.25) + adj(0.5)) = 16.25.
    CHECK(resolved.parts[0].draw_x == doctest::Approx(16.25f));
    CHECK(resolved.parts[1].id == 10u);
    CHECK(resolved.parts[2].id == 21u);
    // Part 21 inherits only fade, not hit_flash or status_tint.
    CHECK((resolved.parts[2].hit_flash == doctest::Approx(0.0f) && resolved.parts[2].tint_r == doctest::Approx(1.0f)));
    CHECK(resolved.parts[2].alpha == doctest::Approx(0.5f));

    // Strict --vanilla bypass returns zero parts and zero suppression.
    ctx.vanilla = true;
    reg.Resolve(ctx, resolved);
    CHECK((resolved.parts.empty() && !resolved.suppress_parent && resolved.suppressed_sides == 0u));

    // Path traversal rejection.
    constexpr StrView kBadPathJson = R"({"rules":[{"parts":[{"texture_path":"../secret.png"}]}]})";
    CHECK_FALSE(reg.LoadJson(kBadPathJson, &err));
    constexpr StrView kAbsPathJson = R"({"rules":[{"parts":[{"texture_path":"/abs/sprite.png"}]}]})";
    CHECK_FALSE(reg.LoadJson(kAbsPathJson, &err));
    CHECK_FALSE(IsSafeRelativeSpritePath("dir\\escape.png"));
    CHECK_FALSE(IsSafeRelativeSpritePath("C:drive.png"));

    // Zero artificial cap: 32 parts resolve intact without truncation at legacy 16-part cap.
    SpriteCompositionRegistry many;
    SpriteCompositionRule rule{.id = "many_parts", .enabled = true};
    for (u32 i = 0u; i < 32u; ++i) {
        rule.parts.push_back(SpritePartSpec{.id = i, .w = 4u, .h = 4u});
    }
    many.AddRule(std::move(rule));
    ctx.vanilla = false;
    many.Resolve(ctx, resolved);
    CHECK(resolved.parts.size() == 32u);
}

TEST_CASE("DevBridge studio sandbox commands validate inputs and forward VisualDiagnosticsConfig") {
    struct DevSpy {
        bool vanilla = false;
        u32 diag_calls = 0u;
        VisualDiagnosticsConfig last{};
    } spy{};

    DevBridge dev;
    dev.SetCallbacks({
        .user_data = &spy,
        .set_vanilla = [](void* ud, bool flag) { static_cast<DevSpy*>(ud)->vanilla = flag; },
        .set_visual_diag =
            [](void* ud, const VisualDiagnosticsConfig& cfg) {
                auto* s = static_cast<DevSpy*>(ud);
                ++s->diag_calls;
                s->last = cfg;
            },
    });

    std::array<char, 256> reply{};
    usize reply_len = 0u;

    CHECK(BossEncounterForIndex(0u) == 1u);
    CHECK(BossEncounterForIndex(34u) == 55u);
    CHECK(BossEncounterForIndex(35u) == 0u);
    for (u32 idx = 0u; idx < kAuthenticBossCount; ++idx) {
        const u32 enc = BossEncounterForIndex(idx);
        CHECK(enc > 0u);
        CHECK(BossHomeAreaForEncounter(enc) > 0u);
    }
    CHECK(BossHomeAreaForEncounter(1u) == 24u);
    CHECK(BossHomeAreaForEncounter(35u) == 120u);
    CHECK(BossHomeAreaForEncounter(55u) == 198u);
    CHECK(ComputeModuleBuildFingerprint() != 0u);
    CHECK(dev.Execute("boss 35", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()}.starts_with("err:"));

    CHECK(dev.Execute("ab_toggle", reply.data(), reply.size(), &reply_len));
    CHECK((spy.vanilla && dev.Diagnostics().vanilla && StrView{reply.data()}.find("vanilla") != StrView::npos));
    CHECK(dev.Execute("ab_toggle", reply.data(), reply.size(), &reply_len));
    CHECK_FALSE(spy.vanilla);

    CHECK(dev.Execute("occlusion crystal 0.8 0.3", reply.data(), reply.size(), &reply_len));
    CHECK(spy.last.occlusion_mode == 5u);
    CHECK(spy.last.occlusion_strength == doctest::Approx(0.8f));
    CHECK(spy.last.occlusion_softness == doctest::Approx(0.3f));

    CHECK(dev.Execute("wind reduced", reply.data(), reply.size(), &reply_len));
    CHECK(spy.last.wind_mode == WindMode::Reduced);

    CHECK(dev.Execute("diag shadows off", reply.data(), reply.size(), &reply_len));
    CHECK_FALSE(spy.last.shadows_enabled);
    CHECK(dev.Execute("diag reset", reply.data(), reply.size(), &reply_len));
    CHECK((spy.last.shadows_enabled && spy.last.occlusion_mode == 1u && spy.last.wind_mode == WindMode::On));
    CHECK(spy.diag_calls >= 5u);
}

TEST_CASE("DevBridge split dispatchers preserve command parity and BossCameraDefaults match decomp") {
    DevBridge dev;
    std::array<char, 512> reply{};
    usize reply_len = 0u;

    CHECK(dev.Execute("", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()} == "err: empty command");
    CHECK(dev.Execute("help", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()}.starts_with("commands:"));
    CHECK(dev.Execute("status", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()}.find("occ=") != StrView::npos);
    CHECK(dev.Execute("reload_mods", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()} == "err: reload_mods unavailable");
    CHECK(dev.Execute("lang en", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()} == "err: usage lang <bcp47>");
    CHECK(dev.Execute("warp 24", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()} == "err: scene/warp requires active field gameplay");
    CHECK(dev.Execute("enter_battle 36", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()} == "err: enter_battle requires active field gameplay");
    CHECK(dev.Execute("spell_sandbox garr 105 36", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()} == "err: spell_sandbox requires active field or battle gameplay");
    CHECK(dev.Execute("give_item", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()}.starts_with("err: usage give_item"));
    CHECK(dev.Execute("set_hp 9 100", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()}.starts_with("err: usage set_hp"));
    CHECK(dev.Execute("diag unknown_flag on", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()}.starts_with("err: unknown diag key"));
    CHECK(dev.Execute("unknown_verb", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()}.starts_with("err: unknown command"));

    const BossCameraDefaults elder = BossCameraDefaultsForEncounter(37u);
    CHECK((elder.camera_x_fixed == 0x240000 && elder.camera_y_fixed == 0x1C8000 && elder.camera_offset_y == 48 &&
           !elder.preserve_camera));
    const BossCameraDefaults worker = BossCameraDefaultsForEncounter(7u);
    CHECK((worker.camera_x_fixed == 0x2F0000 && worker.camera_y_fixed == 0x230000 && !worker.preserve_camera));
    const BossCameraDefaults gazer = BossCameraDefaultsForEncounter(28u);
    CHECK((gazer.camera_x_fixed == 0x298000 && gazer.camera_y_fixed == 0x048000 && gazer.camera_offset_y == 229));
    const BossCameraDefaults gisshan = BossCameraDefaultsForEncounter(30u);
    CHECK((gisshan.camera_x_fixed == 0x4B0000 && gisshan.camera_y_fixed == 0x1C0000 && gisshan.camera_offset_y == 142));
    const BossCameraDefaults gaist = BossCameraDefaultsForEncounter(35u);
    CHECK((gaist.camera_x_fixed == 0x220000 && gaist.camera_y_fixed == 0x748000 && gaist.camera_offset_y == 96));
    const BossCameraDefaults ammonite = BossCameraDefaultsForEncounter(38u);
    CHECK((ammonite.camera_offset_y == 180 && !ammonite.preserve_camera));
    const BossCameraDefaults sample2 = BossCameraDefaultsForEncounter(40u);
    CHECK((sample2.camera_x_fixed == 0x050000 && sample2.camera_y_fixed == 0x140000));
    const BossCameraDefaults sample4 = BossCameraDefaultsForEncounter(42u);
    CHECK((sample4.camera_x_fixed == 0x218000 && sample4.camera_y_fixed == 0x070000));
    CHECK(BossCameraDefaultsForEncounter(8u).preserve_camera);  // #4 Torast
    CHECK(BossCameraDefaultsForEncounter(31u).preserve_camera); // #19 Garr
    CHECK(BossCameraDefaultsForEncounter(36u).preserve_camera); // #24 Angler
}

TEST_CASE("RuntimeLifecycleRegistry scales beyond 16 entries and ResetRestoredOrderingTables is safe") {
    RuntimeLifecycleRegistry reg;
    static constexpr std::array<StrView, 20> kNames{{
        "e0",  "e1",  "e2",  "e3",  "e4",  "e5",  "e6",  "e7",  "e8",  "e9",
        "e10", "e11", "e12", "e13", "e14", "e15", "e16", "e17", "e18", "e19",
    }};
    for (StrView name : kNames) {
        CHECK(reg.Register(name, {}));
    }
    CHECK(reg.Count() == 20u);
    reg.Unregister("e10");
    CHECK(reg.Count() == 19u);
    reg.Clear();
    CHECK(reg.Count() == 0u);

    ResetRestoredOrderingTables();
    RebuildRestoredScenePackets();
    CHECK(true);
}

TEST_CASE("EnhancementPolicy gates vanilla and granular enhanced domains cleanly") {
    CHECK(kVanillaPolicy.IsVanilla());
    CHECK_FALSE(kEnhancedPolicy.IsVanilla());
    CHECK(EnhancementPolicyForMode(true) == kVanillaPolicy);
    CHECK(EnhancementPolicyForMode(false) == kEnhancedPolicy);

    HookSystem::ResetAll();
    HookSystem::SetReplacedUiScreensMask(1u << static_cast<u32>(UiScreenId::FieldHud));

    // Disable only document UI overlay and i18n while keeping extended limits enabled.
    EnhancementPolicy selective = kEnhancedPolicy;
    selective.rmlui_overlay = false;
    selective.i18n = false;
    CHECK_FALSE(selective.IsVanilla());
    HookSystem::SetEnhancementPolicy(selective);
    CHECK(HookSystem::Policy() == selective);
    CHECK_FALSE(HookSystem::IsVanillaMode());
    CHECK_FALSE(HookSystem::ShouldSuppressUiScreen(UiScreenId::FieldHud));
    CHECK(ActiveTextI18nBridge().IsVanillaMode());
    CHECK(HookSystem::Caps::Get("hp", 999) > 999);

    // Disable extended limits and mod hooks -> strict retail cap preserved.
    selective.extended_limits = false;
    selective.mod_hooks = false;
    HookSystem::SetEnhancementPolicy(selective);
    CHECK(HookSystem::Caps::Get("hp", 999) == 999);

    // Strict vanilla policy disables every enhancement simultaneously.
    HookSystem::SetEnhancementPolicy(kVanillaPolicy);
    CHECK(HookSystem::IsVanillaMode());
    CHECK_FALSE(HookSystem::ShouldSuppressUiScreen(UiScreenId::FieldHud));
    CHECK(ActiveTextI18nBridge().IsVanillaMode());
    CHECK(HookSystem::Caps::Get("hp", 999) == 999);

    // DecompGameHost propagates EnhancementPolicy as single source of truth.
    DecompGameHost host;
    CHECK(host.Init(nullptr));
    host.SetEnhancementPolicy(kVanillaPolicy);
    CHECK(host.IsVanillaMode());
    CHECK(host.Policy() == kVanillaPolicy);
    CHECK_FALSE(ActiveSpriteCompositionRegistry().IsEnabled());
    CHECK(HookSystem::IsVanillaMode());

    host.SetEnhancementPolicy(kEnhancedPolicy);
    CHECK_FALSE(host.IsVanillaMode());
    CHECK(host.Policy() == kEnhancedPolicy);
    CHECK(ActiveSpriteCompositionRegistry().IsEnabled());
    CHECK_FALSE(HookSystem::IsVanillaMode());
    CHECK_FALSE(ActiveTextI18nBridge().IsVanillaMode());

    HookSystem::ResetAll();
    HookSystem::SetEnhancementPolicy(kEnhancedPolicy);
}

TEST_CASE("SceneTransitionController Query() validates preconditions with zero state mutation before Execute()") {
    SceneTransitionController ctrl;
    const WorldState before = ReadWorldState();

    const auto check_rejected = [&](const SceneTransitionRequest& req, TransitionRejectReason expected) {
        const TransitionQueryResult q = ctrl.Query(req);
        CHECK_FALSE(q.allowed);
        CHECK(q.reason == expected);
        CHECK_FALSE(TransitionRejectReasonName(q.reason).empty());
        const TransitionQueryResult ex = ctrl.Execute(req);
        CHECK_FALSE(ex.allowed);
        CHECK(ex.reason == expected);
        CHECK(ctrl.Pending().kind == TransitionKind::None);
        CHECK(ctrl.Pending().ticks_remaining == 0);
    };

    check_rejected(SceneTransitionRequest{.kind = TransitionKind::None}, TransitionRejectReason::InvalidKind);
    check_rejected(SceneTransitionRequest{.kind = TransitionKind::Warp, .area_id = kMaxAreaCount},
                   TransitionRejectReason::InvalidArea);
    check_rejected(SceneTransitionRequest{.kind = TransitionKind::EnterBattle, .encounter_id = 0u},
                   TransitionRejectReason::InvalidEncounter);
    check_rejected(SceneTransitionRequest{.kind = TransitionKind::EnterBoss, .boss_index = kAuthenticBossCount},
                   TransitionRejectReason::InvalidBossIndex);
    check_rejected(SceneTransitionRequest{.kind = TransitionKind::SpellSandbox, .encounter_id = 36u, .spell_id = 0u},
                   TransitionRejectReason::InvalidSpell);
    check_rejected(
        SceneTransitionRequest{
            .kind = TransitionKind::SpellSandbox, .encounter_id = 36u, .spell_id = 105u, .caster_id = 99},
        TransitionRejectReason::InvalidCaster);
    check_rejected(SceneTransitionRequest{.kind = TransitionKind::EnterBoss,
                                          .boss_index = 0u,
                                          .require_enhanced_policy = true,
                                          .policy = kVanillaPolicy},
                   TransitionRejectReason::BlockedByVanillaPolicy);

    // Valid arguments while decomp is not in Game_UpdateMain fail with InvalidMode and zero mutation.
    check_rejected(SceneTransitionRequest{.kind = TransitionKind::Warp, .area_id = 24u},
                   TransitionRejectReason::InvalidMode);
    check_rejected(SceneTransitionRequest{.kind = TransitionKind::EnterBoss, .boss_index = 5u},
                   TransitionRejectReason::InvalidMode);
    check_rejected(SceneTransitionRequest{.kind = TransitionKind::SpellSandbox, .encounter_id = 36u, .spell_id = 105u},
                   TransitionRejectReason::InvalidMode);

    const WorldState after = ReadWorldState();
    CHECK(after.game_mode == before.game_mode);
    CHECK(after.area_id == before.area_id);
    CHECK(after.encounter == before.encounter);
}

TEST_CASE("Widescreen, culling ring, cloud depth, and wide-boss HUD callbacks track EnhancementPolicy") {
    DecompGameHost host;
    REQUIRE(host.Init(nullptr));

    // Enhanced 16:9 widescreen expands viewport bounds, terrain culling ring, cloud depth, and item rollback fix.
    host.SetEnhancementPolicy(kEnhancedPolicy);
    CHECK(Port_ViewportLeft() < 0);
    CHECK(Port_ViewportRight() > psx::kRetailViewportWidth);
    CHECK(Port_RingInset(10) < 10);
    CHECK(Port_WorldMapCloudDepth(42, 0) == 42);
    CHECK(Port_HookFix(kHookFixItemRollback) == 1);

    // Strict vanilla mode preserves exact 4:3 bounds, unmodified culling ring, fog-cue clouds, and retail HUD layout.
    host.SetEnhancementPolicy(kVanillaPolicy);
    CHECK(Port_ViewportLeft() == 0);
    CHECK(Port_ViewportRight() == psx::kRetailViewportWidth);
    CHECK(Port_RingInset(10) == 10);
    CHECK(Port_WorldMapCloudDepth(42, 0) == 0);
    CHECK(Port_HookFix(kHookFixItemRollback) == 0);

    i32 enemy_x = 12;
    i32 enemy_y = 34;
    Port_FixedEnemyCard(&enemy_x, &enemy_y);
    CHECK(enemy_x == 12);
    CHECK(enemy_y == 34);
    i16 px = 10;
    i16 py = 200;
    i16 lx = 0;
    i16 ly = 0;
    CHECK(Port_WrapPartyPanel(&px, &py, &lx, &ly) == 0);
    CHECK(px == 10);
    CHECK(py == 200);

    // Enhanced 4:3 viewport (no extra horizontal columns) keeps 0..320 viewport while expanding diagonal guard ring.
    host.SetEnhancementPolicy(kEnhancedPolicy);
    psx::SetWidescreenVisibleExtraCols(0);
    psx::SetWidescreenHostExtraCols(0);
    CHECK(Port_ViewportLeft() == 0);
    CHECK(Port_ViewportRight() == psx::kRetailViewportWidth);
    CHECK(Port_RingInset(10) == 8);
    CHECK(Port_WorldMapCloudDepth(42, 0) == 42);
}

TEST_CASE("TextI18nBridge stays in PS1 320x240 virtual coordinates after UiRmlBridge::SetViewportSize") {
    HookSystem::ResetAll();
    HookSystem::SetEnhancementPolicy(kEnhancedPolicy);

    ::core::i18n::LocalizationCatalog catalog;
    REQUIRE(catalog
                .RegisterLocaleToml(::core::i18n::LocaleId::Parse("ja").value(),
                                    "version = 1\n[game.text.0.1.24]\n0 = \"Translated Dialogue Line\"\n")
                .has_value());
    REQUIRE(catalog.SetActiveLocaleTag("ja"));

    struct DrawTextSpy {
        u32 calls = 0u;
        u32 viewport_w = 0u;
        u32 viewport_h = 0u;
        f32 x = 0.0f;
        f32 y = 0.0f;
        sdk::ScissorRect clip{};
    } spy{};

    sdk::UIServiceTable ui{};
    ui.abi_version = sdk::kContractABIVersion;
    ui.struct_size = sizeof(sdk::UIServiceTable);
    ui.get_replaced_ui_screens_mask = [](void*) -> u32 { return 0u; };
    ui.draw_text = [](void* h, const sdk::UiTextDraw* desc) -> bool {
        if (h == nullptr || desc == nullptr) return false;
        auto* s = static_cast<DrawTextSpy*>(h);
        ++s->calls;
        s->viewport_w = desc->viewport_w;
        s->viewport_h = desc->viewport_h;
        s->x = desc->x;
        s->y = desc->y;
        s->clip = desc->clip;
        return true;
    };

    sdk::HostServiceTable services{};
    services.abi_version = sdk::kContractABIVersion;
    services.struct_size = sizeof(sdk::HostServiceTable);
    services.capability_flags = sdk::kServiceCapUI;
    services.host = &spy;
    services.ui = &ui;
    services.active_locale = "ja";

    auto& text_bridge = ActiveTextI18nBridge();
    text_bridge.SetViewportSize(TextI18nBridge::kDefaultViewportRight, TextI18nBridge::kDefaultViewportBottom);
    text_bridge.Attach(&catalog, false);
    text_bridge.SetGlyphDrawCallback(nullptr, nullptr);
    text_bridge.BindServices(&services);

    UiRmlBridge ui_bridge;
    ui_bridge.Attach(&catalog, false);
    ui_bridge.SetViewportSize(1280u, 720u);

    CHECK(text_bridge.ViewportWidth() == 320);
    CHECK(text_bridge.ViewportHeight() == 240);

    const std::array<u8, 4> src{0x10u, 0x20u, 0x30u, 0x40u};
    text_bridge.Observe(src.data(), 0, 1, 0, 24);
    CHECK(text_bridge.ShouldWrap(src.data(), 260, 180, 24, 0));
    REQUIRE(text_bridge.Draw(src.data(), 24, 180, 0x41, 0, 0, 0));
    CHECK(spy.calls == 1u);
    CHECK(spy.viewport_w == 320u);
    CHECK(spy.viewport_h == 240u);
    CHECK(spy.x == doctest::Approx(24.0f));
    CHECK(spy.y == doctest::Approx(180.0f));
    CHECK((spy.clip.x == 0 && spy.clip.y == 0 && spy.clip.w == 320 && spy.clip.h == 240 && spy.clip.enabled));

    text_bridge.Attach(nullptr, false);
    text_bridge.BindServices(nullptr);
    HookSystem::ResetAll();
}

TEST_CASE("UiRmlBridge preserves host-opened screens, gates native UI suppression, and recognizes all 35 bosses") {
    HookSystem::ResetAll();
    HookSystem::SetEnhancementPolicy(kEnhancedPolicy);

    // Native PS1 UI layer suppression is gated strictly to BattleHud when enhanced.
    CHECK(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::BattleHud)));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::Dialogue)));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::CampMenu)));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::Shop)));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::Fishing)));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::FairyVillage)));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::SaveBrowser)));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::Settings)));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::Title)));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::FieldHud)));
    HookSystem::SetVanillaMode(true);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::BattleHud)));
    HookSystem::SetEnhancementPolicy(kEnhancedPolicy);

    struct UiSpy {
        u32 mask = 0u;
        std::vector<Str> shown;
        std::vector<Str> hidden;
        bool boss_active = false;
        Str settings_resolution;
    } spy{};

    sdk::UIServiceTable ui{};
    ui.abi_version = sdk::kContractABIVersion;
    ui.struct_size = sizeof(sdk::UIServiceTable);
    ui.show_screen = [](void* h, const char* id) -> bool {
        if (h == nullptr || id == nullptr) return false;
        static_cast<UiSpy*>(h)->shown.emplace_back(id);
        return true;
    };
    ui.hide_screen = [](void* h, const char* id) -> bool {
        if (h == nullptr || id == nullptr) return false;
        static_cast<UiSpy*>(h)->hidden.emplace_back(id);
        return true;
    };
    ui.set_value = [](void* h, const char* key, const sdk::UIValue* val) -> bool {
        if (h == nullptr || key == nullptr || val == nullptr) return false;
        auto* s = static_cast<UiSpy*>(h);
        if (StrView{key} == "battle.boss.active" && val->kind == sdk::kUIBool) s->boss_active = val->flag;
        if (StrView{key} == "settings.resolution" && val->kind == sdk::kUIText && val->text != nullptr) {
            s->settings_resolution.assign(val->text);
        }
        return true;
    };
    ui.get_replaced_ui_screens_mask = [](void* h) -> u32 { return static_cast<UiSpy*>(h)->mask; };

    sdk::HostServiceTable services{};
    services.abi_version = sdk::kContractABIVersion;
    services.struct_size = sizeof(sdk::HostServiceTable);
    services.capability_flags = sdk::kServiceCapUI;
    services.host = &spy;
    services.ui = &ui;

    UiRmlBridge bridge;
    bridge.Attach(nullptr, false);
    bridge.SetViewportSize(1280u, 720u);

    // Tick 1: initial sync with no host screens.
    bridge.PushFrameBindings(&services, WorldState{}, 1.0);
    // Tick 2-3: host opens settings_and_mods, save_browser, and title_screen -> mask changes.
    spy.mask = (1u << static_cast<u32>(UiScreenId::Settings)) | (1u << static_cast<u32>(UiScreenId::SaveBrowser)) |
               (1u << static_cast<u32>(UiScreenId::Title));
    bridge.PushFrameBindings(&services, WorldState{}, 2.0);
    bridge.PushFrameBindings(&services, WorldState{}, 3.0);

    for (const Str& hid : spy.hidden) {
        CHECK(hid != "settings_and_mods");
        CHECK(hid != "save_browser");
        CHECK(hid != "title_screen");
    }
    CHECK(spy.settings_resolution == "1280x720");

    // Canonical 35-boss encounter recognition including Myria (55) and Dragon Lord (52).
    const auto canonical_bosses = CanonicalBossEncounterIds();
    REQUIRE(canonical_bosses.size() == kAuthenticBossCount);
    CHECK(IsBossEncounterId(55u));
    CHECK(IsBossEncounterId(52u));

    spy.mask = 1u << static_cast<u32>(UiScreenId::BattleHud);
    WorldState battle_world{};
    battle_world.has_battle = true;
    battle_world.enemy_count = 1u;
    battle_world.enemies[0] = {.slot = 0u, .type = 1u, .hp = 1000u, .max_hp = 2000u};
    for (const u16 boss_id : canonical_bosses) {
        CHECK(IsBossEncounterId(boss_id));
        battle_world.encounter = boss_id;
        bridge.PushFrameBindings(&services, battle_world, 10.0);
        CHECK(spy.boss_active);
    }

    constexpr std::array<u32, 8> kNonBossEncounters{{0u, 3u, 5u, 6u, 11u, 26u, 53u, 99u}};
    for (const u32 enc : kNonBossEncounters) {
        CHECK_FALSE(IsBossEncounterId(enc));
        battle_world.encounter = enc;
        bridge.PushFrameBindings(&services, battle_world, 11.0);
        CHECK_FALSE(spy.boss_active);
    }

    ActiveTextI18nBridge().BindServices(nullptr);
    HookSystem::ResetAll();
}

TEST_CASE("Rejected LoadDecompSnapshot and VideoBridge::RestoreScene leave live state untouched") {
    ResetExtendedState();
    ActiveExtendedState().UpsertEntity("snap.other", "party").stats.hp = 999;
    ActiveExtendedState().SetInventoryCount(77u, 1);

    std::vector<::core::byte> valid_unbooted_snap;
    REQUIRE(
        SaveDecompSnapshot(ModuleSaveState{.booted = false, .vanilla = false, .tick_count = 50u}, valid_unbooted_snap));

    // Restore sentinel state into ActiveExtendedState() before testing rejected loads.
    ResetExtendedState();
    ActiveExtendedState().UpsertEntity("sentinel.live", "party").stats.hp = 4321;
    ActiveExtendedState().SetInventoryCount(77u, 9);

    auto check_sentinel_intact = []() {
        const ExtendedEntity* live = ActiveExtendedState().FindEntity("sentinel.live");
        REQUIRE(live != nullptr);
        CHECK(live->stats.hp == 4321);
        CHECK(ActiveExtendedState().GetInventoryCount(77u) == 9);
        CHECK(ActiveExtendedState().FindEntity("snap.other") == nullptr);
    };

    // 1. Bad META fingerprint leaves ActiveExtendedState() untouched.
    const std::array<u8, 4> meta_tag{'M', 'E', 'T', 'A'};
    const auto* raw = reinterpret_cast<const u8*>(valid_unbooted_snap.data());
    const auto meta_it = std::search(raw, raw + valid_unbooted_snap.size(), meta_tag.begin(), meta_tag.end());
    REQUIRE(meta_it != raw + valid_unbooted_snap.size());
    std::vector<::core::byte> bad_meta = valid_unbooted_snap;
    bad_meta[static_cast<usize>(meta_it - raw) + 12u + 8u] ^= ::core::byte{0x01};
    bool unbooted = false;
    u64 out_ticks = 777u;
    CHECK_FALSE(LoadDecompSnapshot(bad_meta, ModuleLoadTarget{.booted = &unbooted, .out_tick_count = &out_ticks}));
    CHECK(out_ticks == 777u);
    check_sentinel_intact();

    // 2. Booted load with missing CORO chunk (valid META + valid EXTD) leaves ActiveExtendedState() untouched.
    bool booted = true;
    CHECK_FALSE(
        LoadDecompSnapshot(valid_unbooted_snap, ModuleLoadTarget{.booted = &booted, .out_tick_count = &out_ticks}));
    CHECK(out_ticks == 777u);
    check_sentinel_intact();

    // 3. Corrupt IMGS chunk with count > catalog.size() rejects cleanly before reserving or mutating EXTD.
    const std::span<const u8> inner_raw{raw + 24u, valid_unbooted_snap.size() - 24u};
    psx::SnapshotReader inner_reader;
    REQUIRE(psx::SnapshotReader::Open(inner_raw, inner_reader) == psx::SnapshotError::Ok);
    const auto meta_chunk = inner_reader.FindChunk(psx::kChunkMeta);
    const auto ext_chunk = inner_reader.FindChunk(psx::MakeChunkID('E', 'X', 'T', 'D'));
    REQUIRE((meta_chunk.has_value() && ext_chunk.has_value()));

    psx::SnapshotWriter corrupt_writer(50u, 0u);
    REQUIRE(corrupt_writer.AddChunk(psx::kChunkMeta, meta_chunk->data) == psx::SnapshotError::Ok);
    REQUIRE(corrupt_writer.AddChunk(psx::MakeChunkID('E', 'X', 'T', 'D'), ext_chunk->data) == psx::SnapshotError::Ok);
    const psx::ResumeSites dummy_sites{};
    REQUIRE(corrupt_writer.AddChunk(psx::kChunkCoros, dummy_sites) == psx::SnapshotError::Ok);
    std::vector<u8> bad_imgs;
    AppendU32Le(bad_imgs, 0xFFFFFFFFu);
    REQUIRE(corrupt_writer.AddChunk(psx::kChunkImages, bad_imgs) == psx::SnapshotError::Ok);
    const std::vector<u8> corrupt_inner = corrupt_writer.Finish();

    std::vector<u8> corrupt_outer;
    AppendU32Le(corrupt_outer, 0x4244434Du); // "BDCM"
    AppendU32Le(corrupt_outer, 1u);
    AppendU32Le(corrupt_outer, 50u);
    AppendU32Le(corrupt_outer, 0u);
    AppendU32Le(corrupt_outer, 0u);
    AppendU32Le(corrupt_outer, static_cast<u32>(corrupt_inner.size()));
    corrupt_outer.insert(corrupt_outer.end(), corrupt_inner.begin(), corrupt_inner.end());
    const std::span<const ::core::byte> corrupt_span{reinterpret_cast<const ::core::byte*>(corrupt_outer.data()),
                                                     corrupt_outer.size()};
    OverlayRegistry overlays;
    CHECK_FALSE(LoadDecompSnapshot(
        corrupt_span, ModuleLoadTarget{.booted = &booted, .overlays = &overlays, .out_tick_count = &out_ticks}));
    CHECK(out_ticks == 777u);
    check_sentinel_intact();

    // 4. VideoBridge::RestoreScene rejects corrupt or truncated VBP1 payloads without mutating LastFieldEnvironment.
    VideoBridge video;
    FieldEnvironment original_env{};
    original_env.area_id = 24u;
    original_env.frame = 123u;
    video.SetSceneLayer(psx::SceneLayer::World, original_env);

    FieldEnvironment bad_env{};
    bad_env.area_id = 99u;
    bad_env.frame = 999u;
    std::vector<u8> bad_vbp1(sizeof(FieldEnvironment), 0u);
    std::memcpy(bad_vbp1.data(), &bad_env, sizeof(FieldEnvironment));
    AppendU32Le(bad_vbp1, 0xDEADBEEFu); // invalid magic
    video.RestoreScene(bad_vbp1);
    CHECK((video.LastFieldEnvironment().area_id == 24u && video.LastFieldEnvironment().frame == 123u));

    std::vector<u8> trunc_vbp1(sizeof(FieldEnvironment), 0u);
    std::memcpy(trunc_vbp1.data(), &bad_env, sizeof(FieldEnvironment));
    AppendU32Le(trunc_vbp1, 0x56425031u); // "VBP1"
    AppendU32Le(trunc_vbp1, 100u);        // claims 100 vertices but truncates immediately
    video.RestoreScene(trunc_vbp1);
    CHECK((video.LastFieldEnvironment().area_id == 24u && video.LastFieldEnvironment().frame == 123u));

    ResetExtendedState();
}

TEST_CASE("VramTextureCache bounds resident slots with LRU eviction and reuses texture IDs") {
    VramTextureCache default_cache;
    CHECK(default_cache.MaxSlots() == VramTextureCache::kMaxCacheSlots);
    CHECK(default_cache.MaxSlots() == 2048u);

    struct UploadSpy {
        u32 count = 0u;
        u64 last_tex_id = 0u;
    } spy{};

    sdk::RenderServiceTable render{};
    render.abi_version = sdk::kContractABIVersion;
    render.struct_size = sizeof(sdk::RenderServiceTable);
    render.upload_texture = [](void* h, const sdk::TextureUpload* tex) -> bool {
        if (h == nullptr || tex == nullptr) return false;
        auto* s = static_cast<UploadSpy*>(h);
        ++s->count;
        s->last_tex_id = tex->id;
        return true;
    };

    sdk::HostServiceTable services{};
    services.abi_version = sdk::kContractABIVersion;
    services.struct_size = sizeof(sdk::HostServiceTable);
    services.capability_flags = sdk::kServiceCapRender;
    services.host = &spy;
    services.render = &render;

    constexpr usize kSmallCap = 4u;
    VramTextureCache cache{kSmallCap};
    CHECK(cache.MaxSlots() == kSmallCap);

    // Fill all 4 slots across frames 1..4.
    for (u16 tp = 0u; tp < kSmallCap; ++tp) {
        const auto slot = cache.ResolveTexture(services, tp, 0u, psx::GPURegisters::kDefaultWindow,
                                               StpMaskMode::AllOpaque, {}, static_cast<u64>(tp) + 1u);
        REQUIRE(slot.has_value());
        CHECK(slot->tex_id == kPsxTexIdBase + tp);
    }
    CHECK((cache.Size() == kSmallCap && cache.Uploads() == 4u && cache.Evictions() == 0u));

    // Refresh slot 0 on frame 5 so slot 1 becomes the least recently used.
    const auto hit0 =
        cache.ResolveTexture(services, 0u, 0u, psx::GPURegisters::kDefaultWindow, StpMaskMode::AllOpaque, {}, 5u);
    REQUIRE(hit0.has_value());
    CHECK((hit0->tex_id == kPsxTexIdBase && cache.Hits() == 1u && cache.Uploads() == 4u && cache.Evictions() == 0u));

    // Insert key 4 on frame 6 -> evicts LRU slot 1 and reuses its texture ID.
    const auto slot4 =
        cache.ResolveTexture(services, 4u, 0u, psx::GPURegisters::kDefaultWindow, StpMaskMode::AllOpaque, {}, 6u);
    REQUIRE(slot4.has_value());
    CHECK(slot4->tex_id == kPsxTexIdBase + 1u);
    CHECK((cache.Size() == kSmallCap && cache.Uploads() == 5u && cache.Evictions() == 1u));

    // Slot 0 remains hot and hits without eviction.
    const auto hit0_again =
        cache.ResolveTexture(services, 0u, 0u, psx::GPURegisters::kDefaultWindow, StpMaskMode::AllOpaque, {}, 7u);
    REQUIRE(hit0_again.has_value());
    CHECK((hit0_again->tex_id == kPsxTexIdBase && cache.Hits() == 2u && cache.Evictions() == 1u));

    // Exceed cap repeatedly: slot count and GPU texture IDs remain strictly bounded.
    for (u16 k = 5u; k < 25u; ++k) {
        const auto res =
            cache.ResolveTexture(services, static_cast<u16>(k & 0x0Fu), k, psx::GPURegisters::kDefaultWindow,
                                 StpMaskMode::AllOpaque, {}, static_cast<u64>(k) + 10u);
        REQUIRE(res.has_value());
        CHECK(cache.Size() == kSmallCap);
        CHECK(res->tex_id >= kPsxTexIdBase);
        CHECK(res->tex_id < kPsxTexIdBase + kSmallCap);
    }
    CHECK(cache.Evictions() == 21u);
}

TEST_CASE("UiActionRouter routes all pilot screen actions, respects vanilla bypass, and gates native UI readiness") {
    HookSystem::ResetAll();
    HookSystem::SetEnhancementPolicy(kEnhancedPolicy);

    UiActionRouter router;
    auto make_event = [](StrView action_id, i64 val = 0) {
        return sdk::UiActionEvent{
            .action_type = 0u,
            .screen_id = 0u,
            .element_hash = ::core::Fnv1a64Str(action_id),
            .value_i64 = val,
        };
    };

    // Title -> New Game pulses confirm.
    router.HandleAction(make_event("title.new_game"));
    CHECK((router.ConsumeSyntheticInputMask() & sdk::kInputConfirm) != 0u);
    CHECK((router.ConsumeSyntheticInputMask() & sdk::kInputConfirm) != 0u);
    CHECK(router.ConsumeSyntheticInputMask() == 0u);

    // Field -> Open Camp pulses AuxNorth.
    router.HandleAction(make_event("field.open_camp"));
    CHECK((router.ConsumeSyntheticInputMask() & sdk::kInputAuxNorth) != 0u);
    (void)router.ConsumeSyntheticInputMask();

    // Dialogue -> Choice select updates index and pulses confirm.
    router.HandleAction(make_event("dialogue.choice_select", 2));
    CHECK(router.State().dialogue_choice_index == 2);
    CHECK((router.ConsumeSyntheticInputMask() & sdk::kInputConfirm) != 0u);
    (void)router.ConsumeSyntheticInputMask();

    // Camp -> Tab switch and item category state.
    router.HandleAction(make_event("camp.tab_skill"));
    CHECK(router.State().camp_active_tab == "Skill");
    router.HandleAction(make_event("camp.item_cat_2"));
    CHECK(router.State().camp_item_category == 2u);

    // Battle -> Gene command updates phase and queues Left then Confirm.
    router.HandleAction(make_event("battle.cmd_gene"));
    CHECK(router.State().battle_command_phase == "gene");
    CHECK((router.ConsumeSyntheticInputMask() & sdk::kInputLeft) != 0u);
    CHECK((router.ConsumeSyntheticInputMask() & sdk::kInputConfirm) != 0u);
    (void)router.ConsumeSyntheticInputMask();

    // Vanilla mode suppresses all synthetic pulses.
    router.SetVanillaMode(true);
    router.HandleAction(make_event("title.new_game"));
    CHECK(router.ConsumeSyntheticInputMask() == 0u);

    // Readiness-gated native UI suppression: CampMenu and Dialogue only suppress once live bindings are ready.
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::CampMenu)));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::Dialogue)));
    HookSystem::SetScreenReplacementReady(UiScreenId::CampMenu, true);
    HookSystem::SetScreenReplacementReady(UiScreenId::Dialogue, true);
    CHECK(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::CampMenu)));
    CHECK(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::Dialogue)));
    // Unported screens (Shop) remain unsuppressed even if marked ready.
    HookSystem::SetScreenReplacementReady(UiScreenId::Shop, true);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(1u << static_cast<u32>(UiScreenId::Shop)));

    // TextI18nBridge message byte decoder handles ASCII + BOF3 punctuation.
    const std::array<u8, 12> msg{'H', 'e', 'l', 'l', 'o', 0x3Cu, 0x20u, 'R', 'y', 'u', 0x5Du, 0x00u};
    CHECK(TextI18nBridge::DecodeBof3MessageBytes(msg.data(), msg.size()) == "Hello, Ryu!");

    // Party portrait_src binds real disc-extracted portrait textures instead of placeholder tags.
    struct PortraitSpy {
        Str p0_src;
        Str p1_src;
    } pspy{};
    sdk::UIServiceTable pui{};
    pui.abi_version = sdk::kContractABIVersion;
    pui.struct_size = sizeof(sdk::UIServiceTable);
    pui.get_replaced_ui_screens_mask = [](void*) -> u32 { return 1u << static_cast<u32>(UiScreenId::BattleHud); };
    pui.set_value = [](void* h, const char* key, const sdk::UIValue* val) -> bool {
        if (h == nullptr || key == nullptr || val == nullptr || val->kind != sdk::kUIText || val->text == nullptr) {
            return true;
        }
        auto* s = static_cast<PortraitSpy*>(h);
        if (StrView{key} == "party[0].portrait_src") s->p0_src.assign(val->text);
        if (StrView{key} == "party[1].portrait_src") s->p1_src.assign(val->text);
        return true;
    };
    sdk::HostServiceTable psvc{};
    psvc.abi_version = sdk::kContractABIVersion;
    psvc.struct_size = sizeof(sdk::HostServiceTable);
    psvc.capability_flags = sdk::kServiceCapUI;
    psvc.host = &pspy;
    psvc.ui = &pui;

    UiRmlBridge pbridge;
    pbridge.Attach(nullptr, false);
    WorldState pw{};
    pw.party_count = 2u;
    pw.party[0] = {.id = 2u, .level = 20u, .hp = 999u, .max_hp = 999u, .ap = 994u, .max_ap = 999u}; // Garr
    pw.party[1] = {.id = 0u, .level = 20u, .hp = 850u, .max_hp = 900u, .ap = 120u, .max_ap = 150u}; // Ryu
    pbridge.PushFrameBindings(&psvc, pw, 42.0);
    CHECK(pspy.p0_src == "game://ui/portrait_garr.png");
    CHECK(pspy.p1_src == "game://ui/portrait_ryu.png");

    HookSystem::ResetAll();
}

TEST_CASE("UiRmlBridge consolidates boss HP without duplicate roster bars and localizes battle chrome for ja") {
    HookSystem::ResetAll();
    HookSystem::SetEnhancementPolicy(kEnhancedPolicy);

    ::core::i18n::LocalizationCatalog catalog;
    REQUIRE(catalog
                .RegisterLocaleToml(::core::i18n::LocaleId::Parse("ja").value(),
                                    "version = 1\nlanguage = \"ja\"\n"
                                    "[ui.battle]\nphase = \"フェーズ\"\ndragon_genes = \"ドラゴン変身\"\n"
                                    "[ui.battle.cmd]\nattack = \"こうげき\"\nability = \"とくぎ\"\n"
                                    "item = \"アイテム\"\ngene = \"ジーン\"\ndefend = \"ぼうぎょ\"\n")
                .has_value());
    // Partial mod override supplies only enemy/character names and must not shadow base ui.* labels.
    REQUIRE(
        catalog
            .ApplyLocalToml("version = 1\n[game.enemy]\n105 = \"アングラー\"\n[game.character]\n2 = \"ガーランド\"\n")
            .has_value());
    REQUIRE(catalog.SetActiveLocaleTag("ja"));

    struct BattleSpy {
        bool boss_active = false;
        i64 boss_index = -1;
        i64 enemies_size = -1;
        i64 enemy0_index = -1;
        Str boss_name;
        Str p0_name;
        Str p0_portrait;
        Str lbl_phase;
        Str lbl_attack;
        Str lbl_ability;
        Str lbl_item;
        Str lbl_gene;
        Str lbl_defend;
        Str lbl_genes;
    } spy{};

    sdk::UIServiceTable ui{};
    ui.abi_version = sdk::kContractABIVersion;
    ui.struct_size = sizeof(sdk::UIServiceTable);
    ui.get_replaced_ui_screens_mask = [](void*) -> u32 { return 1u << static_cast<u32>(UiScreenId::BattleHud); };
    ui.set_value = [](void* h, const char* key, const sdk::UIValue* val) -> bool {
        if (h == nullptr || key == nullptr || val == nullptr) return true;
        auto* s = static_cast<BattleSpy*>(h);
        const StrView k{key};
        if (val->kind == sdk::kUIBool && k == "battle.boss.active") s->boss_active = val->flag;
        if (val->kind == sdk::kUIInt) {
            if (k == "battle.boss.index") s->boss_index = val->integer;
            if (k == "battle.enemies.size") s->enemies_size = val->integer;
            if (k == "battle.enemies[0].index") s->enemy0_index = val->integer;
        }
        if (val->kind == sdk::kUIText && val->text != nullptr) {
            if (k == "battle.boss.name") s->boss_name.assign(val->text);
            if (k == "party[0].name") s->p0_name.assign(val->text);
            if (k == "party[0].portrait_src") s->p0_portrait.assign(val->text);
            if (k == "battle.label.phase") s->lbl_phase.assign(val->text);
            if (k == "battle.label.attack") s->lbl_attack.assign(val->text);
            if (k == "battle.label.ability") s->lbl_ability.assign(val->text);
            if (k == "battle.label.item") s->lbl_item.assign(val->text);
            if (k == "battle.label.gene") s->lbl_gene.assign(val->text);
            if (k == "battle.label.defend") s->lbl_defend.assign(val->text);
            if (k == "battle.label.dragon_genes") s->lbl_genes.assign(val->text);
        }
        return true;
    };

    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = sizeof(sdk::HostServiceTable);
    svc.capability_flags = sdk::kServiceCapUI;
    svc.host = &spy;
    svc.ui = &ui;
    svc.active_locale = "ja";

    UiRmlBridge bridge;
    bridge.Attach(&catalog, false);

    // 1. Solo boss fight (Angler): consolidated into battle.boss.* with battle.enemies.size == 0.
    WorldState solo{};
    solo.has_battle = true;
    solo.encounter = 36u; // Canonical boss encounter (Angler)
    solo.party_count = 1u;
    solo.party[0] = {.id = 2u, .level = 30u, .hp = 999u, .max_hp = 999u, .ap = 994u, .max_ap = 999u};
    solo.enemy_count = 1u;
    solo.enemies[0] = {.slot = 0u, .type = 105u, .hp = 9999u, .max_hp = 9999u};
    bridge.PushFrameBindings(&svc, solo, 12.0);

    CHECK(spy.boss_active);
    CHECK(spy.boss_index == 0);
    CHECK(spy.enemies_size == 0);
    CHECK(spy.boss_name == "アングラー");
    CHECK(spy.p0_name == "ガーランド");
    CHECK(spy.p0_portrait == "game://ui/portrait_garr.png");
    CHECK(spy.lbl_phase == "フェーズ");
    CHECK(spy.lbl_attack == "こうげき");
    CHECK(spy.lbl_ability == "とくぎ");
    CHECK(spy.lbl_item == "アイテム");
    CHECK(spy.lbl_gene == "ジーン");
    CHECK(spy.lbl_defend == "ぼうぎょ");
    CHECK(spy.lbl_genes == "ドラゴン変身");

    // 2. Boss + add fight: boss stays in battle.boss.* (index 0) and only the add appears in battle.enemies[0] (index
    // 1).
    WorldState with_add = solo;
    with_add.enemy_count = 2u;
    with_add.enemies[1] = {.slot = 1u, .type = 12u, .hp = 300u, .max_hp = 300u};
    bridge.PushFrameBindings(&svc, with_add, 13.0);

    CHECK(spy.boss_active);
    CHECK(spy.boss_index == 0);
    CHECK(spy.enemies_size == 1);
    CHECK(spy.enemy0_index == 1);

    ActiveTextI18nBridge().BindServices(nullptr);
    HookSystem::ResetAll();
}

TEST_CASE("Lighting follows the active zone and retains the arena palette through a cast") {
    FieldEnvironment field{};
    CHECK(ResolveBiomeLightingProfile(field).family == BiomeFamily::Conservative);
    for (const auto area : {AREA_ID_ANGEL_TOWER_UPPER, AREA_ID_ANGEL_TOWER_LOWER, AREA_ID_ANGEL_TOWER_GARR_FIGHT}) {
        field.light_atlas = FieldLightAtlas(area, field.region);
        const auto tower = ResolveBiomeLightingProfile(field);
        CHECK((tower.family == BiomeFamily::AngelTower && tower.interior));
    }
    CHECK(FieldLightAtlas(AREA_ID_ANGEL_TOWER_OUTSIDE, SceneOutdoor) == SceneAtlasCommon);
    field.light_atlas = SceneAtlasTidal;
    field.region = SceneMine;
    const auto cave = ResolveBiomeLightingProfile(field);
    CHECK((cave.family == BiomeFamily::TidalCave && cave.interior));
    field.region = SceneWater;
    const auto shore = ResolveBiomeLightingProfile(field);
    CHECK((shore.family == BiomeFamily::CoastalWater && !shore.interior));
    field.region = SceneOutdoorBattle;
    field.light_atlas = SceneAtlasCommon;
    const auto arena = ResolveBiomeLightingProfile(field);
    CHECK((!arena.interior && arena.phase == 2u && arena.sun_min_z >= 0.24f));
    field.battle_visual_flags = SceneBattleVisSpellActive | SceneBattleVisBoss;
    const auto cast = ResolveBiomeLightingProfile(field);
    CHECK((cast.phase == 3u && cast.family == arena.family && cast.sun_elevation == arena.sun_elevation));
    field.region = SceneBattle;
    field.light_atlas = SceneAtlasWhelp;
    const auto mine = ResolveBiomeLightingProfile(field);
    CHECK((mine.interior && mine.family == BiomeFamily::DaunaMine && mine.weather_intensity == 0.0f));
}

TEST_CASE("Boss 19 Angel Tower Garr field actor selection prefers authentic Garr over cutscene dragon") {
    const u16 saved_area = g_GameArea.area_id;
    AreaActorDef* const saved_defs = g_SceneActorDefs;
    const u8 saved_def_count = g_AreaSceneRecordCount;
    std::array<Actor, 4> saved_actors{};
    for (usize i = 0u; i < saved_actors.size(); ++i) saved_actors[i] = g_Actors[i];

    std::array<AreaActorDef, 2> defs{};
    defs[0].id = 0x01AAu; // Cutscene teal dragon
    defs[0].texture_page = 4u;
    defs[0].texture_v = 16u;
    defs[0].texture_mode = 0u;
    defs[0].script_section = 1u;
    defs[0].clut_select = 3u;

    defs[1].id = 0x0184u; // Authentic Angel Tower Garr
    defs[1].texture_page = 6u;
    defs[1].texture_v = 32u;
    defs[1].texture_mode = 0u;
    defs[1].script_section = 2u;
    defs[1].clut_select = 5u;

    s8 dummy_table = 1;
    g_GameArea.area_id = AREA_ID_ANGEL_TOWER_GARR_FIGHT;
    g_SceneActorDefs = defs.data();
    g_AreaSceneRecordCount = static_cast<u8>(defs.size());
    for (usize i = 0u; i < 4u; ++i) g_Actors[i] = {};

    // Place cutscene teal dragon right in front of the party at (37, 65) and Garr farther away at (37, 70).
    g_Actors[0].header.flags = ACTOR_FLAG_IN_USE;
    g_Actors[0].range_54.table = &dummy_table;
    g_Actors[0].pos.x.fixed = 37 << 16;
    g_Actors[0].pos.y.fixed = 65 << 16;
    g_Actors[0].sheet_page = defs[0].texture_page;
    g_Actors[0].sheet_row = defs[0].texture_v;
    g_Actors[0].palette_8bit = defs[0].texture_mode;
    g_Actors[0].script_section = defs[0].script_section;
    g_Actors[0].clut_select = static_cast<u8>(defs[0].clut_select);

    g_Actors[1].header.flags = ACTOR_FLAG_IN_USE;
    g_Actors[1].range_54.table = &dummy_table;
    g_Actors[1].pos.x.fixed = 37 << 16;
    g_Actors[1].pos.y.fixed = 70 << 16;
    g_Actors[1].sheet_page = defs[1].texture_page;
    g_Actors[1].sheet_row = defs[1].texture_v;
    g_Actors[1].palette_8bit = defs[1].texture_mode;
    g_Actors[1].script_section = defs[1].script_section;
    g_Actors[1].clut_select = static_cast<u8>(defs[1].clut_select);

    CHECK(FindNearestAuthenticFieldBossActor(37 << 16, 62 << 16, 0, 2, 31u) == 1);

    // If only the cutscene dragon is present in g_Actors, reject it (-1) so StageBossActors spawns 0x0184 instead.
    g_Actors[1].header.flags = 0u;
    CHECK(FindNearestAuthenticFieldBossActor(37 << 16, 62 << 16, 0, 2, 31u) == -1);

    // Restore global decomp state.
    g_GameArea.area_id = saved_area;
    g_SceneActorDefs = saved_defs;
    g_AreaSceneRecordCount = saved_def_count;
    for (usize i = 0u; i < saved_actors.size(); ++i) g_Actors[i] = saved_actors[i];
}

TEST_CASE("bof3_game Luau API exposes zenny, add_zenny, unlock_gene, enroll_master, and full parity") {
    const SaveData saved_save = g_SaveData;
    HookSystem::ResetAll();
    ResetExtendedState();
    g_SaveData = {};
    g_SaveData.zenny = 250u;
    g_SaveData.party.order[PARTY_ORDER_FIELD][0] = CHAR_ID_RYU_YOUNG;
    g_SaveData.characters[CHAR_INDEX_RYU].level = 12u;
    g_SaveData.characters[CHAR_INDEX_NINA].level = 10u;

    sim::SimRuntime runtime;
    auto& rules = runtime.Rules();
    bof3::core::RegisterLuauRulePipelines(rules);
    sim::LuauHost luau{runtime};
    RegisterBof3GameLuauApi(luau);
    BindModHost({.luau = &luau, .rules = &rules, .vanilla = false});

    std::array<sim::ModScriptSet, 1> mods{};
    mods[0].mod_id = "bof3_game_api_test";
    mods[0].control_luau = R"(
        local start_z = bof3_game.zenny()
        assert(start_z == 250)
        local after_add = bof3_game.add_zenny(500)
        assert(after_add == 750)
        local after_sub = bof3_game.add_zenny(-1000)
        assert(after_sub == 0)
        assert(bof3_game.add_zenny(1234) == 1234)

        assert(bof3_game.unlock_gene("flame") == true)
        assert(bof3_game.unlock_gene("Infinity", 0) == true)
        assert(bof3_game.unlock_gene("not_a_gene") == false)
        assert(bof3_game.unlock_gene("frost", 99) == false)

        assert(bof3_game.enroll_master("bunyan") == true)
        assert(bof3_game.enroll_master("Mygas", 1) == true)
        assert(bof3_game.enroll_master("nobody") == false)
        assert(bof3_game.enroll_master("fahl", 99) == false)

        assert(bof3_game.set_limit("zenny", 5000000) == true)
        assert(bof3_game.get_limit("zenny", 999999) == 5000000)
        assert(bof3_game.set_enemy_scale(10, 1.5, 1.2, 1.0, 2.0, 2.0) == true)
        assert(bof3_game.queue_enemy_spawn(10, 1, 4, 5) == 1)
        assert(bof3_game.clear_enemy_scales() == true)
        assert(bof3_game.hook_count() > 0)
    )";
    REQUIRE(luau.RunStage1Data(mods).has_value());
    const auto stage2_res = luau.RunStage2Control(mods);
    REQUIRE_MESSAGE(stage2_res.has_value(), stage2_res.error());

    CHECK(g_SaveData.zenny == 1234u);
    CHECK((g_SaveData.found_genes & (1u << GENE_FLAME)) != 0u);
    CHECK((g_SaveData.found_genes & (1u << GENE_INFINITY)) != 0u);
    CHECK((g_SaveData.found_genes & (1u << GENE_FROST)) == 0u);
    CHECK(g_SaveData.characters[CHAR_INDEX_RYU].master_id == MASTER_BUNYAN);
    CHECK(g_SaveData.characters[CHAR_INDEX_RYU].master_level == 12u);
    CHECK(g_SaveData.characters[CHAR_INDEX_NINA].master_id == MASTER_MYGAS);
    CHECK(g_SaveData.characters[CHAR_INDEX_NINA].master_level == 10u);
    CHECK((g_SaveData.masters_met[0] & (1u << MASTER_BUNYAN)) != 0u);
    CHECK((g_SaveData.masters_apprenticed[0] & (1u << MASTER_MYGAS)) != 0u);

    // Strict vanilla mode blocks state mutation.
    BindModHost({.luau = &luau, .rules = &rules, .vanilla = true});
    mods[0].control_luau = R"(
        assert(bof3_game.add_zenny(999) == 1234)
        assert(bof3_game.unlock_gene("thunder") == false)
        assert(bof3_game.enroll_master("fahl") == false)
    )";
    const auto van_res = luau.RunStage2Control(mods);
    REQUIRE_MESSAGE(van_res.has_value(), van_res.error());
    CHECK(g_SaveData.zenny == 1234u);
    CHECK((g_SaveData.found_genes & (1u << GENE_THUNDER)) == 0u);

    ClearModHost();
    ResetExtendedState();
    HookSystem::ResetAll();
    g_SaveData = saved_save;
}

[[nodiscard]] std::filesystem::path FindRepoRootFromCwd() {
    std::error_code ec;
    auto dir = std::filesystem::current_path(ec);
    for (int depth = 0; depth < 8 && !dir.empty(); ++depth) {
        if (std::filesystem::is_regular_file(dir / "games/bof3/packs/catalog.toml", ec)) {
            return dir;
        }
        const auto parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    return {};
}

[[nodiscard]] Str ReadTextFile(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

TEST_CASE("Orthogonal composable packs execute deterministically in live Luau RulePipelines") {
    const auto repo = FindRepoRootFromCwd();
    REQUIRE_FALSE(repo.empty());

    const auto read_control = [&](StrView pack_dir) {
        const auto script_path = repo / "games/bof3/packs" / pack_dir / "scripts/control.luau";
        REQUIRE(std::filesystem::is_regular_file(script_path));
        return ReadTextFile(script_path);
    };

    // 1. Compose orthogonal modern packs (world_tier + true_hit_2rn + drop_pity + turn_regen).
    {
        sim::SimRuntime runtime;
        auto& rules = runtime.Rules();
        bof3::core::RegisterLuauRulePipelines(rules);
        sim::LuauHost luau{runtime};

        std::array<sim::ModScriptSet, 4> mods{};
        mods[0].mod_id = "bof3.world_tier";
        mods[0].control_luau = read_control("world_tier");
        mods[1].mod_id = "bof3.true_hit_2rn";
        mods[1].control_luau = read_control("true_hit_2rn");
        mods[2].mod_id = "bof3.drop_pity";
        mods[2].control_luau = read_control("drop_pity");
        mods[3].mod_id = "bof3.turn_regen";
        mods[3].control_luau = read_control("turn_regen");
        REQUIRE(luau.RunStage1Data(mods).has_value());
        const auto res = luau.RunStage2Control(mods);
        REQUIRE_MESSAGE(res.has_value(), res.error());

        // 2RN True Hit smoothing: 80% -> 92.2%, 20% -> 8.2%.
        const auto hit_high = bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"battle.hit"}, 80.0);
        const auto hit_low = bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"battle.hit"}, 20.0);
        CHECK(std::abs(hit_high.value - 92.2) < 0.01);
        CHECK(std::abs(hit_low.value - 8.2) < 0.01);

        // Drop pity: 10/20 misses adds +50%, 19/20 guarantees 100%.
        const std::array<std::pair<StrView, double>, 2> pity_mid{{{"misses", 10.0}, {"ceiling", 20.0}}};
        const std::array<std::pair<StrView, double>, 2> pity_cap{{{"misses", 19.0}, {"ceiling", 20.0}}};
        CHECK(
            std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"battle.drop_pity"}, 12.5, {}, pity_mid).value -
                     62.5) < 0.01);
        CHECK(
            std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"battle.drop_pity"}, 5.0, {}, pity_cap).value -
                     100.0) < 0.01);

        // Per-turn regen: 2% of 500 max_pool adds +10.
        const std::array<std::pair<StrView, double>, 2> regen_params{{{"max_pool", 500.0}, {"regen_pct", 2.0}}};
        CHECK(std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"battle.turn_regen"}, 100.0, {}, regen_params)
                           .value -
                       110.0) < 0.01);

        // World Tier enemy scaling: -10% base at tier 0, *1.10^2 at tier 2.
        const std::array<std::pair<StrView, double>, 1> wt0{{{"world_tier", 0.0}}};
        const std::array<std::pair<StrView, double>, 1> wt2{{{"world_tier", 2.0}}};
        CHECK(std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"battle.enemy_stat"}, 100.0, {}, wt0).value -
                       90.0) < 0.01);
        CHECK(std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"battle.enemy_stat"}, 100.0, {}, wt2).value -
                       109.0) < 0.01);

        // Party hazard mitigation: -10% when favored_party > 0.
        const std::array<std::pair<StrView, double>, 1> party_haz{{{"favored_party", 1.0}}};
        CHECK(std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"battle.hazard_damage"}, 100.0, {}, party_haz)
                           .value -
                       90.0) < 0.01);

        // Uncapped by default when vanilla_caps is not loaded.
        CHECK(std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"bof3.stat_clamp_hp"}, 2500.0).value -
                       2500.0) < 0.01);
    }

    // 2. Compose vanilla_caps with orthogonal QoL packs (true_hit_2rn + drop_pity).
    {
        sim::SimRuntime runtime;
        auto& rules = runtime.Rules();
        bof3::core::RegisterLuauRulePipelines(rules);
        sim::LuauHost luau{runtime};

        std::array<sim::ModScriptSet, 3> mods{};
        mods[0].mod_id = "bof3.vanilla_caps";
        mods[0].control_luau = read_control("vanilla_caps");
        mods[1].mod_id = "bof3.true_hit_2rn";
        mods[1].control_luau = read_control("true_hit_2rn");
        mods[2].mod_id = "bof3.drop_pity";
        mods[2].control_luau = read_control("drop_pity");
        REQUIRE(luau.RunStage1Data(mods).has_value());
        const auto res = luau.RunStage2Control(mods);
        REQUIRE_MESSAGE(res.has_value(), res.error());

        CHECK(std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"bof3.stat_clamp_hp"}, 2500.0).value -
                       999.0) < 0.01);
        CHECK(std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"bof3.zenny_limit"}, 50000000.0).value -
                       9999999.0) < 0.01);
        CHECK(std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"bof3.party_limit"}, 6.0).value - 3.0) <
              0.01);
        CHECK(std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"battle.hit"}, 80.0).value - 92.2) < 0.01);
    }

    // 3. Deterministic manifest dependency ordering & explicit conflict rejection via io::PlanPackages.
    const auto parse_pkg = [&](StrView pack_dir) {
        const auto path = repo / "games/bof3/packs" / pack_dir / "pack.toml";
        REQUIRE(std::filesystem::is_regular_file(path));
        const auto toml = ::core::toml::ParseText(ReadTextFile(path));
        REQUIRE_MESSAGE(toml.has_value(), toml.error());
        const auto* pack_sec = toml->GetTable("pack");
        REQUIRE(pack_sec != nullptr);
        ::io::Package pkg{};
        pkg.id = Str(pack_sec->find("id")->AsString().value_or(""));
        pkg.version = ::io::Version{1, 0, 0};
        if (const auto* after = pack_sec->find("load_after"); after != nullptr && after->AsArray() != nullptr) {
            for (const auto& item : *after->AsArray()) {
                if (auto s = item.AsString()) pkg.after.emplace_back(*s);
            }
        }
        if (const auto* conf = pack_sec->find("conflicts"); conf != nullptr && conf->AsArray() != nullptr) {
            for (const auto& item : *conf->AsArray()) {
                if (auto s = item.AsString()) pkg.conflicts.emplace_back(*s);
            }
        }
        if (const auto* deps = toml->GetTable("dependencies"); deps != nullptr) {
            for (const auto& [k, v] : deps->entries) {
                (void)v;
                pkg.depends.push_back(::io::Dependency{.id = k, .minimum = ::io::Version{1, 0, 0}});
            }
        }
        return pkg;
    };

    const auto p_base = parse_pkg("base");
    const auto p_vcaps = parse_pkg("vanilla_caps");
    const auto p_wt = parse_pkg("world_tier");
    const auto p_2rn = parse_pkg("true_hit_2rn");
    const auto p_pity = parse_pkg("drop_pity");
    const auto p_regen = parse_pkg("turn_regen");
    const auto p_preset = parse_pkg("modern_preset");

    // Modern preset resolves deterministically with base first and modern_preset last.
    {
        const std::vector<::io::Package> set{p_preset, p_regen, p_pity, p_2rn, p_wt, p_base};
        const auto plan = ::io::PlanPackages(set);
        REQUIRE(plan.has_value());
        REQUIRE(plan->size() == 6u);
        CHECK(plan->front().id == "bof3.base");
        CHECK(plan->back().id == "bof3.modern_preset");
    }

    // Orthogonal QoL packs compose cleanly with vanilla_caps.
    {
        const std::vector<::io::Package> set{p_regen, p_pity, p_2rn, p_vcaps, p_base};
        const auto plan = ::io::PlanPackages(set);
        REQUIRE(plan.has_value());
        REQUIRE(plan->size() == 5u);
        CHECK(plan->front().id == "bof3.base");
    }

    // Explicit conflicts: vanilla_caps + world_tier and vanilla_caps + modern_preset are rejected.
    {
        const std::vector<::io::Package> set{p_base, p_vcaps, p_wt};
        const auto plan = ::io::PlanPackages(set);
        REQUIRE_FALSE(plan.has_value());
        CHECK(plan.error().what == ::io::PackageProblem::Kind::Conflict);
    }
    {
        const std::vector<::io::Package> set{p_base, p_vcaps, p_wt, p_2rn, p_pity, p_regen, p_preset};
        const auto plan = ::io::PlanPackages(set);
        REQUIRE_FALSE(plan.has_value());
        CHECK(plan.error().what == ::io::PackageProblem::Kind::Conflict);
    }
}

TEST_CASE("Canonical bof3-decomp encounter_table.json matches all 35 BossHomeAreas and 55 scripted encounters") {
    const auto repo = FindRepoRootFromCwd();
    REQUIRE_FALSE(repo.empty());

    const auto table_path = repo / "third_party/bof3-decomp/exports/encounter_table.json";
    REQUIRE(std::filesystem::is_regular_file(table_path));

    const auto parsed = ::core::json::ParseText(ReadTextFile(table_path));
    REQUIRE_MESSAGE(parsed.has_value(), parsed.error());
    const auto* encounters_val = parsed->find("encounters");
    REQUIRE(encounters_val != nullptr);
    const auto* encounters = encounters_val->AsArray();
    REQUIRE(encounters != nullptr);
    CHECK(encounters->size() == 55u);

    u32 verified_bosses = 0u;
    for (const auto& enc : *encounters) {
        const auto* id_v = enc.find("id");
        const auto* area_obj = enc.find("field_area");
        const auto* arena_obj = enc.find("battle_arena");
        REQUIRE(id_v != nullptr);
        REQUIRE(area_obj != nullptr);
        REQUIRE(arena_obj != nullptr);

        const u32 enc_id = static_cast<u32>(id_v->AsU64().value_or(0u));
        const u32 area_id = static_cast<u32>(area_obj->find("area_id")->AsU64().value_or(0u));
        const i32 cam_off_y = static_cast<i32>(arena_obj->find("camera_offset_y")->AsI64().value_or(0));
        CHECK(enc_id >= 1u);
        CHECK(enc_id <= 55u);
        CHECK(area_id < kMaxAreaCount);

        const auto* boss_idx_v = enc.find("boss_index");
        if (boss_idx_v != nullptr && !boss_idx_v->IsNull()) {
            const u32 boss_idx = static_cast<u32>(boss_idx_v->AsU64().value_or(999u));
            CHECK(BossEncounterForIndex(boss_idx) == enc_id);
            CHECK(BossHomeAreaForEncounter(enc_id) == area_id);
            CHECK(BossCameraDefaultsForEncounter(enc_id).camera_offset_y == cam_off_y);
            ++verified_bosses;
        }
    }
    CHECK(verified_bosses == 35u);
}

TEST_CASE("Zstd cooked payload and OBCK v2 BLAKE3 cache compress smaller than raw and round-trip losslessly") {
    // 1. Zstd codec compresses cooked asset payloads smaller than raw and round-trips losslessly.
    std::vector<::core::byte> payload(16384u);
    for (usize i = 0u; i < payload.size(); ++i) {
        payload[i] = static_cast<::core::byte>((i / 16u) & 0xFFu);
    }

    const auto zstd_payload = ::io::ZstdCompress(::core::ByteSpan{payload});
    REQUIRE(zstd_payload.has_value());
    CHECK(zstd_payload->size() < payload.size());
    const auto inflated_payload = ::io::ZstdDecompress(::core::ByteSpan{*zstd_payload}, payload.size() * 2u);
    REQUIRE(inflated_payload.has_value());
    CHECK(*inflated_payload == payload);

    // 2. OBCK v2 BLAKE3 cook cache compresses smaller than raw OBCK and round-trips both compressed and raw forms.
    struct TestExtractor final : ::core::cook::IGameAssetExtractor {
        std::vector<::core::byte> data;
        [[nodiscard]] StrView ExtractorId() const noexcept override { return "test.zstd.cook"; }
        [[nodiscard]] StrView PipelineVersion() const noexcept override { return "1"; }
        [[nodiscard]] ::core::Expected<Str, Str> ComputeSourceFingerprint() const override { return Str{"fp-zstd-1"}; }
        [[nodiscard]] ::core::Expected<void, Str> ExtractAssets(const AssetCallback& on_asset,
                                                                const ProgressCallback&) const override {
            ::core::cook::RawExtractedAsset asset{};
            asset.virtual_path = "textures/chrysm.bin";
            asset.kind = ::core::cook::AssetKind::Texture2D;
            asset.source_hash = "src-1";
            asset.mime_or_format = "bin";
            asset.raw_bytes = data;
            return on_asset(std::move(asset));
        }
    };

    TestExtractor ext;
    ext.data = payload;
    ::core::cook::StartupAssetCooker cooker;
    const auto run = cooker.RunStartupCook(ext);
    REQUIRE_MESSAGE(run.has_value(), run.error());
    CHECK(run->cooked_count == 1u);

    const auto raw_obck = cooker.SerializeCacheIndexBinary();
    const auto zstd_obck = cooker.SerializeCacheIndexBinaryCompressed();
    CHECK(zstd_obck.size() < raw_obck.size());

    // Compressed load restores exact bytes and warm-boot fast path.
    ::core::cook::StartupAssetCooker restored_zstd;
    const auto loaded_zstd = restored_zstd.LoadCacheIndexBinary(zstd_obck);
    REQUIRE_MESSAGE(loaded_zstd.has_value(), loaded_zstd.error());
    const auto warm = restored_zstd.RunStartupCook(ext);
    REQUIRE_MESSAGE(warm.has_value(), warm.error());
    CHECK(warm->warm_boot_fast_path);
    auto mount = restored_zstd.BuildReadOnlyMount();
    REQUIRE(mount != nullptr);
    const auto f = mount->Open("legacy-cooked/textures/chrysm.bin");
    REQUIRE(f.has_value());
    std::vector<::core::byte> cooked_read(payload.size());
    REQUIRE((*f)->ReadAt(0u, cooked_read).has_value());
    CHECK(cooked_read == payload);

    // Backward-compatible raw OBCK load still succeeds, while corrupted Zstd frames fail cleanly.
    ::core::cook::StartupAssetCooker restored_raw;
    REQUIRE(restored_raw.LoadCacheIndexBinary(raw_obck).has_value());
    auto corrupt_zstd = zstd_obck;
    corrupt_zstd.back() ^= ::core::byte{0xFFu};
    CHECK_FALSE(restored_raw.LoadCacheIndexBinary(corrupt_zstd).has_value());
}

TEST_CASE("bof3/bridge MapInputMaskToPsxWireMask covers all PS1 inputs, action/leader, and right stick") {
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputUp) == psx::detail::kUp);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputDown) == psx::detail::kDown);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputLeft) == psx::detail::kLeft);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputRight) == psx::detail::kRight);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputConfirm) == psx::detail::kCross);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputCancel) == psx::detail::kCircle);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputMenu) == psx::detail::kStart);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputAuxWest) == psx::detail::kSquare);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputAuxNorth) == psx::detail::kTriangle);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputPrevious) == psx::detail::kL1);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputNext) == psx::detail::kR1);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputLeftTrigger) == psx::detail::kL2);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputRightTrigger) == psx::detail::kR2);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputSelect) == psx::detail::kSelect);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputLeftStick) == psx::detail::kL3);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputRightStick) == psx::detail::kR3);

    // kInputAction maps to Square; kInputLeader maps to R2 without firing R2 when L2 is held.
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputAction) == psx::detail::kSquare);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputLeader) == psx::detail::kR2);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputLeftTrigger | sdk::kInputLeader) == psx::detail::kL2);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputRightTrigger | sdk::kInputLeader) == psx::detail::kR2);

    // Right Stick Left/Right maps to L1/R1 camera rotation; vertical or inside deadzone stays neutral.
    CHECK(MapInputMaskToPsxWireMask(0u, -0.75f, 0.1f) == psx::detail::kL1);
    CHECK(MapInputMaskToPsxWireMask(0u, 0.75f, -0.1f) == psx::detail::kR1);
    CHECK(MapInputMaskToPsxWireMask(0u, 0.2f, 0.0f) == 0u);
    CHECK(MapInputMaskToPsxWireMask(0u, 0.4f, 0.9f) == 0u);
}

TEST_CASE("bof3/bridge tailored aura catalog: distinct gestures, phase budgets and healthy idle") {
    const AuraSample idle_healthy = BuildTailoredAuraSample(TailoredAuraBuildInput{
        .instance = 1u,
        .owner = 0x100u,
        .scene_generation = 1u,
        .archetype = Bof3AuraArchetype::RyuAdult,
        .state = Bof3AuraState::None,
        .phase = Bof3AuraAnimPhase::Idle,
    });
    CHECK(idle_healthy.abi_version == kTailoredAuraAbiVersion);
    CHECK(idle_healthy.struct_size == 288u);
    CHECK(idle_healthy.layer[0].radiance[3] == 0.0f);
    CHECK(idle_healthy.layer[1].radiance[3] == 0.0f);

    // StatDown vs HolyVuln and Poison vs Regen have distinct geometry, motion, and palettes.
    const auto& stat_down = StateProfileFor(Bof3AuraState::StatDown);
    const auto& holy_vuln = StateProfileFor(Bof3AuraState::HolyVuln);
    CHECK(stat_down.motif != holy_vuln.motif);
    CHECK(stat_down.rgb24 != holy_vuln.rgb24);
    CHECK(stat_down.cycles_per_16s < 0.0f);
    CHECK(holy_vuln.cycles_per_16s > 0.0f);

    const auto& poison = StateProfileFor(Bof3AuraState::Poison);
    const auto& regen = StateProfileFor(Bof3AuraState::Regen);
    CHECK(poison.rgb24 == 0xCC79A7u);
    CHECK(regen.rgb24 == 0x009E73u);
    CHECK(poison.cycles_per_16s < 0.0f);
    CHECK(regen.cycles_per_16s > 0.0f);

    // Same Barrier on Adult Nina, Garr, and Peco yields distinct segments, normals, and guards.
    const auto make_barrier = [](Bof3AuraArchetype arch, u32 owner) {
        return BuildTailoredAuraSample(TailoredAuraBuildInput{
            .instance = owner,
            .owner = owner,
            .scene_generation = 2u,
            .archetype = arch,
            .state = Bof3AuraState::Barrier,
            .phase = Bof3AuraAnimPhase::Idle,
            .phase_progress = 0.25f,
            .time_sec = 1.0f,
        });
    };
    const AuraSample nina = make_barrier(Bof3AuraArchetype::NinaAdult, 1u);
    const AuraSample garr = make_barrier(Bof3AuraArchetype::Garr, 2u);
    const AuraSample peco = make_barrier(Bof3AuraArchetype::Peco, 3u);
    CHECK(nina.layer[0].radiance[3] > 0.0f);
    CHECK(garr.layer[0].radiance[3] > 0.0f);
    CHECK(peco.layer[0].radiance[3] > 0.0f);
    CHECK(nina.layer[0].segment[0] != garr.layer[0].segment[0]);
    CHECK(garr.layer[0].segment[1] != peco.layer[0].segment[1]);
    CHECK(nina.layer[0].shape[0] < 0.0f); // outer wing
    CHECK(garr.layer[0].shape[0] > 0.0f); // forward bracer

    // Pygmy uses the minimum supported reach.
    CHECK(ArchetypeFromDragonForm(DRAGON_FORM_TRUE_KAISER) == Bof3AuraArchetype::DragonTrueKaiser);
    CHECK(ArchetypeFromDragonForm(DRAGON_FORM_PYGMY) == Bof3AuraArchetype::DragonPygmy);
    CHECK(ArchetypeFromDragonForm(DRAGON_FORM_WHELP) == Bof3AuraArchetype::DragonWhelp);
    CHECK(ArchetypeFromDragonForm(255u) == Bof3AuraArchetype::Generic);
    CHECK(ResolveAuraAction(0u) == AuraAction::None);
    CHECK(ResolveAuraAction(127u) == AuraAction::None);
    CHECK(ResolveAuraAction(228u) == AuraAction::None);
    CHECK(ResolveAuraAction(86u) == AuraAction::Guard);
    CHECK(ResolveAuraAction(120u) == AuraAction::Breath);
    CHECK(ResolveAuraAction(150u) == AuraAction::Beam);
    const AuraSample pygmy = BuildTailoredAuraSample(TailoredAuraBuildInput{
        .instance = 4u,
        .owner = 4u,
        .archetype = Bof3AuraArchetype::DragonPygmy,
        .state = Bof3AuraState::Transform,
        .phase = Bof3AuraAnimPhase::ReleaseTransform,
        .phase_progress = 0.35f,
        .action = AuraAction::Transform,
    });
    CHECK(pygmy.layer[0].motion[3] == doctest::Approx(2.5f));

    AuraEventClock clock{};
    TailoredAuraBuildInput pose{.instance = 5u,
                                .owner = 5u,
                                .action_serial = 17u,
                                .archetype = Bof3AuraArchetype::Garr,
                                .state = Bof3AuraState::Barrier,
                                .phase = Bof3AuraAnimPhase::Anticipation,
                                .action = ResolveAuraAction(105u)};
    clock.Sample(pose, 100u);
    clock.Sample(pose, 105u);
    const auto winding = BuildTailoredAuraSample(pose);
    CHECK(winding.layer[0].motion[0] == static_cast<f32>(Bof3AuraMotif::ForgedBevel));
    pose.phase = Bof3AuraAnimPhase::ReleaseTransform;
    clock.Sample(pose, 110u);
    clock.Sample(pose, 112u);
    const auto bright_cast = BuildTailoredAuraSample(pose);
    CHECK(bright_cast.layer[0].motion[0] == static_cast<f32>(Bof3AuraMotif::Feather));
    CHECK(bright_cast.layer[0].radiance[3] > winding.layer[0].radiance[3]);
    clock.Sample(pose, 112u);
    const auto repeated = BuildTailoredAuraSample(pose);
    CHECK(std::ranges::equal(std::as_bytes(std::span{&bright_cast, 1u}), std::as_bytes(std::span{&repeated, 1u})));
    clock.Sample(pose, 115u);
    const auto tail = BuildTailoredAuraSample(pose);
    CHECK(tail.layer[0].radiance[3] < bright_cast.layer[0].radiance[3]);
    clock.Sample(pose, 115u);
    CHECK(BuildTailoredAuraSample(pose).layer[0].radiance[3] == tail.layer[0].radiance[3]);
    clock.Sample(pose, 150u);
    CHECK(BuildTailoredAuraSample(pose).layer[0].radiance[3] == 0.0f);
    CHECK(make_barrier(Bof3AuraArchetype::NinaAdult, 1u).layer[0].motion[0] != garr.layer[0].motion[0]);
    CHECK(peco.layer[0].motion[0] != garr.layer[0].motion[0]);
    CHECK(EvaluatePhaseGain(Bof3AuraAnimPhase::Idle, 0.70f) == 0.0f);
    // Secondary layer capped at <= 25% of shared budget when primary action peaks.
    CHECK(bright_cast.layer[1].radiance[3] <= bright_cast.limits[0] * kSecondaryBudgetShareMax + 1e-6f);
    // Settle phase ends at exact 0.0.
    CHECK(EvaluatePhaseGain(Bof3AuraAnimPhase::SettleDissipation, 1.0f) == 0.0f);
}

} // namespace
