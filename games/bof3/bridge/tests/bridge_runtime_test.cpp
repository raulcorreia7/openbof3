#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/cook/asset_pipeline.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/i18n/catalog.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>
#include <engine/sim/replay.hpp>
#include <engine/sim/runtime.hpp>

#include "bus/arena.h"
#include "bus/console.h"
#include "games/bof3/bridge/ext/emi_bridge.hpp"
#include "games/bof3/bridge/ext/enhancement_policy.hpp"
#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/ext/mod_hook_bridge.hpp"
#include "games/bof3/bridge/ext/sprite_composition.hpp"
#include "games/bof3/bridge/ext/text_i18n_bridge.hpp"
#include "games/bof3/bridge/ext/ui_bindings.hpp"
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
#include "gpu/precision.h"
#include "kernel/kernel.h"
#include "pad_bits.h"
#include "psyq/inline_c.h"
#include "psyq/libetc.h"
#include "state/snapshot.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/allocation_counter.hpp>
#include <fixtures/test_helpers.hpp>
#include <libapi.h>
#include <limits>
#include <sdk/contract.hpp>
#include <sdk/game_api.h>
#include <span>
#include <tuple>
#include <type_traits>
#include <vector>

extern "C" {
#include "area/area.h"
#include "area/map.h"
#include "audio/audio.h"
#include "battle/records.h"
#include "common/fixed.h"
#include "engine/area/collision/collision.h"
#include "engine/input/pad/pad.h"
#include "engine/state/mode/mode.h"
#include "game.h"
#include "game/ability.h"
#include "game/character.h"
#include "game/game.h"
#include "game/gene.h"
#include "game/state.h"
#include "gfx/prim.h"
#include "match/bss_aliases.h"
#include "menu/gameui.h"
#include "menu/save_data.h"
#include "overlays/menu/shop/00/shop_00.h"
#include "overlays/menu/start/08/start_08.h"
#include "slus/data.h"
#include "slus/exports.h"
#include "sys/actor.h"
#include "sys/cd.h"
#include "sys/sched.h"

#include <hooks/mods/ids.h>

extern POLY_FT4 (*AreaGetExtendedPrims(void))[GFX_BUFFER_COUNT] PSYQ_SYMBOL("Area_GetExtendedPrims");
extern u8 g_SaveSlotFirstStart PSYQ_SYMBOL("g_SaveSlotFirst__emi_etc_start_08");
extern u8 g_SaveSlotCountStart PSYQ_SYMBOL("g_SaveSlotCount__emi_etc_start_08");
extern SaveSlotRow g_SaveSlotsStart[SAVE_SLOT_ROW_COUNT] PSYQ_SYMBOL("g_SaveSlots__emi_etc_start_08");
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
    u32 mesh_draws = 0u;
    sdk::CameraView camera{};
    std::vector<std::array<float, 3>> positions;
    std::vector<sdk::VfxCue> cues;
    sdk::RenderServiceTable render{};
    sdk::HostServiceTable services{};

    StubRenderCapture() {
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
            s->camera = *c;
            return true;
        };
        render.set_environment = [](void*, const sdk::SceneEnvironment* env) { return env != nullptr; };
        render.draw_meshes = [](void* h, const sdk::MeshDraw* meshes, usize count) -> bool {
            auto& capture = *static_cast<StubRenderCapture*>(h);
            capture.mesh_draws += static_cast<u32>(count);
            for (const auto& mesh : std::span{meshes, count}) {
                for (const auto& vertex : std::span{mesh.vertices, mesh.vertex_count}) {
                    capture.positions.push_back({vertex.position.x, vertex.position.y, vertex.position.z});
                }
            }
            return true;
        };
        render.submit_vfx_cues = [](void* h, const sdk::VfxCue* cues, u32 count) -> bool {
            auto& capture = *static_cast<StubRenderCapture*>(h);
            if (count != 0u) capture.cues.assign(cues, cues + count);
            return true;
        };
        render.draw_sprites = [](void*, const sdk::SpriteDraw*, usize) { return true; };
        render.submit_draw_meta = [](void*, const sdk::DrawMeta*, usize) { return true; };
        services.abi_version = sdk::kContractABIVersion;
        services.struct_size = sizeof(sdk::HostServiceTable);
        services.capability_flags = sdk::kServiceCapRender;
        services.host = this;
        services.render = &render;
    }

    StubRenderCapture(const StubRenderCapture&) = delete;
    StubRenderCapture& operator=(const StubRenderCapture&) = delete;

    void Flush(VideoBridge& video, bool vanilla = false) { video.FlushToEngine(&services, 1280u, 720u, vanilla); }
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

    const std::array images{
        ProgramImage{.name = "emi/test/00",
                     .code_begin = entries[0].load_arg,
                     .code_end = entries[0].load_arg + entries[0].size},
        ProgramImage{.name = "emi/test/01",
                     .code_begin = entries[1].load_arg,
                     .code_end = entries[1].load_arg + entries[1].size},
    };
    OverlayRegistry overlays;
    overlays.Init(images, {});
    const fixtures::AllocationCounter activation;
    for (const auto& image : images) overlays.Activate(image);
    overlays.Activate(images.front());
    const auto allocations = activation.Finish();
    CHECK(allocations == 0u);
    CHECK(overlays.Installed().size() == images.size());
    overlays.ForgetOverlapping(images.front().code_begin, images.front().code_end);
    REQUIRE(overlays.Installed().size() == 1u);
    CHECK(overlays.Installed().front() == 1u);
    CHECK(overlays.WasActivated("emi/test/00"));
    CHECK(overlays.WasActivated("emi/test/01"));
    CHECK_FALSE(overlays.WasActivated("emi/test/missing"));
    overlays.ForgetAll();
    CHECK(overlays.Installed().empty());
    CHECK_FALSE(overlays.WasActivated("emi/test/00"));
    CHECK_FALSE(overlays.WasActivated("emi/test/01"));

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
    const auto damage_limit = [] { return Port_HookValue(HOOK_LIMIT_DAMAGE, Port_HookCap("damage", 9999)); };
    CHECK(Port_HookCap("damage", 9999) == 99999);
    CHECK(damage_limit() == std::numeric_limits<::core::i16>::max());
    HookSystem::Caps::Set("damage", 24000);
    CHECK(damage_limit() == 24000);
    HookSystem::SetVanillaMode(true);
    CHECK(damage_limit() == 9999);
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

    const ModHook* drop_hook = FindModHook(14);
    REQUIRE(drop_hook != nullptr);
    CHECK(StrView{drop_hook->api} == "battle.drop_chance");
    const ModHookRange range = ResolveModHookRange(*drop_hook, {});
    CHECK((range.low == 0 && range.high == 255));
    for (const auto find : {FindModHook, FindModFunc, FindModFix, FindModFeature}) CHECK(find(-1) == nullptr);

    sim::SimRuntime runtime;
    auto& rules = runtime.Rules();
    bof3::core::RegisterLuauRulePipelines(rules);
    sim::LuauHost luau{runtime};
    RegisterBof3GameLuauApi(luau);

    std::array<sim::ModScriptSet, 1> mods{};
    mods[0].mod_id = "bridge_test_mod";
    mods[0].control_luau = R"(
        bof3_game.set_limit("party", 5)
        bof3_game.set_limit("damage", 24000)
        rules.add("bof3.damage_limit", "adjust_damage", "after", 10, function(value, cancelled)
            return value - 200, cancelled
        end)
        game_hooks.on("limit.damage", function(v) return v + 4, false end, 5)
        game_hooks.on("limit.damage", function(v) return v / 2, true end, 10)
        game_hooks.on("battle.hit_hp", function() return 99999, true end)
        game_hooks.on("battle.hit_ap", function() return -99999, true end)
    )";
    REQUIRE(luau.RunStage1Data(mods).has_value());
    REQUIRE(luau.RunStage2Control(mods).has_value());

    const auto damage = [] { return Port_HookValue(HOOK_LIMIT_DAMAGE, Port_HookCap("damage", 9999)); };
    BindModHost({.luau = &luau, .rules = &rules, .vanilla = false});
    CHECK(DispatchModCap("hp", 999) == 99999);
    CHECK(DispatchModCap("party", 3) == 5);
    CHECK(ActiveExtendedState().Limits().max_party == 5);
    constexpr auto kMaxChange = std::numeric_limits<::core::i16>::max();
    CHECK(Port_HookValue(HOOK_HIT_HP, 1, 0) == kMaxChange);
    CHECK(Port_HookValue(HOOK_HIT_AP, 1, 0) == -kMaxChange);
    CHECK(damage() == 11902);
    REQUIRE(luau.EvalModChunk("bridge_test_mod", "update", R"(
        assert(bof3_game.get_limit("damage") == 11902)
        assert(bof3_game.set_limit("damage", 12000))
    )")
                .has_value());
    CHECK(damage() == 5902);

    BindModHost({.luau = &luau, .rules = &rules, .vanilla = true});
    CHECK(damage() == 9999);
    CHECK(DispatchModCap("hp", 999) == 999);
    CHECK(DispatchModCap("party", 3) == 3);

    ClearModHost();
    ResetExtendedState();
    HookSystem::ResetAll();
}

void CheckImportedDialogue(TextI18nBridge& bridge, const std::array<u8, 4>& src_a, const std::array<u8, 4>& src_b) {
    ::core::i18n::LocalizationCatalog menu;
    REQUIRE(menu.ApplyModToml("version = 1\n[ui]\nlabel = \"Menu\"\n").has_value());
    bridge.Attach(&menu);
    const fixtures::AllocationCounter untranslated;
    bridge.Observe(src_a.data(), HOOK_TEXT_DIALOGUE, 2, 0, 24);
    const auto untranslated_allocations = untranslated.Finish();
    CHECK(bridge.DialogueTranslation(src_a.data()).empty());
    CHECK(untranslated_allocations == 0u);
    REQUIRE(menu.ApplyModToml(R"(version = 1
[game.dialogue.area024]
0 = "Exemple{NEWLINE}ici{WAIT}{PAGE}Suite{END}"
1 = "Nom{INSERT:01}{END}"
)")
                .has_value());
    bridge.Observe(src_a.data(), HOOK_TEXT_DIALOGUE, 0, 0, 24);
    CHECK(bridge.MeasureAdvance(src_a.data(), 0, 0, 8) == 8);
    CHECK_FALSE(bridge.Draw(src_a.data(), 12, 24, 0x41, 0, 1, 2));
    CHECK(bridge.ImportedDialoguePage(src_a.data(), src_b.data(), false) == "Exemple\nici");
    CHECK(bridge.ImportedDialoguePage(src_b.data(), nullptr, true) == "Suite");
    bridge.Observe(src_a.data(), HOOK_TEXT_DIALOGUE, 0, 1, 24);
    CHECK(bridge.ImportedDialoguePage(src_a.data(), nullptr, true).empty());
    REQUIRE(menu.ApplyModToml("version = 1\n[game.text.0]\n0 = \"Restored\"\n").has_value());
    bridge.Observe(src_a.data(), HOOK_TEXT_DIALOGUE, 2, 0, 24);
    CHECK(bridge.DialogueTranslation(src_a.data()) == "Restored");
    REQUIRE(menu.ApplyModToml({}).has_value());
    bridge.Observe(src_a.data(), HOOK_TEXT_DIALOGUE, 2, 0, 24);
    CHECK(bridge.DialogueTranslation(src_a.data()).empty());
}

TEST_CASE("TextI18nBridge resolves area-specific and fallback keys, measures, wraps, draws, and obeys vanilla") {
    ::core::i18n::LocalizationCatalog catalog;
    REQUIRE(catalog
                .RegisterLocaleToml(::core::i18n::LocaleId::Parse("en").value(),
                                    "version = 1\n[game.text.1.2.24]\n0 = \"Dauna Mine Line\"\n[game.text.1.2]\n0 = "
                                    "\"Fallback Line\"\n[game.text.0.2]\n0 = \"Choice\"\n")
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

    CHECK(bridge.DialogueTranslation(src_a.data()).empty());
    bridge.Observe(src_a.data(), HOOK_TEXT_DIALOGUE, 2, 0, 24);
    CHECK(bridge.DialogueTranslation(src_a.data()) == "Choice");
    const fixtures::AllocationCounter cached;
    bridge.Observe(src_a.data(), HOOK_TEXT_DIALOGUE, 2, 0, 24);
    const auto advance = bridge.MeasureAdvance(nullptr, 0, 0, 8);
    const auto cached_allocations = cached.Finish();
    CHECK(advance > 8);
    CHECK(cached_allocations == 0u);

    bridge.SetVanillaMode(true);
    CHECK(bridge.ResolveTranslation({.family = 1, .group = 2, .slot = 0, .area = 24}).empty());
    CHECK(bridge.MeasureAdvance(src_a.data(), 0, 0, 8) == 8);
    CHECK_FALSE(bridge.ShouldWrap(src_a.data(), 80, 10, 8, 0));
    CHECK_FALSE(bridge.Draw(src_a.data(), 12, 24, 0x41, 0, 1, 2));

    CheckImportedDialogue(bridge, src_a, src_b);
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

void CheckWeatherMotion(VideoBridge& video, StubRenderCapture& cap) {
    FieldEnvironment field{};
    field.region = SceneDesert;
    field.cam_x = 24.0f;
    field.cam_y = -8.0f;
    field.cam_yaw = 0.6f;
    video.SetSceneLayer(psx::SceneLayer::World, field);
    cap.positions.clear();
    cap.Flush(video);
    REQUIRE(cap.cues.empty());
    REQUIRE_FALSE(cap.positions.empty());
    const auto positions = cap.positions;
    const auto camera = cap.camera;
    cap.positions.clear();
    cap.services.capability_flags |= sdk::kServiceCapWeatherMotion;
    cap.Flush(video);
    REQUIRE(cap.cues.size() == 1u);
    const auto& motion = cap.cues.front();
    CHECK(motion.kind == ENGINE_VFX_CUE_KIND_WEATHER_MOTION);
    CHECK((motion.x == field.cam_x && motion.y == field.cam_y && motion.z == field.cam_yaw));
    CHECK(motion.target_x == doctest::Approx(240.0f * 16.0f / 9.0f));
    CHECK(motion.target_y == 240.0f);
    CHECK((positions == cap.positions));
    const auto pose = [](const sdk::CameraView& view) {
        return std::tuple{view.target.x,   view.target.y,   view.target.z,   view.distance,     view.rotation.x,
                          view.rotation.y, view.rotation.z, view.rotation.w, view.focal_length, view.cut_epoch};
    };
    CHECK((pose(camera) == pose(cap.camera)));

    cap.cues.clear();
    cap.render.struct_size = offsetof(sdk::RenderServiceTable, submit_vfx_cues);
    cap.Flush(video);
    CHECK(cap.cues.empty());
    cap.render.struct_size = sizeof(cap.render);
    const auto restore_field =
        ::core::raii::ScopeExit{[mode = g_GameMode, flags = g_Game.flags, walk = g_Game.walk_flags] {
            g_GameMode = mode;
            g_Game.flags = flags;
            g_Game.walk_flags = walk;
        }};
    g_GameMode = GAME_MODE_FIELD;
    g_Game.flags = GAME_FLAG_SCRIPT_ACTIVE | GAME_FLAG_MENU_LOCK;
    g_Game.walk_flags = AREA_WALK_MENU_ACTIVE;
    field.area_id = g_GameArea.area_id;
    field.flags = SceneEnvFlagPaused;
    video.SetSceneLayer(psx::SceneLayer::World, field);
    cap.Flush(video);
    CHECK(cap.cues.empty());
    g_Game.walk_flags = 0u;
    cap.Flush(video);
    CHECK((cap.cues.size() == 1u && cap.cues.front().kind == ENGINE_VFX_CUE_KIND_WEATHER_MOTION));
    cap.cues.clear();
    field.flags = 0u;
    video.SetSceneLayer(psx::SceneLayer::World, field);
    video.ConfigureWidescreen(1280u, 720u, true);
    cap.Flush(video, true);
    CHECK((cap.camera_sets >= 2u && !cap.camera.allow_widescreen && cap.cues.empty()));
}

TEST_CASE("Field motion follows draw cadence and actor anchors across reordered terrain and changed poses") {
    FieldMotion motion;
    DisplayPageBuffer page;
    page.has_field_env = true;
    page.field_env = {.region = SceneMine, .frame = 10u, .area_id = 24u};
    page.sprite_metas.push_back({.anchor_x = 20});
    const auto draw = [&](u64 id, f32 x) {
        const auto first = static_cast<u32>(page.vertices.size());
        for (f32 dx : {0.0f, 4.0f, 8.0f}) page.vertices.push_back({.x = x + dx, .y = 12.0f});
        page.prims.push_back({.first_vertex = first,
                              .vertex_count = 3u,
                              .bucket = psx::DrawBucket::FieldScene,
                              .scene_layer = psx::SceneLayer::World,
                              .owner_name = id});
        page.dirty_since_present = true;
    };
    draw(17u, 32.0f);
    page.vertices.front().view_z = 1024.0f;
    page.vertices.front().sub_x = -0.5f;
    draw(1ull << 32u, 20.0f);
    auto& actor = page.prims.back();
    actor.owner_anchored = true;
    actor.sprite_meta_idx = 0u;
    actor.anchor_row = 16.0f;
    CHECK(&motion.Sample(page, {20u, 0.0}) == &page);

    ++page.field_env.frame;
    page.sprite_metas.front().anchor_x = 28;
    page.field_env.cam_x = 4.0f;
    page.vertices.front().view_z = 1040.0f;
    page.vertices.front().sub_x = 0.5f;
    actor.anchor_row = 20.0f;
    page.vertices[3].x = 30.0f;
    page.vertices[4].x = 37.0f;
    page.vertices[5].x = 40.0f;
    for (usize i = 0u; i < 3u; ++i) page.vertices[i].x += 4.0f;
    std::swap(page.prims[0], page.prims[1]);
    draw(17u, 90.0f);
    page.prims.back().bucket = psx::DrawBucket::GameUI;

    for (u64 phase = 0u; phase < 4u; ++phase) {
        const auto& sampled = motion.Sample(page, {22u + phase / 2u, phase % 2u == 0u ? 0.0 : 0.5});
        const f32 step = static_cast<f32>(phase);
        CHECK(sampled.vertices[0].x == 32.0f + step);
        CHECK(sampled.vertices[0].sub_x == -0.5f + 0.25f * step);
        CHECK(sampled.field_env.cam_x == step);
        CHECK(sampled.vertices.front().view_z == 1024.0f + 4.0f * step);
        CHECK(sampled.vertices[3].x == 22.0f + 2.0f * step);
        CHECK(sampled.vertices[4].x - sampled.vertices[3].x == 7.0f);
        CHECK(sampled.prims.front().anchor_row == 16.0f + step);
        CHECK(sampled.sprite_metas.front().motion_x == -8.0f + 2.0f * step);
        CHECK(sampled.vertices[6].x == 90.0f);
    }
    CHECK(page.vertices[0].x == 36.0f);
    CHECK(page.vertices[3].x == 30.0f);
    page.dirty_since_present = true;
    ++page.field_env.frame;
    ++page.field_env.area_id;
    CHECK(&motion.Sample(page, {24u, 0.0}) == &page);
    CHECK(&motion.Sample(page, {24u, 1.0}) == &page);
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

    StubRenderCapture cap{};
    video.ConfigureWidescreen(1280u, 720u, false);
    cap.Flush(video);
    CHECK((cap.camera_sets >= 1u && cap.camera.allow_widescreen && cap.texture_uploads >= 1u && cap.mesh_draws >= 1u));
    CheckWeatherMotion(video, cap);
}

TEST_CASE("Campaign startup rejects standalone cooked assets and incomplete discs but allows an empty host") {
    ::core::JobSystem jobs(1);
    io::AsyncVFS vfs{jobs};
    sim::SimRuntime world;
    sim::BindBridgeVfs(world.Bridge(), vfs);
    sim::GameHost host{world};
    const auto reject = [&](io::NamedBytes file) {
        const auto pack = io::MakeMemoryMount({std::move(file)});
        REQUIRE(pack);
        const auto id = vfs.AddMount(*pack);
        CHECK_FALSE(host.LoadStatic(&DecompGameHost::GetModuleApi));
        REQUIRE(vfs.RemoveMount(id));
    };
    reject({Str{bof3::kCookedHeaderPath}, {}});
    reject({"disc/unrelated.bin", {}});
    reject({"SLUS_004.22", {}});
    std::vector<::core::byte> exe(4096u);
    constexpr StrView kMagic = "PS-X EXE";
    std::memcpy(exe.data(), kMagic.data(), kMagic.size());
    reject({"disc/SLUS_004.22", std::move(exe)});
    REQUIRE(host.LoadStatic(&DecompGameHost::GetModuleApi));
    CHECK((host.ModuleApi()->flags & sdk::kModuleFlagDocumentUi) != 0u);
    Str mode;
    Str area;
    const fixtures::AllocationCounter playback;
    sim::QueryLiveReplayWorld(&host, world.Bridge(), mode, area);
    const auto allocations = playback.Finish();
    CHECK((mode == "Idle" && area == "area000"));
    CHECK(allocations == 0u);

    const auto query = host.ModuleApi()->query_domain_json;
    constexpr EngineStrView kWorld{"world", 5u};
    usize required = 0u;
    CHECK_FALSE(query(&host.Services(), kWorld, nullptr, 0u, &required));
    REQUIRE(required > 0u);
    Str json(required + 1u, '!');
    usize written = 0u;
    CHECK_FALSE(query(&host.Services(), kWorld, json.data(), required, &written));
    CHECK((written == required && json[required - 1u] == '\0' && json.back() == '!'));
    REQUIRE(query(&host.Services(), kWorld, json.data(), json.size(), &written));
    CHECK((written == required && json[required - 1u] == '}' && json.back() == '\0'));
}

constexpr usize kModuleEnvelopeBytes = 4u * sizeof(u32) + sizeof(u64);

psx::SnapshotReader ReadModuleArchive(::core::ByteSpan snapshot) {
    REQUIRE(snapshot.size() >= kModuleEnvelopeBytes);
    const auto payload = snapshot.subspan(kModuleEnvelopeBytes);
    psx::SnapshotReader reader;
    REQUIRE(psx::SnapshotReader::Open({reinterpret_cast<const u8*>(payload.data()), payload.size()}, reader) ==
            psx::SnapshotError::Ok);
    return reader;
}

void ChangeSnapshotBuild(std::vector<::core::byte>& snapshot) {
    // Repack the archive with a valid checksum to isolate the metadata check.
    const auto reader = ReadModuleArchive(snapshot);
    psx::SnapshotWriter writer(reader.Header().vsync_count, reader.Header().flags);
    REQUIRE(reader.FindChunk(psx::kChunkMeta).has_value());
    for (auto chunk : reader.Chunks()) {
        std::vector<u8> meta;
        if (chunk.id == psx::kChunkMeta) {
            meta.assign(chunk.data.begin(), chunk.data.end());
            constexpr usize kFingerprintOffset = 2u * sizeof(u32);
            REQUIRE(meta.size() >= kFingerprintOffset + sizeof(u64));
            meta[kFingerprintOffset] ^= 1u;
            chunk.data = meta;
        }
        REQUIRE(writer.AddChunk(chunk.id, chunk.data, chunk.version) == psx::SnapshotError::Ok);
    }
    const auto packed = writer.Finish();
    REQUIRE(packed.size() == snapshot.size() - kModuleEnvelopeBytes);
    std::memcpy(snapshot.data() + kModuleEnvelopeBytes, packed.data(), packed.size());
}

TEST_CASE("DecompGameHost rejects snapshots with mismatched build fingerprint") {
    DecompGameHost host;
    std::vector<::core::byte> snap;
    REQUIRE(host.SaveModuleState(snap));
    auto stale = snap;
    ChangeSnapshotBuild(stale);
    CHECK_FALSE(host.LoadModuleState(stale));
    CHECK(host.LoadModuleState(snap));
}

struct CellCapture {
    struct UvCapture {
        sdk::DrawMeta owner{};
        sdk::LocalLight light{};
        sdk::LocalLight target_light{};
        f32 caster_depth = 0.0f;
        u32 light_count = 0u;
        f32 first_x = 0.0f;
        f32 min_u = 10.0f;
        f32 max_u = -10.0f;
        u32 verts = 0u;
        u32 depth_write_draws = 0u;
        u32 depth_test_draws = 0u;
        u32 total_draws = 0u;

        void RecordMesh(const sdk::MeshDraw& mesh) {
            ++total_draws;
            if (mesh.depth_write) ++depth_write_draws;
            if (mesh.depth_test) ++depth_test_draws;
            for (usize i = 0u; i < mesh.vertex_count; ++i) {
                if (verts == 0u) first_x = mesh.vertices[i].position.x;
                const f32 u = mesh.vertices[i].uv.x;
                min_u = std::min(min_u, u);
                max_u = std::max(max_u, u);
                ++verts;
            }
        }

        void RecordLights(const sdk::LocalLight* lights, u32 count) {
            light_count = count;
            if (count != 0u) light = lights[0];
            if (count > 1u) target_light = lights[1];
        }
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
        render.submit_local_lights = [](void* host, const sdk::LocalLight* lights, u32 count) {
            static_cast<UvCapture*>(host)->RecordLights(lights, count);
            return true;
        };
        render.draw_meshes = [](void* h, const sdk::MeshDraw* meshes, usize count) -> bool {
            auto* c = static_cast<UvCapture*>(h);
            for (usize m = 0u; m < count; ++m) c->RecordMesh(meshes[m]);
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

TEST_CASE_FIXTURE(CellCapture, "Game UI resolves logical quads from a scaled sheet and restores original draws") {
    static constexpr StrView kRecipe = "[test]\nwidth=6\nheight=5\nx=10\ny=20\nsources=[0]\npalettes=[0]\n";
    static const auto image =
        ::core::EncodePNG(24, 20, std::vector<::core::byte>(24 * 20 * 4, ::core::byte{255})).value();
    struct Files {
        static ::core::ByteSpan Read(StrView path) {
            if (path == "ui/atlas.toml") return std::as_bytes(std::span{kRecipe});
            if (path == "ui/resolved/test.image") return image;
            return {};
        }
    };
    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = sizeof(vfs);
    vfs.stat_file = [](void*, const char* path, sdk::FileStat* info) {
        const auto bytes = Files::Read(path);
        *info = {bytes.size(), false, !bytes.empty()};
        return info->exists;
    };
    vfs.read_file = [](void*, const char* path, u8* out, usize size, usize* read) {
        const auto bytes = Files::Read(path);
        if (bytes.empty() || bytes.size() > size) return false;
        std::memcpy(out, bytes.data(), bytes.size());
        *read = bytes.size();
        return true;
    };
    services.capability_flags |= sdk::kServiceCapVFS;
    services.vfs = &vfs;
    video.BeginFrame();
    video.SetDrawBucket(psx::DrawBucket::GameUI);
    constexpr std::array<u32, 4> kQuad{0x64808080u, 0x00140014u, 0x0000140au, 0x00050006u};
    REQUIRE(video.PushPrim(kQuad.data(), kQuad.size()) == 4);
    video.EndFrame();
    const auto draw = [&](bool vanilla) {
        uv = {};
        video.FlushToEngine(&services, 1280, 720, vanilla);
        REQUIRE(uv.verts == 4u);
        return std::pair{uv.min_u, uv.max_u};
    };
    const auto original = draw(true);
    CHECK((draw(false) == std::pair{0.0f, 1.0f}));
    CHECK(draw(true) == original);
}

TEST_CASE_FIXTURE(CellCapture, "Retained GTE terrain and wall depths preserve GP0 corners across both draw buffers") {
    DecompGameHost host;
    REQUIRE(host.Init(nullptr));
    InstallFieldSceneHooks();
    auto& top = g_AreaCellPrims[1][1];
    auto& extended = AreaGetExtendedPrims()[1][1];
    auto& side = AreaGetExtendedPrims()[2][1];
    auto& east = g_AreaCellPrims[2][1];
    auto& south = g_AreaCellPrims[3][1];
    MATRIX saved{};
    ReadRotMatrix(&saved);
    i32 cx = 0;
    i32 cy = 0;
    ReadGeomOffset(&cx, &cy);
    const auto restore =
        ::core::raii::ScopeExit{[&saved, cx, cy, top, east, south, extended, side, focal = ReadGeomScreen()] {
            g_AreaCellPrims[1][1] = top;
            g_AreaCellPrims[2][1] = east;
            g_AreaCellPrims[3][1] = south;
            AreaGetExtendedPrims()[1][1] = extended;
            AreaGetExtendedPrims()[2][1] = side;
            SetRotMatrix(&saved);
            SetTransMatrix(&saved);
            SetGeomOffset(cx, cy);
            SetGeomScreen(focal);
        }};
    MATRIX matrix{{{ONE, 0, 0}, {0, ONE, 0}, {0, 0, ONE}}, {0, 0, 1024}};
    SetRotMatrix(&matrix);
    SetTransMatrix(&matrix);
    SetGeomOffset(160, 120);
    SetGeomScreen(256);
    POLY_FT4 loose{};
    top = east = south = {};
    top.code = east.code = south.code = 0x2Cu;
    loose.code = top.code;
    top.pad1 = 2u;
    top.pad2 = 3u;
    const SVECTOR a{-100, -100, 0, 0};
    const SVECTOR b{100, -100, 100, 0};
    const SVECTOR c{-100, 100, 200, 0};
    const SVECTOR d{100, 100, 300, 0};
    gte_ldv0(&a);
    gte_rtps();
    gte_stsxy(&top.x0);
    gte_stsxy(&loose.x0);
    gte_ldv3(&b, &c, &d);
    gte_rtpt();
    gte_stsxy3(&loose.x2, &loose.x1, &loose.x3);
    gte_stsxy3(&top.x1, &top.x2, &top.x3);
    extended = top;
    gte_stsxy3(&extended.x1, &extended.x2, &extended.x3);
    const auto surface = psx::FindPrimitiveOwner(&extended.r0).name;
    REQUIRE(surface != 0u);
    east.x0 = south.x1 = top.x3;
    east.y0 = south.y1 = top.y3;
    east.x1 = top.x1;
    east.y1 = top.y1;
    south.x0 = top.x2;
    south.y0 = top.y2;
    u32 scratch = 0u;
    gte_ldv3(&a, &b, &c);
    gte_rtpt();
    gte_stsxy3(&east.x3, &east.x2, &scratch);
    side = east;
    gte_stsxy3(&side.x3, &side.x2, &scratch);
    gte_stsxy3(&south.x2, &south.x3, &scratch);
    const auto decode = [&](const POLY_FT4& quad, psx::DrawBucket bucket = psx::DrawBucket::FieldScene) {
        video.BeginFrame();
        video.SetDrawBucket(bucket);
        REQUIRE(video.PushPrim(reinterpret_cast<const u32*>(&quad.r0), 9) == 9);
        video.EndFrame();
        const auto& vertices = video.PresentPage().vertices;
        REQUIRE(vertices.size() == 4u);
        CHECK((vertices[0].x == quad.x0 && vertices[0].y == quad.y0));
        return std::array{vertices[0].view_z, vertices[1].view_z, vertices[2].view_z, vertices[3].view_z};
    };
    constexpr std::array<f32, 4> kNoDepth{};
    CHECK((decode(loose) == std::array{1024.f, 1224.f, 1124.f, 1324.f}));
    const auto flush_x = [&](bool precise, bool vanilla = false) {
        uv = {};
        services.capability_flags = sdk::kServiceCapRender | (precise ? sdk::kServiceCapPreciseGeometry : 0u);
        video.FlushToEngine(&services, 960u, 720u, vanilla);
        REQUIRE(uv.verts == 4u);
        return uv.first_x;
    };
    // True screen X = (160 - 0.5) + (-100 * 256 / 1024). Toggle without a redraw.
    const auto verify_position = [&] {
        const f32 grid = flush_x(false);
        const f32 precise = flush_x(true);
        CHECK(precise == doctest::Approx(grid * (134.5f - 160.f) / (top.x0 - 160.f)));
        CHECK(precise != grid);
        CHECK(flush_x(false) == grid);
        CHECK(flush_x(true, true) == flush_x(false, true));
    };
    verify_position();
    decode(loose, psx::DrawBucket::Effect);
    verify_position();
    decode(loose, psx::DrawBucket::GameUI);
    CHECK(flush_x(true) == flush_x(false));
    psx::InvalidateTransientProjections();
    psx::InvalidateTransientProjections();
    CHECK(decode(loose) == kNoDepth);
    CHECK(psx::FindPrimitiveOwner(&extended.r0).name == surface);
    CHECK((decode(top) == std::array{1024.f, 1124.f, 1224.f, 1324.f}));
    CHECK((decode(east) == std::array{1324.f, 1124.f, 1124.f, 1024.f}));
    CHECK((decode(south) == std::array{1224.f, 1324.f, 1024.f, 1124.f}));
    CHECK(decode(extended) == decode(top));
    CHECK(decode(side) == decode(east));
    CHECK(psx::FindProjection(&g_AreaCellPrims[1][0].r0) == nullptr);
    ++east.x3;
    CHECK(decode(east) == kNoDepth);
    CHECK(flush_x(true) == flush_x(false));
    host.SetVanillaMode(true);
    CHECK(decode(top) == kNoDepth);
    CHECK(psx::FindPrimitiveOwner(&extended.r0).name == 0u);
    host.SetVanillaMode(false);
    CHECK(decode(top) == kNoDepth);
    CHECK(psx::FindPrimitiveOwner(&extended.r0).name == 0u);
}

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

TEST_CASE_FIXTURE(CellCapture, "Scaled FT4 cells meet at their shared edge without changing the GP0 packet") {
    DecompGameHost host;
    REQUIRE(host.Init(nullptr));
    auto& actor = g_Actors[0];
    const auto& bank = psx::kArenaTable[static_cast<usize>(psx::ArenaID::PartySprites)];
    auto* pose = MEM_PTR(s8, bank.ps1_base);
    constexpr std::array<s8, 11> kCells{2, 0, 1, 1, 0, 0, 0, 9, 1, 8, 0};
    std::array<s8, kCells.size()> saved{};
    std::memcpy(saved.data(), pose, saved.size());
    const auto restore = ::core::raii::ScopeExit{[&, previous = actor, cursor = g_GfxPrimCursor] {
        g_GfxPrimCursor = cursor;
        actor = previous;
        std::memcpy(pose, saved.data(), saved.size());
        ResetFieldSceneCaches();
    }};
    std::memcpy(pose, kCells.data(), kCells.size());
    actor = {};
    actor.range_54.table = pose;
    actor.screen_x = 40;
    actor.scale_flag = 1u;
    actor.scale.x = actor.scale.y = 0x11000; // ceil(1 + 1/16) + ceil(8 + 8/16) exceeds ceil(9 + 9/16).
    std::array<POLY_FT4, 2> parts{};
    for (const bool mirror : {false, true}) {
        InstallFieldSceneHooks();
        actor.mirror = mirror;
        g_GfxPrimCursor = reinterpret_cast<u8*>(parts.data());
        FieldSceneBeginSprite(&actor);
        g_GfxPrimCursor += sizeof(parts);
        FieldSceneEndDraw();
        video.BeginFrame();
        video.SetDrawBucket(psx::DrawBucket::FieldScene);
        for (usize i = 0; i < parts.size(); ++i) {
            auto& cell = parts[i];
            SetPolyFT4(&cell);
            const auto x = static_cast<i16>((mirror ? 29 : 42) + (mirror ? -8 : 8) * static_cast<i32>(i));
            setXYWH(&cell, x, 20, 9, 9);
            REQUIRE(video.PushPrim(reinterpret_cast<const u32*>(&cell.r0), 9) == 9);
        }
        video.EndFrame();
        const auto& v = video.PresentPage().vertices;
        REQUIRE(v.size() == 8u);
        const auto& end = v[mirror ? 0u : 1u];
        const auto& start = v[mirror ? 5u : 4u];
        CHECK(std::abs(end.x - start.x) == 1.f);
        CHECK(end.x + end.sub_x == start.x + start.sub_x);
        CHECK((v[2].sub_y == -1.f && v[3].sub_y == -1.f));
        video.FlushToEngine(&services, 960u, 720u, false);
        CHECK(contract::ScreenSupportX(uv.owner) == doctest::Approx(40.0f / 320.0f).epsilon(0.001));
    }
}

TEST_CASE_FIXTURE(CellCapture, "Field party feet follow quarter-cell slopes through walking and idle") {
    DecompGameHost host;
    REQUIRE(host.Init(nullptr));
    auto& member = g_Game.members[0];
    auto& cell = AREA_MAP_CELLS[0];
    auto& camera = g_CameraMatrix;
    const auto restore = ::core::raii::ScopeExit{
        [&, previous = member, mode = g_GameMode, corners = cell, width = g_AreaMapBundle.width,
         height = g_AreaMapBundle.height, offset = g_AreaHeightOffsetEnabled, slope = camera.m[1][2],
         depth = camera.t[2], focal = ReadGeomScreen(), cursor = g_GfxPrimCursor] {
            member = previous;
            g_GameMode = mode;
            cell = corners;
            g_AreaMapBundle.width = width;
            g_AreaMapBundle.height = height;
            g_AreaHeightOffsetEnabled = offset;
            camera.m[1][2] = slope;
            camera.t[2] = depth;
            SetGeomScreen(focal);
            g_GfxPrimCursor = cursor;
            ResetFieldSceneCaches();
        }};
    g_GameMode = GAME_MODE_FIELD;
    g_AreaMapBundle.width = g_AreaMapBundle.height = 2;
    g_AreaHeightOffsetEnabled = 0;
    cell = {.corner_height = {8, 9, 8, 9}};
    camera.m[1][2] = ONE;
    camera.t[2] = 512;
    SetGeomScreen(256);
    member = {};
    member.pos.x.fixed = TO_COORD(1) / 4;
    member.pos.z.fixed = TO_COORD(280);
    CHECK(Area_HeightSample(member.pos.x.fixed, 0) == 272);
    POLY_FT4 quad{};
    SetPolyFT4(&quad);
    setXYWH(&quad, 40, 20, 8, 8);
    struct Movement {
        u8 mode;
        u8 step;
        bool grounded;
    };
    constexpr Movement kCases[] = {{1, 1, true},
                                   {1, 0, true},
                                   {2, PARTY_MOVE_STEP_CELL_WALK, true},
                                   {2, PARTY_MOVE_STEP_WALK_TRANSIT, true},
                                   {2, PARTY_MOVE_STEP_SCRIPT_WALK, true},
                                   {2, PARTY_MOVE_STEP_JUMP, false},
                                   {2, PARTY_MOVE_STEP_FALL_THROUGH, false}};
    for (const auto [mode, step, grounded] : kCases) {
        CAPTURE(mode);
        CAPTURE(step);
        member.header.mode = mode;
        member.header.step = step;
        InstallFieldSceneHooks();
        g_GfxPrimCursor = reinterpret_cast<u8*>(&quad);
        FieldSceneBeginSprite(&member);
        g_GfxPrimCursor += sizeof(quad);
        FieldSceneEndDraw();
        video.BeginFrame();
        REQUIRE(video.PushPrim(reinterpret_cast<const u32*>(&quad.r0), 9) == 9);
        video.EndFrame();
        REQUIRE_FALSE(video.PresentPage().prims.empty());
        const auto clearance = video.PresentPage().prims.front().clearance;
        if (grounded)
            CHECK(clearance == 0.0f);
        else
            CHECK(clearance > 1.0f);
    }
}

TEST_CASE_FIXTURE(CellCapture, "Walking extraction and emission reuse frame storage") {
    DecompGameHost host;
    REQUIRE(host.Init(nullptr));
    render.submit_shadow_casters = [](void*, const EngineShadowCaster*, u32) { return true; };
    REQUIRE(sdk::SupportsShadowCasters(&services));
    const auto restore =
        ::core::raii::ScopeExit{[tick = g_FrameCount, mode = g_GameMode, cursor = g_GfxPrimCursor, previous = g_Game,
                                 width = g_AreaMapBundle.width, height = g_AreaMapBundle.height] {
            g_FrameCount = tick;
            g_GameMode = mode;
            g_Game = previous;
            g_GfxPrimCursor = cursor;
            g_AreaMapBundle.width = width;
            g_AreaMapBundle.height = height;
            ResetFieldSceneCaches();
        }};
    g_GameMode = GAME_MODE_FIELD;
    g_AreaMapBundle.width = g_AreaMapBundle.height = 2;
    std::array<u32, 16> palette{};
    palette[0] = 0x7fff0000u;
    palette.back() = 0x08420000u;
    video.LoadImage({.x = 0, .y = 0, .w = 32, .h = 1}, palette.data());
    std::array<u32, 256> pixels{};
    pixels.fill(0x01010101u);
    std::fill_n(pixels.end() - 16, 16, 0x1f1f1f1fu);
    video.LoadImage({.x = 0, .y = 16, .w = 16, .h = 32}, pixels.data());
    std::array<std::array<POLY_FT4, 2>, 3> actors{};
    for (usize i = 0; i < actors.size(); ++i) {
        auto& member = g_Game.members[i];
        member = {};
        member.header.mode = 1;
        member.header.step = 2;
        member.active_flags = 1;
        member.screen_x.signed_value = static_cast<i16>(80 + 64 * i);
        member.screen_y.signed_value = 120;
        member.pos.x.fixed = TO_COORD(1) / 4;
        member.pos.z.fixed = TO_COORD(280);
        for (usize j = 0; j < actors[i].size(); ++j) {
            auto& cell = actors[i][j];
            SetPolyFT4(&cell);
            cell.tpage = 128;
            setXYWH(&cell, member.screen_x.signed_value - 16, 90 + static_cast<i16>(16 * j), 32, 16);
            setUVWH(&cell, 0, 16 + static_cast<u8>(16 * j), 32, 16);
        }
    }
    InstallFieldSceneHooks();
    const auto frame = [&] {
        ++g_FrameCount;
        video.BeginFrame();
        video.SetSceneLayer(psx::SceneLayer::World, FieldEnvironment{.region = SceneMine});
        video.SetDrawBucket(psx::DrawBucket::FieldScene);
        for (usize i = 0; i < actors.size(); ++i) {
            g_GfxPrimCursor = reinterpret_cast<u8*>(actors[i].data());
            FieldSceneBeginSprite(&g_Game.members[i]);
            g_GfxPrimCursor += sizeof(actors[i]);
            FieldSceneEndDraw();
            for (const auto& cell : actors[i]) (void)video.PushPrim(reinterpret_cast<const u32*>(&cell.r0), 9);
        }
        video.EndFrame();
        video.FlushToEngine(&services, 1280u, 720u, false);
    };
    for (int i = 0; i < 8; ++i) frame();
    REQUIRE(video.PresentPage().prims.size() == 6u);
    REQUIRE(uv.total_draws > 0u);
    REQUIRE(video.PresentPage().prims.back().painted_shadow.Contains(31u));
    const fixtures::AllocationCounter counter;
    for (int i = 0; i < 32; ++i) frame();
    const auto allocations = counter.Finish();
    CHECK(allocations == 0u);
}
TEST_CASE_FIXTURE(CellCapture, "Only the floor blob of a world sprite can hide a palette slot") {
    const std::array<u32, 2> palette{0x08420000u, 0x7fff0000u};
    const std::array<u32, 1> pixels{0x1111u};
    video.LoadImage({.x = 0, .y = 0, .w = 4, .h = 1}, palette.data());
    video.LoadImage({.x = 0, .y = 5, .w = 2, .h = 1}, pixels.data());
    video.BeginFrame();
    video.SetSceneLayer(psx::SceneLayer::World, FieldEnvironment{.region = SceneMine});
    video.SetDrawBucket(psx::DrawBucket::FieldScene);
    psx::SetPrimitiveOwner(
        [](const void*, const ::core::i16** anchor) -> u64 {
            static constexpr ::core::i16 kFoot[]{40, 26};
            *anchor = kFoot;
            return 17u;
        },
        {.sprite_placement = [](const void*, psx::PrimitiveOwner* owner) { owner->painted_shadow = {1u, 1u}; }});
    const auto restore = ::core::raii::ScopeExit{[] { psx::SetPrimitiveOwner(nullptr); }};
    const auto push = [&](u32 dy, u32 dx = 0u) {
        auto quad = kMirroredWrap;
        for (usize i : {1u, 3u, 5u, 7u}) quad[i] = quad[i] + dx - (dy << 16u);
        REQUIRE(video.PushPrim(quad.data(), static_cast<i32>(quad.size())) == 9);
    };
    push(0);
    push(20);
    push(0, 40);
    // The same ink between opaque boot pixels is part of the character.
    constexpr std::array<u32, 2> kBoot{0x31313333u, 0x33333333u};
    video.LoadImage({.x = 0, .y = 4, .w = 1, .h = 4}, kBoot.data());
    push(0);
    video.LoadImage({.x = 0, .y = 5, .w = 2, .h = 1}, pixels.data());
    video.SetDrawBucket(psx::DrawBucket::Effect);
    push(0);
    psx::SetPrimitiveOwner([](const void*, const ::core::i16**) -> u64 { return 7ULL << 32u; },
                           {.raised = [](u64) { return true; }});
    video.SetDrawBucket(psx::DrawBucket::FieldScene);
    push(0);
    video.EndFrame();
    const auto& cells = video.PresentPage().prims;
    REQUIRE(cells.size() == 6u);
    CHECK(cells[0].painted_shadow.Contains(1u));
    CHECK(cells[1].painted_shadow.Empty());
    CHECK(cells[2].painted_shadow.Empty());
    CHECK(cells[3].painted_shadow.Empty());
    CHECK(cells[4].painted_shadow.Empty());
    CHECK(cells[5].painted_shadow.Empty());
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
    auto commit = video.StageScene(page);
    REQUIRE(static_cast<bool>(commit));
    auto& recorded = video.PresentPage();
    REQUIRE_FALSE(recorded.prims.empty());
    recorded.prims.front().first_vertex = static_cast<u32>(recorded.vertices.size());
    video.CaptureScene(page);
    CHECK_FALSE(video.StageScene(page));
    video.RestoreScene(std::span{page}.first(sizeof(FieldEnvironment)));
    CHECK(video.PresentPage().prims.empty());
    std::ranges::fill(page, 0u);
    commit();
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
    CHECK((uv.owner.flags & ENGINE_DRAW_META_FLAG_OCCLUDER) != 0u);
    CHECK((uv.owner.flags & ENGINE_DRAW_META_FLAG_PAINTER_DEPTH) != 0u);
    CHECK(uv.owner.support_y == doctest::Approx(28.0f / 240.0f));
    CHECK(uv.depth_write_draws == uv.total_draws);
    CHECK(uv.depth_test_draws == 0u);
}

TEST_CASE_FIXTURE(CellCapture, "Only visible field fixture texels light the submitted world, once per model") {
    // Two opaque facets use one lamp model. The same palette index can be lit or cold.
    constexpr psx::VideoRect kCell{.x = 764, .y = 264, .w = 3, .h = 24};
    constexpr psx::VideoRect kPalette{.x = 113, .y = 483, .w = 1, .h = 1};
    constexpr u32 kIndexOne = 0x11111111u;
    constexpr u32 kWidth = 1280u;
    constexpr u32 kHeight = 720u;
    constexpr u64 kModel = 7ULL << 32u;
    constexpr f32 kCentered = 1e-5f;
    constexpr i32 kClipped = 90;
    constexpr i32 kRight = 319;
    constexpr i32 kBottom = 239;
    std::array<u32, kCell.w * kCell.h / 2> texels{};
    texels.fill(kIndexOne);
    video.LoadImage(kCell, texels.data());
    constexpr u32 kAmber = 31u | (17u << 5u) | (5u << 10u);
    video.LoadImage(kPalette, &kAmber);
    FieldEnvironment field{.region = SceneMine, .area_id = AREA_ID_DAUNA_MINE_INTRO, .light_atlas = SceneAtlasWhelp};
    auto draw = [&](psx::DrawBucket bucket, bool tagged) {
        video.BeginFrame();
        video.SetDrawBucket(bucket);
        if (tagged)
            psx::SetPrimitiveOwner([](const void*, const ::core::i16**) -> u64 { return kModel; },
                                   {.raised = [](u64) { return true; }});
        for (u32 x : {152u, 160u}) {
            const std::array<u32, 9> panel{
                0x2C808080u,     0x006C0000u + x, 0x78C708F0u,     0x006C0008u + x, 0x001B08F8u,
                0x00840000u + x, 0x00001FF0u,     0x00840008u + x, 0x00001FF8u,
            };
            CHECK(video.PushPrim(panel.data(), static_cast<i32>(panel.size())) == 9);
        }
        psx::SetPrimitiveOwner(nullptr);
        video.SetSceneLayer(psx::SceneLayer::World, field);
        video.EndFrame();
        video.FlushToEngine(&services, kWidth, kHeight, false);
    };
    constexpr auto kWorld = psx::DrawBucket::FieldScene;
    draw(kWorld, true);
    REQUIRE(uv.light_count == 1u);
    const auto light = uv.light;
    CHECK(light.flags == (sdk::kLightFlagWorldSpace | sdk::kLightFlagCastsShadow));
    CHECK(std::abs(light.x) < kCentered);
    CHECK((light.radius > 0.0f && light.radius < 1.0f && light.r > light.g && light.g > light.b));
    video.FlushToEngine(&services, kWidth, kHeight, false);
    CHECK(uv.light_count == 1u);
    CHECK((uv.light.x == light.x && uv.light.y == light.y && uv.light.z == light.z && uv.light.radius == light.radius));
    video.FlushToEngine(&services, kWidth, kHeight, true);
    CHECK(uv.light_count == 0u);
    draw(kWorld, false);
    CHECK(uv.light_count == 0u);
    draw(psx::DrawBucket::GameUI, true);
    CHECK(uv.light_count == 0u);
    video.SetAreaEnd(kClipped, kClipped);
    draw(kWorld, true);
    CHECK(uv.light_count == 0u);
    video.SetAreaEnd(kRight, kBottom);
    field.flags = SceneEnvFlagNoEffectLight;
    draw(kWorld, true);
    CHECK(uv.light_count == 0u);
    field.flags = 0u;
    field.region = SceneBattle;
    draw(kWorld, true);
    CHECK(uv.light_count == 0u);
    field.region = SceneMine;
    field.light_atlas = SceneAtlasManor;
    draw(kWorld, true);
    CHECK(uv.light_count == 0u);
    field.light_atlas = SceneAtlasWhelp;
    constexpr u32 kCold = 0x7C00u;
    video.LoadImage(kPalette, &kCold);
    draw(kWorld, true);
    CHECK(uv.light_count == 0u);
}

TEST_CASE_FIXTURE(CellCapture, "A crossed campfire stays on its mount across eight frames, even with a dark center") {
    constexpr psx::VideoRect kStrip{.x = 704, .y = 336, .w = 64, .h = 32};
    constexpr psx::VideoRect kPalette{.x = 241, .y = 483, .w = 1, .h = 1};
    constexpr u32 kFire = 0x8000u | 25u | (22u << 5u) | (20u << 10u);
    constexpr u32 kCold = 0xFC00u;
    constexpr u32 kFrame = 32u;
    constexpr u32 kStripWidth = 256u;
    constexpr u32 kPixelsPerWord = 8u;
    constexpr u32 kWickOffset = 18u;
    constexpr u32 kLitIndex = 0x100u;
    constexpr u32 kWidth = 1280u;
    constexpr u32 kHeight = 720u;
    constexpr u64 kModel = 7ULL << 32u;
    constexpr f32 kCentered = 1e-5f;
    std::array<u32, kStrip.w * kStrip.h / 2> texels{};
    for (u32 u = 0; u < kStripWidth; u += kFrame) {
        // Only one pixel at the lower right edge of the wick sample is warm.
        texels[(kWickOffset * kStripWidth + u + kWickOffset) / kPixelsPerWord] = kLitIndex;
    }
    video.LoadImage(kStrip, texels.data());
    video.LoadImage(kPalette, &kFire);
    auto draw = [&](u32 u) {
        video.BeginFrame();
        video.SetDrawBucket(psx::DrawBucket::FieldScene);
        psx::SetPrimitiveOwner([](const void*, const ::core::i16**) -> u64 { return kModel; },
                               {.raised = [](u64) { return true; }});
        for (u32 inset : {0u, 8u}) {
            const std::array<u32, 9> panel{
                0x2E808080u,         0x00600090u + inset, 0x78CF5000u + u,     0x006000B0u - inset, 0x003B501Fu + u,
                0x00800090u + inset, 0x00006F00u + u,     0x008000B0u - inset, 0x00006F1Fu + u,
            };
            CHECK(video.PushPrim(panel.data(), static_cast<i32>(panel.size())) == 9);
        }
        psx::SetPrimitiveOwner(nullptr);
        video.SetSceneLayer(psx::SceneLayer::World, FieldEnvironment{.region = SceneCamp});
        video.EndFrame();
        video.FlushToEngine(&services, kWidth, kHeight, false);
    };
    for (u32 u = 0; u < kStripWidth; u += kFrame) {
        draw(u);
        REQUIRE(uv.light_count == 1u);
        CHECK(std::abs(uv.light.x) < kCentered);
    }
    draw(1u);
    CHECK(uv.light_count == 0u);
    video.LoadImage(kPalette, &kCold);
    draw(0u);
    CHECK(uv.light_count == 0u);
}

void PushOpaqueTriangle(VideoBridge& video, psx::DrawBucket bucket) {
    constexpr std::array<u32, 4> kOpaqueTri{0x20804020u, 0x00100010u, 0x00100050u, 0x00500010u};
    video.SetDrawBucket(bucket);
    REQUIRE(video.PushPrim(kOpaqueTri.data(), static_cast<i32>(kOpaqueTri.size())) == 4);
}

void CheckSpellTargetDepths(CellCapture& cell, FieldEnvironment& field) {
    auto& video = cell.video;
    auto& uv = cell.uv;
    // The target may be in a different depth range from its floor. Keep the beam head,
    // caster and projected radius intact, and keep any depth that can already reach the floor.
    cell.render.submit_vfx_cues = [](void* host, const sdk::VfxCue* cues, u32 count) {
        if (count != 0u) static_cast<CellCapture::UvCapture*>(host)->caster_depth = cues[0].target_z;
        return true;
    };
    field.active_ability_id = 150u;
    field.battle_visual_flags |= SceneBattleVisTargetActor;
    const auto beam = [&](::core::i16 xy, f32 depth) {
        uv = {};
        field.target_actor_x = xy;
        field.target_actor_y = xy;
        field.target_actor_view_z = depth;
        video.SetSceneLayer(psx::SceneLayer::World, field);
        video.FlushToEngine(&cell.services, 1280u, 720u, false);
        REQUIRE(uv.light_count == 2u);
        return uv.target_light;
    };
    const f32 floor_depth = uv.light.z;
    const auto disjoint = beam(32, 16384.0f);
    CHECK(disjoint.z == doctest::Approx(floor_depth));
    CHECK(uv.light.z == doctest::Approx(floor_depth));
    CHECK(uv.caster_depth == doctest::Approx(0.05f / (1.0f - 0.05f * 0.9995f)));
    const auto overlapping = beam(32, 5120.0f);
    const auto unobstructed = beam(74, 5120.0f);
    CHECK(overlapping.z == unobstructed.z);
    CHECK(overlapping.z != floor_depth);
    CHECK((disjoint.x == overlapping.x && disjoint.y == overlapping.y && disjoint.radius == overlapping.radius));
    const auto missed = beam(74, 16384.0f);
    CHECK(missed.z == doctest::Approx(0.05f / (1.0f - 0.95f * 0.9995f)));

    // Strict --vanilla: zero depth writes and zero depth tests.
    uv = {};
    video.FlushToEngine(&cell.services, 1280u, 720u, true);
    CHECK(uv.total_draws == 5u);
    CHECK(uv.light_count == 0u);
    CHECK(uv.depth_write_draws == 0u);
    CHECK(uv.depth_test_draws == 0u);

    // With no live effect the target is itself the primary light. Its real depth
    // must survive while the floor remains within reach.
    field.active_ability_id = 86u;
    field.target_actor_x = 32;
    field.target_actor_y = 32;
    field.target_actor_view_z = 5120.0f;
    video.BeginFrame();
    PushOpaqueTriangle(video, psx::DrawBucket::FieldScene);
    video.SetSceneLayer(psx::SceneLayer::World, field);
    video.EndFrame();
    video.FlushToEngine(&cell.services, 1280u, 720u, false);
    REQUIRE(uv.light_count == 1u);
    CHECK(uv.light.z == unobstructed.z);
}

TEST_CASE_FIXTURE(CellCapture, "VideoBridge writes receiver depth only for opaque world geometry under HD lighting") {
    const std::array<u32, 4> semi_tri{0x22804020u, 0x00100010u, 0x00100050u, 0x00500010u};

    video.BeginFrame();
    FieldEnvironment field{};
    field.region = SceneBattle;
    field.battle_visual_flags = SceneBattleVisSpellActive;
    field.active_ability_id = 86u;
    field.active_actor_view_z = 512.0f;
    PushOpaqueTriangle(video, psx::DrawBucket::FieldScene);
    video.SetSceneLayer(psx::SceneLayer::World, field);
    REQUIRE(video.PushPrim(semi_tri.data(), static_cast<i32>(semi_tri.size())) == 4);
    PushOpaqueTriangle(video, psx::DrawBucket::Effect);
    PushOpaqueTriangle(video, psx::DrawBucket::GameUI);
    PushOpaqueTriangle(video, psx::DrawBucket::Backdrop);
    video.EndFrame();

    // HD lighting enabled: only the single opaque FieldScene terrain triangle writes depth; depth_test stays false.
    video.FlushToEngine(&services, 1280u, 720u, false);
    CHECK(uv.total_draws == 5u);
    CHECK(uv.depth_write_draws == 1u);
    CHECK(uv.depth_test_draws == 0u);

    // A depthless effect over the first painted triangle must share its depth, even
    // when the combatant has a valid but unrelated GTE depth.
    REQUIRE(uv.light_count == 1u);
    CHECK(uv.light.flags == sdk::kLightFlagViewDepth);
    CHECK(uv.light.z == doctest::Approx(0.05f / (1.0f - 0.90f * 0.9995f)));
    CHECK(uv.light.intensity > 0.0f);

    CheckSpellTargetDepths(*this, field);

    // A clipped-out floor cannot anchor a screen effect. Retain the supplied actor depth.
    field.battle_visual_flags = SceneBattleVisSpellActive;
    video.BeginFrame();
    video.SetAreaEnd(20, 20);
    PushOpaqueTriangle(video, psx::DrawBucket::FieldScene);
    video.SetSceneLayer(psx::SceneLayer::World, field);
    video.SetAreaEnd(319, 239);
    PushOpaqueTriangle(video, psx::DrawBucket::Effect);
    video.EndFrame();
    video.FlushToEngine(&services, 1280u, 720u, false);
    REQUIRE(uv.light_count == 1u);
    CHECK(uv.light.z == doctest::Approx(0.05f / (1.0f - 0.05f * 0.9995f)));
}

TEST_CASE_FIXTURE(CellCapture, "Only the mine reaction atlas cells bypass world effects and bloom") {
    const FieldEnvironment field{.region = SceneBattle};
    // The Whelp mine reaction fades with ABR 1. Its neighboring atlas cell is still a world effect.
    constexpr u32 kWhiteStp = 0xFFFFu;
    video.LoadImage({.x = 1, .y = 497, .w = 1, .h = 1}, &kWhiteStp);
    constexpr psx::VideoRect kReactionStrip{.x = 704, .y = 224, .w = 32, .h = 8};
    std::array<u32, kReactionStrip.w * kReactionStrip.h / 2> strip{};
    strip.fill(0x01010101u);
    video.LoadImage(kReactionStrip, strip.data());
    const auto reaction = [&](u32 left, bool fade, bool battle) {
        const std::array<u32, 9> quad{fade ? 0x2E808080u : 0x2C808080u,
                                      0x007F0045u,
                                      0x7C40E000u + left,
                                      0x007F0055u,
                                      (fade ? 0x00ABE010u : 0x008BE010u) + left,
                                      0x00870045u,
                                      0xE800u + left,
                                      0x00870055u,
                                      0xE810u + left};
        video.BeginFrame();
        video.SetDrawBucket(psx::DrawBucket::EffectFront);
        REQUIRE(video.PushPrim(quad.data(), static_cast<i32>(quad.size())) == 9);
        video.SetSceneLayer(psx::SceneLayer::World, battle ? field : FieldEnvironment{.region = SceneMine});
        video.EndFrame();
        auto& page = video.PresentPage();
        REQUIRE(page.prims.size() == 1u);
        page.prims.front().owner_sprite = true;
        uv = {};
        video.FlushToEngine(&services, 1280u, 720u, false);
        REQUIRE(uv.total_draws == 1u);
        return static_cast<sdk::RenderClass>(uv.owner.render_class);
    };
    CHECK(reaction(0u, false, false) == sdk::RenderClass::UI);
    CHECK(reaction(32u, true, false) == sdk::RenderClass::UI);
    CHECK((uv.owner.flags & sdk::kDrawMetaFlagNoBloom) != 0u);
    CHECK(reaction(48u, true, false) == sdk::RenderClass::Effect);
    CHECK(reaction(32u, true, true) == sdk::RenderClass::Effect);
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
    CHECK((spy.vanilla && dev.Diagnostics().vanilla && StrView{reply.data()}.contains("vanilla")));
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

TEST_CASE("DevBridge card_save requires an idle field and opens the native picker") {
    DevBridge dev;
    std::array<char, 128> reply{};
    usize reply_len = 0u;
    CHECK(dev.Execute("card_save", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()} == "err: card_save requires an idle field");
    // The native picker updates the entry thread and menu state. No card is written by the request.
    const auto previous = std::tuple{g_SysThreads[0], g_EmiStream.state, g_Game.members[0].header.mode,
                                     g_MenuFontParam, g_ShopScreenType,  g_ShopStockParam,
                                     g_MenuStep.step};
    g_SysThreads[0].entry = Game_UpdateMain;
    g_GameMode = GAME_MODE_FIELD;
    g_EmiStream.state = 3u;
    g_Game.members[0].header.mode = 1;
    CHECK(dev.Execute("card_save", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data()} == "ok: card save picker opened");
    CHECK((g_GameMode == GAME_MODE_SHOP && g_ShopScreenType == 1 && g_MenuFontParam == -2));
    std::tie(g_SysThreads[0], g_EmiStream.state, g_Game.members[0].header.mode, g_MenuFontParam, g_ShopScreenType,
             g_ShopStockParam, g_MenuStep.step) = previous;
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
    CHECK(BossHomeAreaForEncounter(BATTLE_ENC_NUE_CAVE) == AREA_ID_NUE_CAVE);
    CHECK(BossHomeAreaForEncounter(BATTLE_ENC_SAMPLE_5) == AREA_ID_BOSS_LOOKALIKE_SAMPLE_5_6);
    CHECK(BossHomeAreaForEncounter(BATTLE_ENC_RANDOM) == 0u);
    CHECK(BossHomeAreaForEncounter(BATTLE_ENC_COUNT) == 0u);
    const BossCameraDefaults sample2 = BossCameraDefaultsForEncounter(40u);
    CHECK((sample2.camera_x_fixed == 0x050000 && sample2.camera_y_fixed == 0x140000));
    const BossCameraDefaults sample4 = BossCameraDefaultsForEncounter(42u);
    CHECK((sample4.camera_x_fixed == 0x218000 && sample4.camera_y_fixed == 0x070000));
    const BossCameraDefaults sample9 = BossCameraDefaultsForEncounter(BATTLE_ENC_SAMPLE_9);
    CHECK(BossHomeAreaForEncounter(BATTLE_ENC_SAMPLE_9) == 165u);
    CHECK((sample9.camera_x_fixed == 0x220000 && sample9.camera_y_fixed == 0x068000 && sample9.camera_offset_y == 126));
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

TEST_CASE("World telemetry observes the active random stream and progress without advancing either") {
    psx::Console console{};
    auto* previous = psx::SetActiveConsole(nullptr);
    CHECK(ReadWorldState().rng_state == 0u);
    CHECK_FALSE(psx::HasActiveConsole());

    psx::SetActiveConsole(&console);
    auto& events = console.events;
    constexpr u32 kSeed = 12345u;
    events.SetRandSeed(kSeed);
    CHECK(ReadWorldState().rng_state == kSeed);
    CHECK(events.RandSeed() == kSeed);
    (void)events.NextRand();
    CHECK(ReadWorldState().rng_state == events.RandSeed());
    CHECK(events.RandSeed() != kSeed);

    events.SetRngBackend(psx::RngBackend::Modern);
    const auto before = events.XoshiroState();
    const u32 modern = ReadWorldState().rng_state;
    CHECK(events.XoshiroState() == before);
    (void)events.NextRand();
    CHECK(ReadWorldState().rng_state != modern);
    psx::SetActiveConsole(previous);

    const auto progress = [] { return HashNativeProgress(::core::kFnv1a64OffsetBasis); };
    const auto initial = progress();
    g_SaveData.scene_event_flags[0] ^= 1u;
    CHECK(progress() != initial);
    g_SaveData.scene_event_flags[0] ^= 1u;
    g_SaveData.inventory_counts[0][0] ^= 1u;
    CHECK(progress() != initial);
    g_SaveData.inventory_counts[0][0] ^= 1u;
    CHECK(progress() == initial);
}

TEST_CASE("Dev warp stops the outgoing scene without advancing the chapter") {
    const auto restore =
        ::core::raii::ScopeExit{[thread = g_SysThreads[0], scene = g_ScenarioState, area = g_GameArea,
                                 scroll = g_ScrollActor, flags = g_Game.flags, offset = g_AreaCameraOffsetY] {
            g_SysThreads[0] = thread;
            g_ScenarioState = scene;
            g_GameArea = area;
            g_ScrollActor = scroll;
            g_Game.flags = flags;
            g_AreaCameraOffsetY = offset;
        }};
    g_SysThreads[0].entry = Game_UpdateMain;
    g_GameMode = GAME_MODE_FIELD;
    g_GameRequest = GAME_REQUEST_IDLE;
    g_GameArea = {};
    g_GameArea.area_id = AREA_ID_DAUNA_MINE_WHELP;
    g_ScenarioState = {};
    g_ScenarioState.step = 5; // Scene_RunWhelpAwakening
    g_ScenarioState.sub_step = 1u;
    g_ScenarioState.timer = 122u;
    g_ScenarioState.flags_01 = SCENARIO_STATE_CAMERA_MOVING;
    Game_SetScriptActive();

    SceneTransitionController ctrl;
    REQUIRE(ctrl.RequestWarp(AREA_ID_CHECKPOINT_BRIDGE, 46, 50));
    CHECK(g_GameEntryAreaId == AREA_ID_CHECKPOINT_BRIDGE);
    CHECK(g_ScenarioState.scenario_id == 0);
    CHECK(g_ScenarioState.step == 0);
    CHECK(g_ScenarioState.sub_step == 0);
    CHECK(g_ScenarioState.timer == 0);
    CHECK(g_ScenarioState.flags_01 == 0);
    CHECK((g_Game.flags & GAME_FLAG_SCRIPT_ACTIVE) == 0);
}

TEST_CASE("Spell sandbox waits for the encounter area and caster archive before entering battle") {
    const auto restore = ::core::raii::ScopeExit{
        [thread = g_SysThreads[0], mode = g_GameMode, size = g_Game.party_size, stream = g_EmiStream.state,
         save = g_SaveData, area = g_GameArea.area_id, leader = g_Game.members[0], request = g_GameRequest] {
            g_SysThreads[0] = thread;
            g_GameMode = mode;
            g_Game.party_size = size;
            g_EmiStream.state = stream;
            g_SaveData = save;
            g_GameArea.area_id = area;
            g_Game.members[0] = leader;
            g_GameRequest = request;
        }};
    g_SysThreads[0].entry = Game_UpdateMain;
    g_GameMode = GAME_MODE_FIELD;
    g_GameRequest = GAME_REQUEST_IDLE;
    g_GameArea.area_id = AREA_ID_BOSS_LOOKALIKE_SAMPLE_3;
    g_Game.members[0].pos.x.fixed = 0x210000;
    g_Game.members[0].pos.y.fixed = 0x0A0000;
    g_Game.party_size = 1u;
    g_SaveData.party.order[PARTY_ORDER_BATTLE][0] = CHAR_ID_REI;
    g_SaveData.emi_loaded_character_index = CHAR_ID_BLANK;
    g_EmiStream.state = 0u;
    SceneTransitionController ctrl;
    u32 area = 0u;
    REQUIRE(ctrl.RequestSpellSandbox(CHAR_ID_REI, ABILITY_WERETIGER, BATTLE_ENC_SAMPLE_3, area));
    ctrl.Tick();
    CHECK(area == AREA_ID_BOSS_LOOKALIKE_SAMPLE_3);
    CHECK(ctrl.Pending().kind == TransitionKind::SpellSandboxAfterWarp);
    CHECK_FALSE(ctrl.Pending().warp_dispatched);
    CHECK(g_GameMode == GAME_MODE_FIELD);
    CHECK(g_SaveData.emi_loaded_character_index == CHAR_ID_BLANK);
}

TEST_CASE("SceneTransitionController Query() validates preconditions with zero state mutation before Execute()") {
    SceneTransitionController ctrl;
    const WorldState before = ReadWorldState();

    const auto check_rejected = [&](const SceneTransitionRequest& req, TransitionRejectReason expected) {
        const TransitionQueryResult q = SceneTransitionController::Query(req);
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
    const auto check_cast = [&](u32 spell, i32 caster, u32 encounter, TransitionRejectReason reason) {
        check_rejected(
            {.kind = TransitionKind::SpellSandbox, .encounter_id = encounter, .spell_id = spell, .caster_id = caster},
            reason);
    };
    check_cast(0u, -1, 36u, TransitionRejectReason::InvalidSpell);
    check_cast(ABILITY_KYRIE, -1, 0u, TransitionRejectReason::InvalidEncounter);
    check_cast(ABILITY_KYRIE, -1, BATTLE_ENC_COUNT, TransitionRejectReason::InvalidEncounter);
    check_cast(ABILITY_KYRIE, 99, 36u, TransitionRejectReason::InvalidCaster);
    // A boss arena alone cannot turn a party command into an enemy action.
    check_cast(ABILITY_NUE_STOMP, CHAR_ID_GARR, BATTLE_ENC_NUE_MOUNT_GLAUS, TransitionRejectReason::InvalidCaster);
    check_cast(ABILITY_HEAD_CRACKER, -1, BATTLE_ENC_SHROOM, TransitionRejectReason::InvalidCaster);
    check_cast(ABILITY_PARALYZER, CHAR_ID_GARR, BATTLE_ENC_CHIMERA, TransitionRejectReason::InvalidCaster);
    check_cast(ABILITY_WERETIGER, CHAR_ID_GARR, 36u, TransitionRejectReason::InvalidCaster);
    check_cast(ABILITY_ACCESSION, CHAR_ID_GARR, 36u, TransitionRejectReason::InvalidCaster);
    check_cast(ABILITY_ACCESSION, CHAR_ID_RYU_ADULT, BATTLE_ENC_ELDER, TransitionRejectReason::InvalidEncounter);
    check_cast(ABILITY_RESTORE_FORM, CHAR_ID_RYU_ADULT, 47u, TransitionRejectReason::InvalidSpell);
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
    check_cast(ABILITY_KYRIE, -1, 36u, TransitionRejectReason::InvalidMode);
    check_cast(ABILITY_EYE_BEAM, CHAR_ID_GARR, 36u, TransitionRejectReason::InvalidMode);
    check_cast(ABILITY_MAGIC_BALL, CHAR_ID_GARR, 36u, TransitionRejectReason::InvalidMode);
    check_cast(ABILITY_WERETIGER, CHAR_ID_REI, 36u, TransitionRejectReason::InvalidMode);
    check_cast(ABILITY_ACCESSION, -1, 36u, TransitionRejectReason::InvalidMode);
    check_cast(ABILITY_ACCESSION, CHAR_ID_RYU_ADULT, 47u, TransitionRejectReason::InvalidMode);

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

TEST_CASE("UI stages share a centered 320x240 grid at integer and fractional scales") {
    using namespace bof3::bridge::bindings;
    using ::core::UVec2;
    for (const u32 scale : {1u, 2u, 3u, 4u, 6u}) {
        CHECK(ClassifyPixelGrid(320u * scale, 240u * scale) == PixelGrid::Native);
        CHECK(SupportsPixelGrid(320u * scale, 240u * scale, false));
    }
    CHECK(ClassifyPixelGrid(1280, 720) == PixelGrid::CenteredWide);
    CHECK(SupportsPixelGrid(1280, 720, true));
    CHECK_FALSE(SupportsPixelGrid(1280, 720, false));
    CHECK(ClassifyPixelGrid(1067, 800) == PixelGrid::Native);
    for (const auto size :
         {UVec2{1280, 800}, UVec2{1279, 720}, UVec2{1680, 720}, UVec2{2560, 720}, UVec2{1920, 1080}, UVec2{2560, 1440}})
        CHECK(ClassifyPixelGrid(size.x, size.y) == PixelGrid::CenteredWide);
    for (const auto size : {UVec2{0, 0}, UVec2{1280, 0}, UVec2{318, 239}, UVec2{959, 720}, UVec2{720, 1280}})
        CHECK(ClassifyPixelGrid(size.x, size.y) == PixelGrid::Unsupported);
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

    REQUIRE(catalog.ApplyModToml("version = 1\n[game.area]\n24 = \"A translated area name\"\n").has_value());
    const fixtures::AllocationCounter lookup;
    const auto name = ui_bridge.LookupAreaName(24u);
    const auto fallback = ui_bridge.LookupAreaName(999u);
    const auto allocations = lookup.Finish();
    CHECK(allocations == 0u);
    REQUIRE(catalog.ApplyModToml({}).has_value());
    CHECK(name.text == "A translated area name");
    CHECK(fallback.text == "Breath of Fire III");
    CHECK(ui_bridge.ResolveAreaDisplayName(24u) == "Dauna Mine");

    text_bridge.Attach(nullptr, false);
    text_bridge.BindServices(nullptr);
    HookSystem::ResetAll();
}

constexpr u32 ScreenMask(UiScreenId screen) {
    return 1u << static_cast<u32>(screen);
}

struct UiSpy {
    u32 mask = 0u;
    std::vector<Str> shown;
    std::vector<Str> hidden;
    ::core::StringMap<bool> flags;
    ::core::StringMap<i64> numbers;
    ::core::StringMap<Str> labels;
    StrView rejected_key;
    sdk::UIServiceTable ui{};
    sdk::HostServiceTable services{};
    UiRmlBridge bridge;

    explicit UiSpy(::core::i18n::LocalizationCatalog* catalog = nullptr) {
        HookSystem::ResetAll();
        HookSystem::SetEnhancementPolicy(kEnhancedPolicy);
        ui.abi_version = sdk::kContractABIVersion;
        ui.struct_size = sizeof(ui);
        ui.get_replaced_ui_screens_mask = [](void* host) { return static_cast<UiSpy*>(host)->mask; };
        ui.set_value = [](void* host, const char* key, const sdk::UIValue* value) {
            if (!host || !key || !value) return false;
            auto& view = *static_cast<UiSpy*>(host);
            if (view.rejected_key == key) return false;
            if (value->kind == sdk::kUIBool) view.flags[key] = value->flag;
            if (value->kind == sdk::kUIInt) view.numbers[key] = value->integer;
            if (value->kind == sdk::kUIText && value->text) view.labels[key] = value->text;
            return true;
        };
        services.abi_version = sdk::kContractABIVersion;
        services.struct_size = sizeof(services);
        services.capability_flags = sdk::kServiceCapUI;
        services.host = this;
        services.ui = &ui;
        bridge.Attach(catalog);
    }

    UiSpy(const UiSpy&) = delete;
    UiSpy& operator=(const UiSpy&) = delete;

    ~UiSpy() {
        ActiveTextI18nBridge().BindServices(nullptr);
        HookSystem::ResetAll();
    }

    void RecordVisibility() {
        ui.show_screen = [](void* host, const char* id) { return SetVisible(host, id, true); };
        ui.hide_screen = [](void* host, const char* id) { return SetVisible(host, id, false); };
    }

    void Push(const WorldState& world, ::core::f64 seconds = 0.0, const Str& banner = {},
              const UiActionRouterState* router = nullptr, DisplayPageBuffer* page = nullptr) {
        bridge.PushFrameBindings(&services, world, seconds, banner, router, page);
    }

    void TickField() {
        shown.clear();
        hidden.clear();
        Push(ReadWorldState(), 12.0);
    }

private:
    static bool SetVisible(void* host, const char* id, bool visible) {
        if (!host || !id) return false;
        auto& view = *static_cast<UiSpy*>(host);
        (visible ? view.shown : view.hidden).emplace_back(id);
        // Only the two native menu panels follow bridge visibility. The host owns the other masks.
        u32 panel = 0;
        if (StrView{id} == "camp_menu") panel = ScreenMask(UiScreenId::CampMenu);
        if (StrView{id} == "shop_menu") panel = ScreenMask(UiScreenId::Shop);
        if (visible)
            view.mask |= panel;
        else
            view.mask &= ~panel;
        return true;
    }
};

sdk::VFSServiceTable MenuAtlasVfs() {
    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = sizeof(vfs);
    vfs.stat_file = [](void*, const char* path, sdk::FileStat* info) {
        info->exists =
            StrView{path} == "ui/chrome/camp_cells.png" || StrView{path} == "legacy-cooked/ui/chrome/system_menu.png";
        info->size = info->exists ? 1024u : 0u;
        return true;
    };
    return vfs;
}

void CheckCardProjection(UiSpy& spy) {
    DisplayPageBuffer page{};
    for (const float y : {54.0f, 110.0f, 166.0f}) {
        const auto first = static_cast<u32>(page.vertices.size());
        page.vertices.resize(first + 4);
        page.vertices[first] = {.x = 48, .y = y, .u = 120, .v = 144};
        page.vertices.back() = {.x = 72, .y = y + 16, .u = 144, .v = 160};
        page.prims.push_back({.first_vertex = first,
                              .vertex_count = 4,
                              .textured = true,
                              .tpage = 30,
                              .clut = 0x784b,
                              .bucket = psx::DrawBucket::GameUI});
    }
    page.vertices.resize(16);
    page.vertices[12] = {.x = 57, .y = 115, .u = 32, .v = 240};
    page.vertices[15] = {.x = 65, .y = 123, .u = 40, .v = 248};
    page.prims.push_back({.first_vertex = 12,
                          .vertex_count = 4,
                          .textured = true,
                          .tpage = 15,
                          .clut = 0x7801,
                          .bucket = psx::DrawBucket::GameUI});

    spy.bridge.SetViewportSize(960u, 720u);
    auto view = spy.services;
    const auto push = [&] { spy.bridge.PushFrameBindings(&view, WorldState{}, 6.0, {}, nullptr, &page); };
    push();
    CHECK(page.projected_ui.empty());
    auto vfs = MenuAtlasVfs();
    view.vfs = &vfs;
    view.capability_flags |= sdk::kServiceCapVFS;
    push();
    CHECK(page.projected_ui_mask == ScreenMask(UiScreenId::SaveBrowser));
    CHECK(page.projected_ui == std::vector<usize>{3u});
    CHECK(spy.labels.at("save.tiles[0].rect") == "24 0 7 8");
    spy.bridge.SetViewportSize(1280u, 800u);
    push();
    CHECK(page.projected_ui_mask == ScreenMask(UiScreenId::SaveBrowser));
    spy.bridge.SetViewportSize(960u, 800u);
    push();
    CHECK(page.projected_ui.empty());
    spy.bridge.SetViewportSize(1280u, 720u);
    push();
    CHECK(page.projected_ui_mask == ScreenMask(UiScreenId::SaveBrowser));
    CHECK(page.projected_ui == std::vector<usize>{3u});
    spy.rejected_key = "save.tiles[0].src";
    push();
    CHECK(page.projected_ui.empty());
    CHECK(spy.numbers.at("save.tiles.size") == 0);
    spy.rejected_key = {};
    page.vertices.front().x += 80;
    push();
    CHECK(page.projected_ui.empty());
    spy.bridge.SetViewportSize(1280u, 720u);
}

void CheckSaveSlots(UiSpy& spy) {
    constexpr u8 kLoadSlot = 9u;
    g_GameEntrySubstate = MENU_CAMP_STEP_UPDATE_LOAD_GAME;
    g_MenuCampStep = kLoadSlot;
    g_SaveCardPort = 1;
    g_SaveSlotCountStart = SAVE_SLOT_ROW_COUNT;
    g_SaveSlotFirstStart = 1u;
    for (auto& slot : g_SaveSlotsStart) slot.bytes.card_index = GAME_NONE;
    auto& row = g_SaveSlotsStart[1].bytes;
    row = {};
    row.name[0] = 'A';
    row.name[1] = 'b';
    row.level = 7u;
    row.play_hours = 3u;
    row.play_minutes = 2u;
    row.play_seconds = 1u;
    spy.Push(WorldState{}, 6.0);
    CHECK_FALSE(spy.flags.at("title.ready"));
    CHECK(spy.flags.at("save.ready"));
    CHECK(spy.labels.at("save.port_label") == "Port 2");
    CHECK(spy.numbers.at("save.selected_slot") == 2);
    CHECK(spy.numbers.at("save_slots.size") == SAVE_SLOT_ROW_COUNT);
    CHECK(spy.labels.at("save_slots[0].label") == "Empty");
    CHECK(spy.labels.at("save_slots[1].label") == "Ab");
    CHECK(spy.numbers.at("save_slots[1].level") == 7);
    CHECK(spy.labels.at("save_slots[1].play_time") == "03:02:01");
    CHECK((HookSystem::ReadyReplacementScreensMask() & spy.mask) == 0u);

    CheckCardProjection(spy);
    g_SaveSlotFirstStart = SAVE_SLOT_ROW_COUNT;
    spy.Push(WorldState{}, 7.0);
    CHECK_FALSE(spy.flags.at("save.ready"));
    CHECK(spy.numbers.at("save_slots.size") == 0);
    spy.bridge.SetVanillaMode(true);
    spy.flags.clear();
    spy.labels.clear();
    spy.numbers.clear();
    spy.Push(WorldState{}, 8.0);
    CHECK((spy.flags.empty() && spy.labels.empty() && spy.numbers.empty()));
    spy.bridge.SetVanillaMode(false);
}

void CheckSystemMenuProjection(UiSpy& spy) {
    const auto restore_step = ::core::raii::ScopeExit{[phase = g_MenuStep] { g_MenuStep = phase; }};
    DisplayPageBuffer page{};
    page.vertices.resize(4);
    page.vertices.front() = {.x = 96, .y = 96};
    page.vertices.back() = {.x = 224, .y = 112, .u = 128, .v = 16};
    page.prims.push_back(
        {.vertex_count = 4u, .textured = true, .tpage = 0x2eu, .clut = 0x78c2u, .bucket = psx::DrawBucket::GameUI});
    spy.bridge.SetViewportSize(960u, 720u);
    auto view = spy.services;
    const auto push = [&] { spy.bridge.PushFrameBindings(&view, WorldState{}, 4.0, {}, nullptr, &page); };
    push();
    CHECK(page.projected_ui.empty());
    auto vfs = MenuAtlasVfs();
    view.vfs = &vfs;
    view.capability_flags |= sdk::kServiceCapVFS;
    push();
    CHECK(page.projected_ui_mask == (1u << static_cast<u32>(UiScreenId::Title)));
    CHECK(spy.labels.at("system_sprites[0].rect") == "0 0 128 16");
    CHECK(spy.labels.at("system_sprites[0].style").starts_with("left:30%;top:40%;width:40%;"));
    page.prims.front().clip_y0 = 97;
    push();
    CHECK((page.projected_ui_mask == 0u && spy.numbers.at("system_sprites.size") == 0));
    page.prims.front().clip_y0 = 0;
    g_TitleHasSaveFile = 1u;
    page.vertices.front() = {.x = 92, .y = 112, .v = 16};
    page.vertices.back() = {.x = 236, .y = 128, .u = 144, .v = 32};
    push();
    CHECK(spy.labels.at("system_sprites[0].rect") == "0 16 144 16");
    page.prims.front().semi = true;
    push();
    CHECK(page.projected_ui.empty());
    CHECK(spy.numbers.at("system_sprites.size") == 0);
    g_TitleHasSaveFile = 0u;

    g_GameMode = 2u;
    g_MenuStep.state = 1u;
    page.vertices.front() = {.x = 96, .y = 44, .u = 204, .v = 156};
    page.vertices.back() = {.x = 120, .y = 56, .u = 228, .v = 168};
    page.prims.push_back(
        {.vertex_count = 4u, .textured = true, .tpage = 0xfu, .clut = 0x7802u, .bucket = psx::DrawBucket::TopFade});
    push();
    CHECK(page.projected_ui == std::vector<usize>{1u});
    CHECK(spy.labels.at("system_sprites[0].rect") == "204 212 24 12");
    spy.rejected_key = "system_sprites[0].rect";
    push();
    CHECK(page.projected_ui.empty());
    CHECK(spy.numbers.at("system_sprites.size") == 0);
    spy.rejected_key = {};
    spy.bridge.SetVanillaMode(true);
    push();
    CHECK(page.projected_ui.empty());
    spy.bridge.SetVanillaMode(false);
    spy.bridge.SetViewportSize(1280u, 720u);
    push();
    CHECK(page.projected_ui == std::vector<usize>{1u});
    spy.bridge.SetViewportSize(1280u, 800u);
    push();
    CHECK(page.projected_ui == std::vector<usize>{1u});
    spy.bridge.SetViewportSize(960u, 800u);
    push();
    CHECK(page.projected_ui_mask == 0u);
    spy.bridge.SetViewportSize(1280u, 720u);
    g_GameMode = 1u;
}

void CheckTitleAndLoad(UiSpy& spy) {
    const auto restore = ::core::raii::ScopeExit{
        [thread = g_SysThreads[0], step = g_MenuCampStep, flags = g_UIMessageState.flags, has_save = g_TitleHasSaveFile,
         cursor = g_TitleChoiceCursor, port = g_SaveCardPort, first = g_SaveSlotFirstStart,
         count = g_SaveSlotCountStart, slots = std::to_array(g_SaveSlotsStart)] {
            g_SysThreads[0] = thread;
            g_MenuCampStep = step;
            g_UIMessageState.flags = flags;
            g_TitleHasSaveFile = has_save;
            g_TitleChoiceCursor = cursor;
            g_SaveCardPort = port;
            g_SaveSlotFirstStart = first;
            g_SaveSlotCountStart = count;
            std::ranges::copy(slots, g_SaveSlotsStart);
        }};
    constexpr u8 kTitlePick = 5u;
    g_SysThreads[0].entry = Game_UpdateCampMenu;
    g_GameMode = 1u;
    g_GameEntrySubstate = MENU_CAMP_STEP_UPDATE_CHOICE;
    g_MenuCampStep = kTitlePick;
    g_UIMessageState.flags = FRONTEND_FLAG_CONFIRM;
    g_TitleHasSaveFile = 0u;
    g_TitleChoiceCursor = GAME_NONE;
    WorldState world{};
    world.zenny = 100u;
    spy.Push(world, 4.0);
    CHECK(spy.flags.at("title.ready"));
    CHECK_FALSE(spy.flags.at("title.has_save"));
    CheckSystemMenuProjection(spy);
    g_TitleHasSaveFile = 1u;
    g_TitleChoiceCursor = 0u;
    spy.Push(WorldState{}, 5.0);
    CHECK(spy.flags.at("title.has_save"));
    CHECK(spy.flags.at("title.continue_selected"));
    CheckSaveSlots(spy);
}

void CheckAuxiliaryProjection(UiSpy& spy) {
    // The equipment menu can open before either slot is filled. Its panels remain native.
    g_Game.members[0].header.step = 9u;
    spy.bridge.SetViewportSize(640u, 480u);
    DisplayPageBuffer page{};
    page.prims.emplace_back();
    page.prims.push_back({.vertex_count = 4,
                          .textured = true,
                          .semi = true,
                          .tpage = 47,
                          .clut = 0x7800,
                          .bucket = psx::DrawBucket::GameUI});
    page.prims.push_back({.first_vertex = 4,
                          .vertex_count = 4,
                          .textured = true,
                          .tpage = 15,
                          .clut = 0x7802,
                          .bucket = psx::DrawBucket::TopFade});
    page.vertices = {{.x = 29, .y = 21, .u = 168, .v = 72},  {.x = 37, .y = 21, .u = 176, .v = 72},
                     {.x = 29, .y = 33, .u = 168, .v = 84},  {.x = 37, .y = 33, .u = 176, .v = 84},
                     {.x = 66, .y = 48, .u = 204, .v = 156}, {.x = 90, .y = 48, .u = 228, .v = 156},
                     {.x = 66, .y = 60, .u = 204, .v = 168}, {.x = 90, .y = 60, .u = 228, .v = 168}};
    const auto tick = [&] { spy.Push(ReadWorldState(), 12.0, {}, nullptr, &page); };
    tick();
    CHECK((!spy.flags.at("fishing.menu") && page.projected_ui.empty()));
    static const auto image = [](const char* path) -> const auto& {
        static const auto latin = ::core::EncodePNG(248, 96, std::vector<::core::byte>(248 * 96 * 4)).value();
        static const auto hand = ::core::EncodePNG(24, 12, std::vector<::core::byte>(24 * 12 * 4)).value();
        return StrView{path}.ends_with("latin.png") ? latin : hand;
    };
    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = sizeof(vfs);
    vfs.stat_file = [](void*, const char* path, sdk::FileStat* info) {
        *info = {.size = image(path).size(), .is_directory = false, .exists = true};
        return true;
    };
    vfs.read_file = [](void*, const char* path, u8* out, usize capacity, usize* size) {
        const auto& data = image(path);
        if (capacity < data.size()) return false;
        std::memcpy(out, data.data(), data.size());
        *size = data.size();
        return true;
    };
    spy.services.vfs = &vfs;
    spy.services.capability_flags |= sdk::kServiceCapVFS;
    tick();
    CHECK((spy.flags.at("fishing.menu") && page.projected_ui_mask == ScreenMask(UiScreenId::Fishing)));
    CHECK(page.projected_ui == std::vector<usize>{1, 2});
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(page.projected_ui_mask));
    CHECK(spy.labels.at("fishing.glyphs[0].rect") == "168 0 8 12");
    CHECK(spy.labels.at("fishing.hand[0].left") == "27.5vh");
    CHECK(spy.labels.at("fishing.hand[0].top") == "20vh");
    spy.rejected_key = "fishing.hand[0].left";
    tick();
    CHECK((!spy.flags.at("fishing.menu") && page.projected_ui.empty() && page.projected_ui_mask == 0u));
    spy.rejected_key = {};
    page.vertices.back().x += 1;
    tick();
    CHECK((!spy.flags.at("fishing.menu") && page.projected_ui.empty()));
    page.vertices.back().x -= 1;
    spy.bridge.SetViewportSize(1280, 800);
    tick();
    CHECK((spy.flags.at("fishing.menu") && page.projected_ui.size() == 2));
    spy.bridge.SetViewportSize(960, 800);
    tick();
    CHECK((!spy.flags.at("fishing.menu") && page.projected_ui.empty()));
    spy.bridge.SetViewportSize(1280, 720);
    tick();
    CHECK((spy.flags.at("fishing.menu") && page.projected_ui.size() == 2));
    spy.bridge.SetVanillaMode(true);
    tick();
    CHECK((page.projected_ui.empty() && page.projected_ui_mask == 0u));
    spy.bridge.SetVanillaMode(false);

    // The Rule pages switch palettes and retire the hand. A clipped cell must stay native.
    page.prims.pop_back();
    page.prims.back().clut = 0x7807;
    tick();
    CHECK(page.projected_ui == std::vector<usize>{1});
    CHECK(spy.labels.at("fishing.glyphs[0].rect") == "168 48 8 12");
    CHECK(spy.numbers.at("fishing.hand.size") == 0);
    page.prims.back().clip_x1 = 34;
    tick();
    CHECK((!spy.flags.at("fishing.menu") && page.projected_ui.empty()));
    page.prims.back().clip_x1 = 319;
    page.prims.back().clut = 0x7800;

    g_GameMode = GAME_MODE_FIELD;
    g_GameArea.area_id = AREA_ID_WYNDIA_WORLD_MAP;
    g_GameArea.request_flags = AREA_LOAD_FLAG_WORLD_MAP;
    spy.mask = ScreenMask(UiScreenId::WorldMap);
    tick();
    CHECK((spy.flags.at("world.menu") && page.projected_ui_mask == spy.mask));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(spy.mask));
    page.prims.back().bucket = psx::DrawBucket::SceneBack;
    tick();
    CHECK((!spy.flags.at("world.menu") && page.projected_ui.empty()));
    page.prims.back().bucket = psx::DrawBucket::GameUI;

    g_GameArea.area_id = AREA_ID_FAIRY_VILLAGE_176;
    g_GameArea.request_flags = AREA_LOAD_FLAG_FAIRY_VILLAGE;
    spy.mask = ScreenMask(UiScreenId::FairyVillage);
    g_SaveData.fairy_jobs[0].active = 1u;
    g_SaveData.scene_event.mode = 14;
    tick();
    CHECK((spy.flags.at("fairy.menu") && page.projected_ui_mask == spy.mask));
    // The resident card covers the food count. Uncover it on the next page.
    page.prims.push_back({.vertex_count = 4, .bucket = psx::DrawBucket::GameUI});
    tick();
    CHECK((!spy.flags.at("fairy.menu") && page.projected_ui.empty()));
    page.prims.pop_back();
    g_SaveData.scene_event.mode = 26;
    tick();
    CHECK((spy.flags.at("fairy.menu") && page.projected_ui_mask == spy.mask));
    g_SaveData.scene_event.mode = SCENE_EVENT_NONE;
    tick();
    CHECK((!spy.flags.at("fairy.menu") && page.projected_ui.empty()));
    g_SaveData.fairy_jobs[0].active = 0u;
    spy.mask = 0u;
    tick();
    spy.services.vfs = nullptr;
    spy.services.capability_flags &= ~sdk::kServiceCapVFS;
}

void CheckFishingAndFairyHUD(UiSpy& spy) {
    g_GameMode = GAME_MODE_FISHING;
    g_GameArea.area_id = AREA_ID_FISHING_RHAPALA;
    g_GameArea.request_flags = AREA_LOAD_FLAG_FISHING;
    g_SaveData.fishing_equipment = {ACCESSORY_WORM, 3u, ACCESSORY_WOODEN_ROD};
    g_Game.members[0].header.step = 2u;
    spy.TickField();
    CHECK(spy.shown == std::vector<Str>{"fishing_hud"});
    CHECK(spy.labels.at("fishing.state") == "Casting");
    CHECK(spy.flags.at("fishing.ready"));
    CHECK(spy.flags.at("fishing.native_layout"));
    CHECK_FALSE(spy.flags.at("fishing.menu"));
    CHECK(spy.numbers.at("fishing.lure_count") == 3);
    spy.mask = ScreenMask(UiScreenId::Fishing);
    g_Game.members[0].header.step = 4u;
    spy.TickField();
    CHECK(spy.labels.at("fishing.state") == "Hooked");
    g_SaveData.fishing_equipment.rod_id = 0u;
    spy.TickField();
    CHECK(std::ranges::contains(spy.hidden, "fishing_hud"));
    CheckAuxiliaryProjection(spy);

    g_GameMode = GAME_MODE_FIELD;
    g_GameArea.area_id = AREA_ID_FAIRY_VILLAGE_176;
    g_GameArea.request_flags = AREA_LOAD_FLAG_FAIRY_VILLAGE;
    g_SaveData.fairy_count = 17;
    g_SaveData.fairy_culture = 4u;
    g_SaveData.fairy_rooms[2][0] = FAIRY_ROOM_EXPLORER;
    g_SaveData.fairy_jobs[0].active = 1u;
    g_SaveData.fairy_jobs[1] = {
        .active = 1u, .type = 2u, .record_state = 1u, .copy_slot_state = 0u, .progress_anchor = 0u};
    spy.TickField();
    CHECK(spy.shown == std::vector<Str>{"fairy_village"});
    CHECK(spy.flags.at("fairy.native_layout"));
    CHECK(spy.numbers.at("fairy.population") == 2);
    CHECK(spy.numbers.at("fairy.culture") == 4);
    CHECK(spy.numbers.at("fairy.food") == 17);
    CHECK(spy.numbers.at("fairy.active_jobs") == 1);
    CHECK(spy.numbers.at("fairy.expeditions") == 1);
    spy.mask = ScreenMask(UiScreenId::FairyVillage);
    g_SaveData.fairy_jobs[1].record_state = 2u;
    spy.TickField();
    CHECK(spy.numbers.at("fairy.expeditions") == 0);
    spy.bridge.SetVanillaMode(true);
    spy.numbers.clear();
    spy.TickField();
    CHECK(spy.shown.empty());
    CHECK(spy.numbers.empty());
    CHECK(HookSystem::ReplacedUiScreensMask() == 0u);
}

void CheckFieldOverlays(UiSpy& spy) {
    const auto restore = ::core::raii::ScopeExit{
        [thread = g_SysThreads[0], area = g_GameArea, leader = g_Game.members[0], save = g_SaveData] {
            g_SaveData = save;
            g_Game.members[0] = leader;
            g_GameArea = area;
            g_SysThreads[0] = thread;
        }};
    g_SysThreads[0].entry = Game_UpdateMain;
    g_SaveData = {};
    spy.mask = 0u;
    g_GameMode = GAME_MODE_FIELD;
    g_GameArea.area_id = AREA_ID_YRAAL_WORLD_MAP;
    g_GameArea.request_flags = AREA_LOAD_FLAG_WORLD_MAP;
    g_Game.members[0].pos.x.fixed = TO_COORD_HALF(12);
    g_Game.members[0].pos.y.fixed = TO_COORD(24);
    g_Game.members[0].pos.z.fixed = TO_COORD(5);
    spy.TickField();
    CHECK(spy.shown == std::vector<Str>{"world_map"});
    CHECK(spy.flags.at("world.native_layout"));
    CHECK(spy.labels.at("world.region_name") == "Yraal");
    CHECK(spy.labels.at("world.coords") == "12, 24");
    CHECK_FALSE(spy.flags.at("world.desert_active"));
    spy.mask = ScreenMask(UiScreenId::WorldMap);
    g_GameArea.area_id = AREA_ID_DESERT_OF_DEATH_MAP;
    g_GameArea.request_flags = 0u;
    g_SaveData.desert.reserve = 83u;
    spy.TickField();
    CHECK(spy.flags.at("world.desert_active"));
    CHECK(spy.numbers.at("world.desert_water") == 83);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(spy.mask));
    CheckFishingAndFairyHUD(spy);
}

TEST_CASE("UiRmlBridge preserves host-opened screens, gates native UI suppression, and recognizes all 35 bosses") {
    UiSpy spy;
    spy.RecordVisibility();
    CHECK(HookSystem::ShouldSuppressNativeUiLayer(ScreenMask(UiScreenId::BattleHud)));
    for (const auto screen : {
             UiScreenId::Dialogue,
             UiScreenId::CampMenu,
             UiScreenId::Shop,
             UiScreenId::Fishing,
             UiScreenId::FairyVillage,
             UiScreenId::SaveBrowser,
             UiScreenId::Settings,
             UiScreenId::Title,
             UiScreenId::FieldHud,
         }) {
        CAPTURE(screen);
        CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(ScreenMask(screen)));
    }
    HookSystem::SetVanillaMode(true);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(ScreenMask(UiScreenId::BattleHud)));
    HookSystem::SetEnhancementPolicy(kEnhancedPolicy);
    spy.bridge.SetViewportSize(1280u, 720u);
    spy.Push({}, 1.0);
    spy.mask = ScreenMask(UiScreenId::Settings) | ScreenMask(UiScreenId::SaveBrowser) | ScreenMask(UiScreenId::Title);
    spy.Push({}, 2.0);
    spy.Push({}, 3.0);
    for (const auto& hidden : spy.hidden) {
        CHECK(hidden != "settings_and_mods");
        CHECK(hidden != "save_browser");
        CHECK(hidden != "title_screen");
    }
    CHECK(spy.labels.at("settings.resolution") == "1280x720");
    CheckTitleAndLoad(spy);

    // Canonical 35-boss encounter recognition including Myria (55) and Dragon Lord (52).
    const auto canonical_bosses = CanonicalBossEncounterIds();
    REQUIRE(canonical_bosses.size() == kAuthenticBossCount);
    CHECK(IsBossEncounterId(55u));
    CHECK(IsBossEncounterId(52u));

    spy.mask = ScreenMask(UiScreenId::BattleHud);
    WorldState battle_world{};
    battle_world.has_battle = true;
    battle_world.enemy_count = 1u;
    battle_world.enemies[0] = {.slot = 0u, .type = 1u, .hp = 1000u, .max_hp = 2000u};
    for (const u16 boss_id : canonical_bosses) {
        CHECK(IsBossEncounterId(boss_id));
        battle_world.encounter = boss_id;
        spy.Push(battle_world, 10.0);
        CHECK(spy.flags.at("battle.boss.active"));
    }

    constexpr std::array<u32, 8> kNonBossEncounters{{0u, 3u, 5u, 6u, 11u, 26u, 53u, 99u}};
    for (const u32 enc : kNonBossEncounters) {
        CHECK_FALSE(IsBossEncounterId(enc));
        battle_world.encounter = enc;
        spy.Push(battle_world, 11.0);
        CHECK_FALSE(spy.flags.at("battle.boss.active"));
    }
    CheckFieldOverlays(spy);
}

void CheckCampPanels(UiSpy& spy, const WorldState& world) {
    constexpr u32 kCamp = ScreenMask(UiScreenId::CampMenu);
    g_MenuStep = {MENU_START_STEP_MAIN, 0, 0};
    g_MenuSelectRow = 2;
    g_UIPanelTasks[9].active = 0;
    spy.Push(world);
    CHECK(spy.mask == 0);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kCamp));
    g_UIPanelTasks[9].active = 1;
    g_UIPanelTasks[9].mode = MENU_START_MODE_CAMP_ICONS;
    g_UIPanelTasks[9].state = 0;
    g_UIPanelTasks[9].pos.vy = 42;
    spy.Push(world);
    CHECK(spy.mask == kCamp);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kCamp));
    CHECK_FALSE(spy.flags.at("menu.text_layout"));
    CHECK_FALSE(spy.flags.at("camp.ready"));
    CHECK(spy.numbers.at("camp.tiles.size") == 0);
    CHECK(spy.flags.at("camp.commands[2].selected"));
    CHECK(spy.labels.at("camp.abilities[0].name") == "TestSpell");
    CHECK(spy.numbers.at("camp.abilities[0].ap_cost") == 9);
    DisplayPageBuffer page{};
    page.prims.emplace_back();
    page.prims.push_back(
        {.vertex_count = 4, .textured = true, .tpage = 30, .clut = 0x7809, .bucket = psx::DrawBucket::GameUI});
    page.vertices = {{.x = 184, .y = 42, .u = 232, .v = 208},
                     {.x = 200, .y = 42, .u = 248, .v = 208},
                     {.x = 184, .y = 58, .u = 232, .v = 224},
                     {.x = 200, .y = 58, .u = 248, .v = 224}};
    spy.bridge.SetViewportSize(640, 480);
    const auto project = [&] { spy.Push(world, 0, {}, nullptr, &page); };
    project();
    CHECK(page.projected_ui.empty());
    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = sizeof(vfs);
    vfs.stat_file = [](void*, const char* path, sdk::FileStat* info) {
        *info = {.size = 1, .is_directory = false, .exists = StrView{path} == "legacy-cooked/ui/chrome/camp_cells.png"};
        return true;
    };
    spy.services.capability_flags |= sdk::kServiceCapVFS;
    spy.services.vfs = &vfs;
    project();
    CHECK((page.projected_ui_mask == kCamp && page.projected_ui == std::vector<usize>{1}));
    CHECK(spy.labels.at("camp.tiles[0].rect") == "0 0 16 16");
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kCamp));

    // The master and Shisu menus share the displayed hand, not the camp panel union.
    vfs.stat_file = [](void*, const char* path, sdk::FileStat* info) {
        *info = {.size = 1, .is_directory = false, .exists = StrView{path} == "ui/chrome/cursor_hand.png"};
        return true;
    };
    const auto original_page = page;
    page.prims.back().bucket = psx::DrawBucket::TopFade;
    page.prims.back().tpage = 15;
    page.prims.back().clut = 0x7802;
    page.vertices = {{.x = 66, .y = 48, .u = 204, .v = 156},
                     {.x = 90, .y = 48, .u = 228, .v = 156},
                     {.x = 66, .y = 60, .u = 204, .v = 168},
                     {.x = 90, .y = 60, .u = 228, .v = 168}};
    for (const auto mode : {GAME_MODE_ABILITY_MENU, GAME_MODE_SHISU}) {
        g_GameMode = mode;
        project();
        CHECK((page.projected_ui_mask == kCamp && page.projected_ui == std::vector<usize>{1}));
        CHECK(spy.labels.at("camp.tiles[0].src") == "game://ui/cursor_hand.png");
        CHECK((spy.numbers.at("camp.tiles[0].x") == 66 && spy.numbers.at("camp.commands.size") == 0));
        CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kCamp));
    }
    page = original_page;
    g_GameMode = GAME_MODE_MENU;
    vfs = MenuAtlasVfs();

    // Disabling only the document overlay leaves the enhanced host rendering.
    auto policy = kEnhancedPolicy;
    policy.rmlui_overlay = false;
    spy.bridge.SetEnhancementPolicy(policy);
    spy.hidden.clear();
    project();
    CHECK(spy.hidden == std::vector<Str>{"camp_menu"});
    CHECK((spy.mask == 0u && page.projected_ui_mask == 0u && page.projected_ui.empty()));
    spy.hidden.clear();
    project();
    CHECK(spy.hidden.empty());
    spy.bridge.SetEnhancementPolicy(kEnhancedPolicy);
    spy.shown.clear();
    project();
    CHECK(spy.shown == std::vector<Str>{"camp_menu"});
    project();
    CHECK((spy.mask == kCamp && page.projected_ui_mask == kCamp && page.projected_ui == std::vector<usize>{1}));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kCamp));

    page.vertices.back().x += 4;
    project();
    CHECK((page.projected_ui.empty() && page.projected_ui_mask == 0));
    page.vertices.back().x -= 4;
    spy.rejected_key = "camp.tiles[0].rect";
    project();
    CHECK((page.projected_ui.empty() && page.projected_ui_mask == 0));
    CHECK_FALSE(spy.flags.at("camp.ready"));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kCamp));
    spy.rejected_key = {};
    spy.services.vfs = nullptr;
    spy.services.capability_flags &= ~sdk::kServiceCapVFS;

    auto& panel = g_UIPanelTasks[MENU_START_PANEL_ITEMS];
    panel.active = 1;
    panel.mode = MENU_START_MODE_INVENTORY;
    panel.v.items = {0, 0, ITEM_CATEGORY_ITEM, 0, 30};
    g_SaveData.inventory_ids[0][30] = 1;
    g_SaveData.inventory_counts[0][30] = 4;
    g_MenuStep = {MENU_START_STEP_ITEMS, 3, 0};
    spy.Push(world);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kCamp));
    CHECK(spy.labels.at("camp.items[0].name") == "Test Leaf");
    CHECK(spy.numbers.at("camp.items[0].qty") == 4);
    CHECK(spy.flags.at("camp.items[0].selected"));
    g_SaveData.inventory_ids[0][30] = 2;
    spy.Push(world);
    CHECK(spy.numbers.at("camp.items.size") == 0);

    auto& hero = g_SaveData.characters[CHAR_INDEX_RYU];
    hero.equip.accessories[1] = ACCESSORY_SPIRIT_RING;
    g_MenuStep = {MENU_START_STEP_EQUIP, 5, 0};
    panel.mode = MENU_START_MODE_EQUIP_COMPARE;
    panel.v.items = {0, 0, EQUIP_SLOT_ACCESSORY_2, 0, 0};
    spy.Push(world);
    CHECK(spy.numbers.at("camp.equipment.size") == EQUIP_SLOT_COUNT);
    CHECK(spy.numbers.at("camp.equipment[5].id") == ACCESSORY_SPIRIT_RING);
    CHECK(spy.flags.at("camp.equipment[5].selected"));
    hero.abilities.assist[3] = 1;
    g_MenuStep = {MENU_START_STEP_SKILLS, 4, 0};
    g_UIPanelTasks[16].active = 1;
    g_UIPanelTasks[16].mode = MENU_START_MODE_ABILITIES;
    g_UIPanelTasks[16].v.abilities = {0, 0, 0, ABILITY_TYPE_ASSIST, 3};
    spy.Push(world);
    CHECK(spy.numbers.at("camp.abilities[0].ap_cost") == 5);
    CHECK(spy.flags.at("camp.abilities[0].selected"));
    g_UIPanelTasks[16].v.abilities.member = 1;
    spy.Push(world);
    CHECK(spy.mask == 0);
}

void CheckShopTransactions(UiSpy& spy, const WorldState& world, ShopStock& stock) {
    constexpr u32 kShop = ScreenMask(UiScreenId::Shop);
    g_GameMode = GAME_MODE_SHOP;
    g_MenuStep = {2, 2, 1};
    g_ShopStockParam = 0;
    auto& buy = g_UIPanelTasks[8];
    buy.active = 1;
    buy.item_table = reinterpret_cast<u8*>(&stock);
    buy.v.stock = {0, 0, 0, 80, 0};
    g_SaveData.inventory_ids[0][30] = 1;
    spy.Push(world);
    CHECK(spy.mask == kShop);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kShop));
    CHECK(spy.labels.at("shop.items[0].name") == "Test Leaf");
    CHECK(spy.numbers.at("shop.items[0].price") == 100);
    CHECK(spy.numbers.at("shop.items[0].count") == 4);
    g_ShopItemPrice = 77;
    g_ShopItemCount = 3;
    g_MenuStep.state = 3;
    spy.Push(world);
    CHECK(spy.flags.at("shop.confirm_open"));
    CHECK(spy.numbers.at("shop.total") == 231);
    g_MenuStep = {2, 3, 1};
    g_ShopSellOnlyMode = 0;
    g_UIPanelTasks[7].active = 1;
    g_UIPanelTasks[7].v.items = {0, 0, ITEM_CATEGORY_ITEM, 0, 30};
    spy.Push(world);
    CHECK(spy.numbers.at("shop.items[0].price") == 62);
    CHECK_FALSE(spy.flags.at("shop.confirm_open"));
    g_MenuStep.step = 3;
    spy.Push(world);
    CHECK(spy.mask == 0);
    CHECK(spy.numbers.at("shop.items.size") == 0);
    spy.bridge.SetVanillaMode(true);
    spy.numbers.clear();
    spy.flags.clear();
    g_MenuStep.step = 2;
    spy.Push(world);
    CHECK(spy.mask == 0);
    CHECK((spy.numbers.empty() && spy.flags.empty()));
}

TEST_CASE("Camp and shop bindings follow native cursors and preserve interactive native panels") {
    std::array<Item, 2> items{};
    std::array<Ability, 2> spells{};
    std::array<ShopStock, 1> shops{};
    UiSpy spy;
    spy.RecordVisibility();
    const auto restore = ::core::raii::ScopeExit{
        [thread = g_SysThreads[0], phase = g_MenuStep, panels = std::to_array(g_UIPanelTasks), save = g_SaveData,
         party_size = g_Game.party_size, command = g_MenuSelectRow, shop_id = g_ShopStockParam, price = g_ShopItemPrice,
         quantity = g_ShopItemCount, sell_only = g_ShopSellOnlyMode] {
            g_SysThreads[0] = thread;
            g_MenuStep = phase;
            std::ranges::copy(panels, g_UIPanelTasks);
            g_SaveData = save;
            g_Game.party_size = party_size;
            g_MenuSelectRow = command;
            g_ShopStockParam = shop_id;
            g_ShopItemPrice = price;
            g_ShopItemCount = quantity;
            g_ShopSellOnlyMode = sell_only;
        }};
    std::ranges::copy("Test" T_SP "Leaf", items[1].name);
    items[1].price = 125;
    std::ranges::copy("TestSpell", spells[1].name);
    spells[1].cost = 9;
    shops[0].item_count = 1;
    shops[0].slots[0] = {ITEM_CATEGORY_ITEM, 1};
    HookSystem::TableBases::Set("items", items.data());
    HookSystem::TableCounts::Set("items", items.size());
    HookSystem::TableBases::Set("spells", spells.data());
    HookSystem::TableCounts::Set("spells", spells.size());
    HookSystem::TableBases::Set("shops", shops.data());
    HookSystem::TableCounts::Set("shops", shops.size());

    WorldState world{};
    world.party_count = 1;
    world.party[0] = {.id = CHAR_ID_RYU_YOUNG, .level = 1, .max_hp = 25};
    g_SysThreads[0].entry = Game_UpdateMain;
    g_GameMode = GAME_MODE_MENU;
    g_GameEntrySubstate = 1;
    g_Game.party_size = 1;
    g_SaveData = {};
    g_SaveData.party.order[PARTY_ORDER_FIELD][0] = CHAR_ID_RYU_YOUNG;
    g_SaveData.ability_stock[2] = 1;
    CheckCampPanels(spy, world);
    CheckShopTransactions(spy, world, shops[0]);
}

void CheckSnapshotSentinel() {
    const ExtendedEntity* live = ActiveExtendedState().FindEntity("sentinel.live");
    REQUIRE(live != nullptr);
    CHECK(live->stats.hp == 4321);
    CHECK(ActiveExtendedState().GetInventoryCount(77u) == 9);
    CHECK(ActiveExtendedState().FindEntity("snap.other") == nullptr);
}

constexpr auto kTestSceneChunk = psx::MakeChunkID('S', 'C', 'E', 'N');

struct SnapshotFixture {
    std::span<const u8> envelope;
    std::span<const u8> meta;
    std::span<const u8> ext;
    psx::ResumeSites sites;
    std::span<const u8> kernel;

    std::vector<u8> WithInvalidChunk(psx::ChunkID broken) const {
        constexpr std::array<u8, 1> kSavedScratch{1u};
        const FieldEnvironment saved_env{.area_id = 99u};
        psx::SnapshotWriter writer(50u, 0u);
        REQUIRE(writer.AddChunk(psx::kChunkMeta, meta) == psx::SnapshotError::Ok);
        REQUIRE(writer.AddChunk(psx::MakeChunkID('E', 'X', 'T', 'D'), ext) == psx::SnapshotError::Ok);
        REQUIRE(writer.AddChunk(psx::kChunkCoros, sites) == psx::SnapshotError::Ok);
        REQUIRE(writer.AddChunk(psx::kChunkScratch, kSavedScratch) == psx::SnapshotError::Ok);
        if (broken != kTestSceneChunk) REQUIRE(writer.AddPod(kTestSceneChunk, saved_env) == psx::SnapshotError::Ok);
        if (broken == psx::kChunkKernel) {
            const std::vector<u8> malformed(kernel.size(), 0xFFu);
            REQUIRE(writer.AddChunk(broken, malformed) == psx::SnapshotError::Ok);
        } else {
            REQUIRE(writer.AddChunk(psx::kChunkKernel, kernel) == psx::SnapshotError::Ok);
            REQUIRE(writer.AddPod(broken, 0xFFFFFFFFu) == psx::SnapshotError::Ok);
        }
        const auto inner = writer.Finish();
        std::vector<u8> outer(envelope.begin(), envelope.end());
        AppendU32Le(outer, static_cast<u32>(inner.size()));
        outer.insert(outer.end(), inner.begin(), inner.end());
        return outer;
    }
};

void CheckRejectedBootChunks(::core::ByteSpan snapshot, VideoBridge& video) {
    const auto inner_reader = ReadModuleArchive(snapshot);
    const auto meta_chunk = inner_reader.FindChunk(psx::kChunkMeta);
    const auto ext_chunk = inner_reader.FindChunk(psx::MakeChunkID('E', 'X', 'T', 'D'));
    REQUIRE((meta_chunk.has_value() && ext_chunk.has_value()));

    // Use a real resumable fiber and a valid checksum to isolate each decoder's rejection.
    REQUIRE(psx::StartGame([] {
        psx::SetResumeSite(psx::kGameLoopSites.front());
        psx::YieldAtVSync();
    }));
    const auto finish = ::core::raii::ScopeExit{[] { psx::ShutdownKernel(); }};
    REQUIRE(psx::ResumeGame());
    const auto sites = psx::CurrentResumeSites();
    REQUIRE(sites.has_value());
    std::vector<u8> kernel;
    REQUIRE(psx::CaptureVSyncSnapshot(kernel));
    REQUIRE(psx::ValidateVSyncSnapshot(kernel));
    OverlayRegistry overlays;
    FieldEnvironment original_env{};
    original_env.area_id = 24u;
    original_env.frame = 123u;
    video.SetSceneLayer(psx::SceneLayer::World, original_env);
    const auto prefix = snapshot.first(kModuleEnvelopeBytes - sizeof(u32));
    const SnapshotFixture fixture{
        .envelope = {reinterpret_cast<const u8*>(prefix.data()), prefix.size()},
        .meta = meta_chunk->data,
        .ext = ext_chunk->data,
        .sites = *sites,
        .kernel = kernel,
    };
    bool booted = true;
    bool unbooted = false;
    u64 out_ticks = 777u;
    std::array<u8, 1> live_scratch{};
    const ModuleLoadTarget target{
        .booted = &booted,
        .scratchpad = live_scratch,
        .overlays = &overlays,
        .video =
            {
                .user_data = &video,
                .stage_scene = [](void* ud,
                                  std::span<const u8> data) { return static_cast<VideoBridge*>(ud)->StageScene(data); },
            },
        .out_tick_count = &out_ticks,
    };
    constexpr std::array kBrokenChunks{
        psx::kChunkImages, psx::kChunkKernel, psx::kChunkGPUExt,      psx::kChunkCd,
        psx::kChunkSnd,    psx::kChunkXa,     psx::kChunkMemCard,     psx::kChunkSPU,
        psx::kChunkLowRam, psx::kChunkVRAM,   psx::kChunkSceneOwners, kTestSceneChunk,
    };
    for (const auto& broken : kBrokenChunks) {
        CAPTURE((StrView{broken.bytes.data(), broken.bytes.size()}));
        const auto outer = fixture.WithInvalidChunk(broken);
        const auto bytes = std::as_bytes(std::span{outer});
        if (broken == psx::kChunkImages) {
            CHECK_FALSE(LoadDecompSnapshot(bytes, ModuleLoadTarget{.booted = &unbooted, .out_tick_count = &out_ticks}));
        }
        CHECK_FALSE(LoadDecompSnapshot(bytes, target));
        CHECK(video.LastFieldEnvironment().area_id == original_env.area_id);
        CHECK(live_scratch.front() == 0u);
        CHECK(out_ticks == 777u);
        CheckSnapshotSentinel();
    }
}

void CheckRejectedVideoPackets(VideoBridge& video) {
    FieldEnvironment bad_env{};
    bad_env.area_id = 99u;
    bad_env.frame = 999u;
    std::vector<u8> bad_vbp1(sizeof(FieldEnvironment), 0u);
    bad_env.combatant_count = static_cast<u8>(bad_env.combatants.size() + 1u);
    std::memcpy(bad_vbp1.data(), &bad_env, sizeof(FieldEnvironment));
    CHECK_FALSE(video.StageScene(bad_vbp1));
    bad_env.combatant_count = 0u;
    std::memcpy(bad_vbp1.data(), &bad_env, sizeof(FieldEnvironment));
    AppendU32Le(bad_vbp1, 0xDEADBEEFu); // invalid magic
    CHECK_FALSE(video.StageScene(bad_vbp1));
    video.RestoreScene(bad_vbp1);
    CHECK((video.LastFieldEnvironment().area_id == 24u && video.LastFieldEnvironment().frame == 123u));

    std::vector<u8> trunc_vbp1(sizeof(FieldEnvironment), 0u);
    std::memcpy(trunc_vbp1.data(), &bad_env, sizeof(FieldEnvironment));
    AppendU32Le(trunc_vbp1, 0x56425031u); // "VBP1"
    AppendU32Le(trunc_vbp1, 100u);        // claims 100 vertices but truncates immediately
    CHECK_FALSE(video.StageScene(trunc_vbp1));
    video.RestoreScene(trunc_vbp1);
    CHECK((video.LastFieldEnvironment().area_id == 24u && video.LastFieldEnvironment().frame == 123u));
}

TEST_CASE("Rejected LoadDecompSnapshot and VideoBridge::RestoreScene leave live state untouched") {
    const auto cleanup = ::core::raii::ScopeExit{[] { ResetExtendedState(); }};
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

    auto bad_meta = valid_unbooted_snap;
    ChangeSnapshotBuild(bad_meta);
    bool unbooted = false;
    u64 out_ticks = 777u;
    CHECK_FALSE(LoadDecompSnapshot(bad_meta, ModuleLoadTarget{.booted = &unbooted, .out_tick_count = &out_ticks}));
    CHECK(out_ticks == 777u);
    CheckSnapshotSentinel();

    // A valid unbooted save lacks the coroutine state required by a running game.
    bool booted = true;
    CHECK_FALSE(
        LoadDecompSnapshot(valid_unbooted_snap, ModuleLoadTarget{.booted = &booted, .out_tick_count = &out_ticks}));
    CHECK(out_ticks == 777u);
    CheckSnapshotSentinel();

    VideoBridge video;
    CheckRejectedBootChunks(valid_unbooted_snap, video);
    CheckRejectedVideoPackets(video);
}

TEST_CASE("VramTextureCache tracks palette changes, bounds resident slots and reuses evicted texture IDs") {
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

    // A blank index page samples only palette entry zero. The other entry must not affect STP coverage.
    constexpr psx::VideoRect kPaletteRect{0, 256, 2, 2};
    std::array<u32, 2> rows{std::bit_cast<u32>(std::array<u16, 2>{0x001Fu, 0x8000u}), 0u};
    const auto resolve_palette = [&](u64 frame) {
        REQUIRE(default_cache.LoadRect(kPaletteRect, rows.data()));
        return default_cache.ResolveTexture(services, 0u, 256u << 6u, psx::GPURegisters::kDefaultWindow,
                                            StpMaskMode::Stp0Only, {}, frame);
    };
    const auto initial = resolve_palette(1u);
    REQUIRE(initial.has_value());
    CHECK((initial->has_stp0 && !initial->has_stp1));
    REQUIRE(resolve_palette(2u).has_value());
    rows[1] = 1u;
    REQUIRE(resolve_palette(3u).has_value());
    CHECK(default_cache.Uploads() == 1u);
    rows[0] = 0x80008000u;
    const auto changed = resolve_palette(4u);
    REQUIRE(changed.has_value());
    CHECK((!changed->has_stp0 && changed->has_stp1));
    CHECK(default_cache.Uploads() == 2u);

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

TEST_CASE("Live dialogue follows native rows, commits the chosen row before confirm and releases incomplete prompts") {
    const auto saved_thread = g_SysThreads[0];
    const auto saved_message = g_UIMessageState;
    const auto saved_panel = g_UIPanelTasks[0];
    const auto saved_choice_panel = g_UIPanelTasks[1];
    const auto saved_style = g_SaveData.window_style;
    g_UIPanelTasks[0] = {};
    g_UIPanelTasks[1] = {};
    g_SaveData.window_style = 0;
    const auto saved_frame = g_FrameCount;
    const auto saved_buffer = g_GfxBufferIndex;
    HookSystem::ResetAll();
    HookSystem::SetEnhancementPolicy(kEnhancedPolicy);
    g_SysThreads[0].entry = Game_UpdateMain;
    g_GameMode = GAME_MODE_MESSAGE;
    g_UIMessageState = {};

    constexpr u32 kDialogue = 1u << static_cast<u32>(UiScreenId::Dialogue);
    struct Prompt {
        Str body, second, rect, panel_rect, atlas;
        i64 panels = 0, hand_x = 0, hand_y = 0;
        bool pixel_panel = false, can_advance = false, marker = false;
        i64 marker_x = 0, marker_y = 0;
        std::vector<::core::byte> latin, panel, hand, wait, status, page, scale;
        const auto& Image(StrView path) const {
            if (path == "ui/resolved/latin.image") return page;
            if (path == "ui/resolved/latin.scale") return scale;
            if (path.ends_with("battle_status.png")) return status;
            if (path.ends_with("wait_marker.png")) return wait;
            if (path.ends_with("cursor_hand.png")) return hand;
            return path.ends_with("latin.png") ? latin : panel;
        }
        i64 glyphs = 0, x = 0, y = 0;
        i64 count = 0, selected = 0;
        bool ready = false;
        bool reject_row = false;
    } prompt;
    sdk::UIServiceTable ui{};
    ui.abi_version = sdk::kContractABIVersion;
    ui.struct_size = sizeof(ui);
    ui.get_replaced_ui_screens_mask = [](void*) -> u32 { return kDialogue; };
    ui.set_value = [](void* host, const char* key, const sdk::UIValue* value) {
        auto& view = *static_cast<Prompt*>(host);
        const StrView path{key};
        if (path == "dialogue.atlas") view.atlas = value->text;
        if (path == "dialogue.body") view.body = value->text;
        if (path == "dialogue.panel_rect") view.panel_rect = value->text;
        if (path == "dialogue.panels.size") view.panels = value->integer;
        if (path == "dialogue.hand_x") view.hand_x = value->integer;
        if (path == "dialogue.hand_y") view.hand_y = value->integer;
        if (path == "dialogue.pixel_panel") view.pixel_panel = value->flag;
        if (path == "dialogue.marker") view.marker = value->flag;
        if (path == "dialogue.marker_x") view.marker_x = value->integer;
        if (path == "dialogue.marker_y") view.marker_y = value->integer;
        if (path == "dialogue.can_advance") view.can_advance = value->flag;
        if (path == "dialogue.glyphs.size") view.glyphs = value->integer;
        if (path == "dialogue.glyphs[1].rect") view.rect = value->text;
        if (path == "dialogue.glyphs[1].x") view.x = value->integer;
        if (path == "dialogue.glyphs[1].y") view.y = value->integer;
        if (path == "dialogue.choices[1]") {
            if (view.reject_row) return false;
            view.second = value->text;
        }
        if (path == "dialogue.choices.size") view.count = value->integer;
        if (path == "dialogue.choice_index") view.selected = value->integer;
        if (path == "dialogue.ready") view.ready = value->flag;
        return true;
    };
    sdk::HostServiceTable services{};
    services.abi_version = sdk::kContractABIVersion;
    services.struct_size = sizeof(services);
    services.capability_flags = sdk::kServiceCapUI;
    services.host = &prompt;
    services.ui = &ui;
    UiRmlBridge bridge;
    bridge.Attach(nullptr);
    auto tick = [&] { bridge.PushFrameBindings(&services, {}, 0.0, "Unrelated banner"); };
    tick();
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kDialogue));

    auto next_frame = [&] {
        g_GfxBufferIndex ^= 1;
        ++g_FrameCount;
        tick();
    };
    std::array<u8, 9> text{STRING_BOX, 0, 'T', STRING_NEWLINE, STRING_BACKSPACE, STRING_SPACE, 'A', STRING_BOXEND, 0};
    g_UIMessageState.entry = text.data();
    g_UIPanelTasks[0].active = 1;
    g_UIPanelTasks[0].state = 2;
    g_UIPanelTasks[0].pos.vx = 104 << 4;
    g_UIPanelTasks[0].pos.vy = 170 << 4;
    g_UIPanelTasks[0].u.grow.w = 200 << 4;
    g_UIPanelTasks[0].u.grow.h = 54 << 4;
    bridge.SetViewportSize(960, 720);
    g_UIMessageWindow.origin.x = 114;
    g_UIMessageWindow.origin.y = 176;
    g_UIMessageState.index = 1;
    g_UIMessageWindow.text.x = 122;
    g_UIMessageWindow.text.y = 176;
    tick();
    tick();
    CHECK((!prompt.ready && prompt.body.empty() && prompt.glyphs == 0));
    g_UIMessageState.index = 2;
    g_UIMessageWindow.text.x = 114;
    g_UIMessageWindow.text.y = 190;
    next_frame();
    CHECK((!prompt.ready && prompt.body == "T" && prompt.glyphs == 1));
    g_UIMessageState.index = 4;
    g_UIMessageWindow.text.x = 130;
    next_frame();
    CHECK((prompt.body == "T\n\"" && prompt.glyphs == 2));
    CHECK((prompt.x == 106 && prompt.y == 191 && prompt.rect == "24 36 8 12"));
    g_UIMessageState.state = MESSAGE_STATE_BOX_END;
    next_frame();
    CHECK((!prompt.ready && prompt.body == "T\n\" A" && prompt.glyphs == 3));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kDialogue));
    g_UIMessageState.state = MESSAGE_STATE_END;
    next_frame();
    CHECK_FALSE(prompt.ready); // Missing art keeps both timed and manual prompts native.
    g_UIMessageState.flags = FRONTEND_FLAG_SELECTION;
    next_frame();
    CHECK((!prompt.ready && prompt.body.empty() && prompt.glyphs == 0));

    std::array<u8, 5> end{'T', 'e', 's', 't', STRING_END};
    g_UIMessageState.flags = 0;
    g_UIMessageState.entry = end.data();
    g_UIMessageState.state = MESSAGE_STATE_END;
    g_UIMessageWindow.text.x = 146;
    g_UIMessageWindow.text.y = 176;
    next_frame();
    CHECK_FALSE(prompt.ready);
    next_frame();
    CHECK((!prompt.ready && prompt.body == "Test" && prompt.count == 0));
    // Exercise image validation with empty in-memory buffers of the required dimensions.
    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = sizeof(vfs);
    vfs.stat_file = [](void* host, const char* path, sdk::FileStat* info) {
        info->exists = StrView{path}.starts_with("legacy-cooked/") || StrView{path}.starts_with("ui/resolved/latin.");
        info->size = static_cast<Prompt*>(host)->Image(path).size();
        return true;
    };
    vfs.read_file = [](void* host, const char* path, u8* out, usize capacity, usize* size) {
        const auto& image = static_cast<Prompt*>(host)->Image(path);
        if (capacity < image.size()) return false;
        std::memcpy(out, image.data(), image.size());
        *size = image.size();
        return true;
    };
    services.vfs = &vfs;
    services.capability_flags |= sdk::kServiceCapVFS;
    prompt.latin = ::core::EncodePNG(248, 96, std::vector<::core::byte>(248 * 96 * 4)).value();
    prompt.panel = prompt.latin;
    tick();
    CHECK_FALSE(prompt.ready);
    prompt.panel = ::core::EncodePNG(16, 16, std::vector<::core::byte>(16 * 16 * 4)).value();
    tick();
    CHECK((prompt.ready && prompt.pixel_panel && prompt.can_advance && prompt.panel_rect == "0 0 200 54"));
    CHECK(HookSystem::ShouldSuppressNativeUiLayer(kDialogue));

    // Repeated bindings use the currently displayed sprite, including the blink-off interval.
    g_UIMessageState.state = MESSAGE_STATE_PAGE;
    tick();
    CHECK_FALSE(prompt.ready);
    DisplayPageBuffer page{};
    auto quad = [&](u16 tpage, u16 clut, RecordedVertex a, RecordedVertex b) {
        page.prims.push_back({.first_vertex = static_cast<u32>(page.vertices.size()),
                              .vertex_count = 4,
                              .textured = clut != 0,
                              .semi = true,
                              .tpage = tpage,
                              .clut = clut,
                              .bucket = psx::DrawBucket::GameUI});
        page.vertices.insert(page.vertices.end(), {a, {}, {}, b});
    };
    for (int i = 0; i < 9; ++i) quad(5, 0, {}, {});
    quad(15, 0x7841, {.x = 104, .y = 170}, {.x = 305, .y = 225, .u = 200, .v = 54});
    for (usize i = 0; i < 4; ++i) {
        const int tile = end[i] - TEXT_FONT_FIRST_CHAR;
        const float x = 114.0f + static_cast<float>(i * 8);
        const auto u = static_cast<float>(tile % TEXT_FONT_COLS * 8);
        const auto row = tile / TEXT_FONT_COLS;
        const auto v = static_cast<float>(72 + row * 12);
        quad(47, 0x7800, {.x = x, .y = 177, .u = u, .v = v}, {.x = x + 8, .y = 189, .u = u + 8, .v = v + 12});
    }
    const auto present = [&] { bridge.PushFrameBindings(&services, {}, 0.0, {}, nullptr, &page); };
    present();
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kDialogue)); // Missing marker art.
    prompt.wait = ::core::EncodePNG(8, 8, std::vector<::core::byte>(8 * 8 * 4)).value();
    present();
    CHECK((prompt.ready && prompt.can_advance && !prompt.marker));
    quad(47, 0x780c, {.x = 200, .y = 188, .u = 208, .v = 248}, {.x = 208, .y = 196, .u = 216, .v = 256});
    present();
    CHECK((prompt.ready && prompt.marker && prompt.marker_x == 200 && prompt.marker_y == 188));
    page.prims.back().clip_x1 = 203;
    present();
    CHECK((!prompt.ready && !HookSystem::ShouldSuppressNativeUiLayer(kDialogue)));
    page.prims.back().clip_x1 = 207;
    present();
    CHECK((prompt.ready && prompt.marker));
    page.prims.back().clut = 0x7801;
    present();
    CHECK((!prompt.ready && !HookSystem::ShouldSuppressNativeUiLayer(kDialogue)));
    page.prims.pop_back();
    present();
    CHECK((prompt.ready && !prompt.marker));

    // A colored run must agree with the visible page, including its return to the default palette.
    std::array<u8, 8> highlighted{'T', STRING_COLOR, STRING_COLOR_RED, 'e', STRING_NOCOLOR, 's', 't', STRING_END};
    g_UIMessageState.entry = highlighted.data();
    next_frame();
    next_frame();
    present();
    CHECK_FALSE(prompt.ready);
    auto& accent = page.prims[page.prims.size() - 3];
    accent.clut = 0x7802;
    present();
    CHECK_FALSE(prompt.ready);
    prompt.status = ::core::EncodePNG(256, 712, std::vector<::core::byte>(256 * 712 * 4)).value();
    present();
    CHECK((prompt.ready && prompt.body == "Test" && prompt.atlas == "game://ui/battle_status.png"));
    CHECK(prompt.rect == "176 188 8 12");
    accent.clut = 0x7803;
    present();
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kDialogue));
    accent.clut = 0x7800;
    g_UIMessageState.entry = end.data();
    next_frame();
    next_frame();
    present();
    CHECK((prompt.ready && prompt.atlas == "game://ui/latin.png" && prompt.rect == "176 12 8 12"));
    prompt.page = ::core::EncodePNG(1024, 512, std::vector<::core::byte>(1024 * 512 * 4)).value();
    prompt.scale = {::core::byte{4}};
    bridge.Attach(nullptr);
    next_frame();
    next_frame();
    present();
    CHECK((prompt.ready && prompt.rect == "176 84 8 12"));
    highlighted[2] = 7;
    accent.clut = 0x7807;
    g_UIMessageState.entry = highlighted.data();
    next_frame();
    next_frame();
    present();
    CHECK((prompt.ready && prompt.atlas == "game://ui/latin.png" && prompt.rect == "176 20 8 12"));
    accent.clut = 0x7800;
    g_UIMessageState.entry = end.data();
    next_frame();
    next_frame();

    g_UIMessageState.state = MESSAGE_STATE_BOX_END;
    tick();
    CHECK((prompt.ready && prompt.pixel_panel && !prompt.can_advance));
    bridge.SetViewportSize(1280, 720);
    tick();
    CHECK_FALSE(prompt.ready);
    present();
    CHECK((prompt.ready && prompt.pixel_panel && HookSystem::ShouldSuppressNativeUiLayer(kDialogue)));
    auto policy = kEnhancedPolicy;
    policy.widescreen = false;
    HookSystem::SetEnhancementPolicy(policy);
    present();
    CHECK((!prompt.ready && !HookSystem::ShouldSuppressNativeUiLayer(kDialogue)));
    HookSystem::SetEnhancementPolicy(kEnhancedPolicy);
    bridge.SetViewportSize(1280, 800);
    present();
    CHECK((prompt.ready && prompt.pixel_panel && HookSystem::ShouldSuppressNativeUiLayer(kDialogue)));
    bridge.SetViewportSize(960, 800);
    present();
    CHECK((!prompt.ready && !HookSystem::ShouldSuppressNativeUiLayer(kDialogue)));
    bridge.SetViewportSize(960, 720);
    g_SaveData.window_style = 1;
    tick();
    CHECK_FALSE(prompt.ready);
    g_SaveData.window_style = 0;
    g_UIMessageState.state = MESSAGE_STATE_END;
    end[1] = STRING_VAR;
    next_frame();
    CHECK((!prompt.ready && prompt.glyphs == 0));

    auto& observer = ActiveTextI18nBridge();
    const bool vanilla = observer.IsVanillaMode();
    observer.SetVanillaMode(false);
    g_UIMessageState.flags = FRONTEND_FLAG_TIMER_ACTIVE;
    auto expanded = [&](int palette) {
        g_UIMessageWindow.text.x = 114;
        for (const u8 c : std::array<u8, 4>{'T', '1', STRING_SPACE, '2'}) {
            CHECK_FALSE(
                observer.Draw(end.data(), g_UIMessageWindow.text.x, 177, c, HOOK_TEXT_NORMAL, palette, GFX_LAYER_UI));
            g_UIMessageWindow.text.x += TEXT_GLYPH_WIDTH;
        }
        next_frame();
    };
    expanded(0);
    CHECK_FALSE(prompt.ready);
    expanded(1);
    CHECK((prompt.ready && prompt.body == "T1 2" && prompt.glyphs == 3));
    next_frame();
    CHECK_FALSE(prompt.ready); // The displayed run has a nonstandard palette.
    next_frame();
    CHECK_FALSE(prompt.ready); // Never reuse a previous run after its frame.
    const auto observe_cell = [&] {
        (void)observer.Draw(end.data(), g_UIMessageWindow.text.x, 177, 'A', HOOK_TEXT_NORMAL, 0, GFX_LAYER_UI);
    };
    const fixtures::AllocationCounter recording;
    for (int i = 0; i < TEXT_LENGTH_MAX; ++i) observe_cell();
    const auto recording_allocations = recording.Finish();
    CHECK(recording_allocations == 0u);
    CHECK(observer.DialogueCells(end.data(), g_FrameCount + 1u).size() == TEXT_LENGTH_MAX);
    observe_cell();
    CHECK(observer.DialogueCells(end.data(), g_FrameCount + 1u).empty());
    observer.SetVanillaMode(vanilla);
    g_UIMessageState.flags = 0;

    std::array<u8, 10> rows{'A', 0, STRING_COLOR, 0, 'B', STRING_NEWLINE, '2', 0, 'C', 0};
    g_UIMessageState.cursor = rows.data();
    g_UIMessageWindow.last_row = 2;
    g_UIMessageState.choice_mode = 0;
    UiActionRouter router = UiRmlBridge::MakeActionRouter();
    auto select = [&](i64 row) {
        router.HandleAction({.action_type = 0u,
                             .screen_id = kDialogue,
                             .element_hash = ::core::Fnv1a64Str("dialogue.choice_select"),
                             .value_i64 = row});
    };
    for (const auto state : {MESSAGE_STATE_CHOICE, MESSAGE_STATE_SCROLL_CHOICE}) {
        g_UIMessageState.state = state;
        g_UIMessageState.step = state == MESSAGE_STATE_CHOICE ? 3 : 2;
        g_UIMessageChoice = 1;
        tick();
        CHECK((prompt.ready && prompt.count == 3 && prompt.second == "B\n2" && prompt.selected == 1));
        CHECK(HookSystem::ShouldSuppressNativeUiLayer(kDialogue));
        select(3);
        CHECK((g_UIMessageChoice == 1 && router.ConsumeSyntheticInputMask() == 0u));
        select(2);
        CHECK((router.State().dialogue_choice_index == 2 && g_UIMessageChoice == 2));
        CHECK((router.ConsumeSyntheticInputMask() & sdk::kInputConfirm) != 0u);
        (void)router.ConsumeSyntheticInputMask();
    }
    g_UIPanelTasks[1].active = 1;
    tick();
    CHECK((!prompt.ready && !prompt.pixel_panel && prompt.count == 0));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kDialogue));
    select(0);
    CHECK((g_UIMessageChoice == 2 && router.ConsumeSyntheticInputMask() == 0u));
    g_UIPanelTasks[1].active = 0;
    prompt.reject_row = true;
    tick();
    CHECK_FALSE(prompt.ready);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kDialogue));
    prompt.reject_row = false;
    rows[2] = STRING_VAR;
    tick();
    CHECK((!prompt.ready && prompt.count == 0));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kDialogue));
    select(0);
    CHECK((g_UIMessageChoice == 2 && router.ConsumeSyntheticInputMask() == 0u));
    // The question stays visible behind a two-row preset. The native panel
    // draws the old hand before sampling input and presenting the next buffer.
    std::array<u8, 4> preset{'A', 0, 'B', 0};
    end[1] = 'e';
    g_UIMessageState.cursor = preset.data();
    g_UIMessageWindow.last_row = 1;
    g_UIMessageChoice = 0;
    auto& box = g_UIPanelTasks[1];
    box.active = 1;
    box.mode = 2;
    box.state = 2;
    box.pos.vx = 226 << 4;
    box.pos.vy = 130 << 4;
    box.u.grow.w = 71 << 4;
    box.u.grow.h = 32 << 4;
    next_frame();
    next_frame();
    CHECK_FALSE(prompt.ready);
    next_frame();
    CHECK_FALSE(prompt.ready); // Missing hand image.
    // Rebinding the same displayed page must not reuse panel-only validation for a preset.
    box.active = 0;
    g_UIMessageState.state = MESSAGE_STATE_END;
    g_UIMessageState.step = 0;
    tick();
    CHECK((prompt.ready && prompt.panels == 1));
    box.active = 1;
    g_UIMessageState.state = MESSAGE_STATE_SCROLL_CHOICE;
    g_UIMessageState.step = 2;
    tick();
    CHECK_FALSE(prompt.ready);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kDialogue));
    prompt.hand = ::core::EncodePNG(24, 12, std::vector<::core::byte>(24 * 12 * 4)).value();
    tick();
    CHECK((prompt.ready && prompt.pixel_panel && prompt.panels == 2 && prompt.body == "Test"));
    CHECK((prompt.count == 2 && prompt.glyphs == 6 && prompt.hand_x == 208 && prompt.hand_y == 134));
    g_UIMessageChoice = 1;
    next_frame();
    tick();
    CHECK((prompt.selected == 1 && prompt.hand_y == 134));
    next_frame();
    CHECK(prompt.hand_y == 134);
    next_frame();
    CHECK(prompt.hand_y == 150);
    select(0);
    CHECK((g_UIMessageChoice == 0 && (router.ConsumeSyntheticInputMask() & sdk::kInputConfirm) != 0u));
    g_UIMessageState.step = 3;
    next_frame();
    CHECK((!prompt.ready && prompt.panels == 0 && !HookSystem::ShouldSuppressNativeUiLayer(kDialogue)));
    bridge.SetVanillaMode(true);
    tick();
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kDialogue));
    g_UIMessageState = saved_message;
    g_UIPanelTasks[0] = saved_panel;
    g_UIPanelTasks[1] = saved_choice_panel;
    g_SaveData.window_style = saved_style;
    g_FrameCount = saved_frame;
    g_GfxBufferIndex = saved_buffer;
    g_SysThreads[0] = saved_thread;
    ActiveTextI18nBridge().BindServices(nullptr);
    HookSystem::ResetAll();
}

TEST_CASE("UiActionRouter routes all pilot screen actions, respects vanilla bypass, and gates native UI readiness") {
    HookSystem::ResetAll();
    HookSystem::SetEnhancementPolicy(kEnhancedPolicy);

    UiActionRouter router = UiRmlBridge::MakeActionRouter();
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

    // A field click arriving after the screen closes must not press a gameplay button.
    router.HandleAction(make_event("field.open_camp"));
    CHECK(router.ConsumeSyntheticInputMask() == 0u);

    // A delayed click outside a native choice must not advance the next message.
    router.HandleAction(make_event("dialogue.choice_select", 2));
    CHECK(router.ConsumeSyntheticInputMask() == 0u);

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

void CheckNativeBattleCommands(UiSpy& spy, WorldState& with_add) {
    // Input stays with the native command menu. The router may still hold a previous action.
    g_SysThreads[0].entry = Game_UpdateMain;
    g_GameMode = GAME_MODE_BATTLE;
    g_Battle = {};
    g_Battle.party_count = 1u;
    g_Game.members[0].u.turn = {};
    g_Battle.phase.mode = BATTLE_MODE_COMMANDS;
    g_Battle.phase.step = 2u;
    g_Battle.panel_slot = 4u;
    with_add.round = 6u;
    with_add.enemies[0].slot = BATTLE_PARTY_CHARACTERS_COUNT;
    with_add.enemies[1].slot = BATTLE_PARTY_CHARACTERS_COUNT + 2u;
    with_add.enemies[1].type = 105u;
    with_add.enemies[1].status = STATUS_SLEEPING;
    with_add.party[0].status = STATUS_POISONED;
    const UiActionRouterState stale{.battle_command_phase = "gene", .selected_enemy_index = 42};
    spy.Push(with_add, 14.0, {}, &stale);
    CHECK(spy.flags.at("battle.ready"));
    CHECK(spy.numbers.at("battle.round") == 6);
    CHECK(spy.labels.at("battle.selected_command") == "defend");
    CHECK(spy.labels.at("battle.command_phase") == "root");
    CHECK(spy.numbers.at("battle.selected_enemy") == -1);
    CHECK(spy.labels.at("party[0].status_label") == "毒");
    const auto normal_meter = spy.labels.at("party[0].meter_id");
    auto& member = g_Game.members[0];
    const auto original_member = member;
    member.chr.character_id = static_cast<u8>(with_add.party[0].id);
    member.u.turn.action_flags.value |= BATTLER_ACTION_DRAGON_FORM;
    g_Battle.dragon_form = DRAGON_FORM_WHELP;
    spy.Push(with_add, 14.0);
    CHECK(spy.labels.at("party[0].meter_id") != normal_meter);
    CHECK(spy.numbers.at("party[0].hp") == with_add.party[0].hp);
    member = original_member;
    g_Battle.dragon_form = 0;
    spy.Push(with_add, 14.0);
    CHECK(spy.labels.at("party[0].meter_id") == normal_meter);
    CHECK(spy.labels.at("battle.enemies[0].status_label") == "眠り");
    constexpr u32 kBattleMask = ScreenMask(UiScreenId::BattleHud);
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kBattleMask));
    CHECK_FALSE(spy.flags.at("battle.projected"));

    // The Whelp uses the alternate palette for the dimmed examine icon.
    DisplayPageBuffer page{};
    page.prims.emplace_back();
    page.prims.push_back(
        {.vertex_count = 4, .textured = true, .tpage = 15, .clut = 0x7809, .bucket = psx::DrawBucket::GameUI});
    page.vertices = {{.x = 136, .y = 104, .u = 104, .v = 232, .r = 64, .g = 64, .b = 64},
                     {.x = 152, .y = 104, .u = 120, .v = 232},
                     {.x = 136, .y = 120, .u = 104, .v = 248},
                     {.x = 152, .y = 120, .u = 120, .v = 248}};
    WorldState opening = with_add;
    opening.party[0] = {.id = CHAR_ID_WHELP, .hp = 12u, .max_hp = 15u};
    spy.bridge.SetViewportSize(640, 480);
    spy.Push(opening, 14.1, {}, nullptr, &page);
    CHECK((spy.flags.at("battle.ready") && !spy.flags.at("battle.projected")));
    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = sizeof(vfs);
    vfs.stat_file = [](void*, const char*, sdk::FileStat* info) {
        *info = {.size = 1, .is_directory = false, .exists = true};
        return true;
    };
    spy.services.capability_flags |= sdk::kServiceCapVFS;
    spy.services.vfs = &vfs;
    spy.Push(opening, 14.2, {}, nullptr, &page);
    CHECK((spy.flags.at("battle.projected") && spy.flags.at("battle.tiles[0].dim") &&
           spy.labels.at("battle.tiles[0].rect") == "48 64 16 16"));
    CHECK((page.projected_ui_mask == kBattleMask && page.projected_ui == std::vector<usize>{1}));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kBattleMask));
    page.prims.back().clip_x0 = 137;
    spy.Push(opening, 14.2, {}, nullptr, &page);
    CHECK((!spy.flags.at("battle.projected") && page.projected_ui.empty() && page.projected_ui_mask == 0));
    page.prims.back().clip_x0 = 136;
    const auto available = vfs.stat_file;
    // The renderer opens an empty author override before consulting the valid cooked sheet.
    vfs.stat_file = [](void*, const char* path, sdk::FileStat* info) {
        *info = {
            .size = StrView{path} == "ui/chrome/battle_commands.png" ? 0u : 1u, .is_directory = false, .exists = true};
        return true;
    };
    spy.Push(opening, 14.2, {}, nullptr, &page);
    CHECK(
        (!spy.flags.at("battle.projected") && page.projected_ui_mask == 0 && spy.numbers.at("battle.tiles.size") == 0));
    vfs.stat_file = available;
    page.vertices.back().x += 4;
    spy.Push(opening, 14.3, {}, nullptr, &page);
    CHECK((!spy.flags.at("battle.projected") && page.projected_ui.empty() && page.projected_ui_mask == 0));
    page.vertices.back().x -= 4;
    page.prims.push_back({.vertex_count = 4, .bucket = psx::DrawBucket::GameUI});
    spy.Push(opening, 14.4, {}, nullptr, &page);
    CHECK((!spy.flags.at("battle.projected") && page.projected_ui.empty() && page.projected_ui_mask == 0));

    // A sliding target panel covers the command but leaves the party name visible.
    page.vertices.insert(page.vertices.end(), {{.x = 118, .y = 205, .u = 64, .v = 128},
                                               {.x = 126, .y = 205, .u = 72, .v = 128},
                                               {.x = 118, .y = 213, .u = 64, .v = 136},
                                               {.x = 126, .y = 213, .u = 72, .v = 136}});
    page.prims.insert(page.prims.begin() + 2, RecordedPrim{.first_vertex = 4,
                                                           .vertex_count = 4,
                                                           .textured = true,
                                                           .tpage = 47,
                                                           .clut = 0x7800,
                                                           .bucket = psx::DrawBucket::GameUI});
    spy.bridge.SetViewportSize(1280, 720);
    spy.Push(opening, 14.5, {}, nullptr, &page);
    CHECK((page.projected_ui_mask == kBattleMask && page.projected_ui == std::vector<usize>{2}));
    CHECK((spy.labels.at("battle.tiles[0].rect") == "64 56 8 8" && spy.numbers.at("battle.tiles[0].x") == 118));
    CHECK((spy.numbers.at("battle.frame_width") == 1280 && spy.numbers.at("battle.scale") == 3));
    spy.rejected_key = "battle.tiles[0].rect";
    spy.Push(opening, 14.6, {}, nullptr, &page);
    CHECK((!spy.flags.at("battle.projected") && page.projected_ui.empty() && page.projected_ui_mask == 0));
    spy.rejected_key = {};
    spy.bridge.SetViewportSize(640, 480);
    page.prims.resize(2);
    page.vertices.resize(4);

    // Stock status sheets used to end at row 704. Only stretch a gauge with a confirmed strip.
    page.prims.push_back({.first_vertex = 4,
                          .vertex_count = 4,
                          .textured = true,
                          .tpage = 15,
                          .clut = 0x780E,
                          .bucket = psx::DrawBucket::GameUI});
    page.vertices.insert(page.vertices.end(), {{.x = 132, .y = 214, .u = 144, .v = 216},
                                               {.x = 187, .y = 214, .u = 151, .v = 216},
                                               {.x = 132, .y = 221, .u = 144, .v = 223},
                                               {.x = 187, .y = 221, .u = 151, .v = 223}});
    spy.Push(opening, 14.7, {}, nullptr, &page);
    CHECK(page.projected_ui == std::vector<usize>{1});
    vfs.read_range = [](void*, const char*, u64 offset, u8* out, usize capacity, usize* read) {
        constexpr std::array<u8, 8> kDimensions{0, 0, 1, 0, 0, 0, 2, 200};
        if (offset != 16 || capacity != kDimensions.size()) return false;
        std::ranges::copy(kDimensions, out);
        *read = kDimensions.size();
        return true;
    };
    spy.Push(opening, 14.8, {}, nullptr, &page);
    CHECK((page.projected_ui == std::vector<usize>{1, 2}));
    CHECK((spy.labels.at("battle.tiles[1].rect") == "8 704 7 7" && spy.numbers.at("battle.tiles[1].w") == 55));

    g_Battle.phase.step = 4u;
    g_Battle.selection_latch = 1u;
    g_Game.members[0].u.turn.command.target = BATTLE_PARTY_CHARACTERS_COUNT + 2u;
    spy.Push(with_add, 15.0, {}, nullptr, &page);
    CHECK(spy.labels.at("battle.command_phase") == "attack");
    CHECK(spy.numbers.at("battle.selected_enemy") == 1);
    CHECK(spy.flags.at("battle.ready"));

    spy.rejected_key = "party[0].hp";
    spy.Push(with_add, 16.0, {}, nullptr, &page);
    CHECK((!spy.flags.at("battle.projected") && page.projected_ui.empty() && page.projected_ui_mask == 0));
    spy.services.vfs = nullptr;
    spy.services.capability_flags &= ~sdk::kServiceCapVFS;
    CHECK_FALSE(spy.flags.at("battle.ready"));
    CHECK_FALSE(HookSystem::ShouldSuppressNativeUiLayer(kBattleMask));
    spy.rejected_key = {};
    g_Battle.phase.sub_step = 1u;
    spy.Push(with_add, 16.5);
    CHECK(spy.labels.at("battle.command_phase") == "ability");
    CHECK_FALSE(spy.flags.at("battle.ready"));
    g_Battle.phase.mode = BATTLE_MODE_RESULT;
    spy.Push(with_add, 17.0);
    CHECK(spy.labels.at("battle.selected_command").empty());
    CHECK(spy.numbers.at("battle.selected_enemy") == -1);
    CHECK_FALSE(spy.flags.at("battle.ready"));
}

void CheckFieldHUD(UiSpy& spy) {
    spy.mask = ScreenMask(UiScreenId::FieldHud);
    g_GameMode = GAME_MODE_FIELD;
    g_Game.party_size = 1u;
    WorldState field{};
    field.has_position = true;
    field.play_frames = 3661u * GAME_CLOCK_THIRTIETHS_PER_SECOND;
    field.party_count = 1u;
    field.party[0] = {.id = CHAR_ID_GARR, .level = 2u, .hp = 1u, .max_hp = 25u, .status = STATUS_KO};
    spy.Push(field, 18.0);
    CHECK(spy.flags.at("field.ready"));
    CHECK(spy.labels.at("field.play_clock") == "01:01:01");
    CHECK(spy.numbers.at("party[0].max_ap") == 0);
    CHECK(spy.labels.at("party[0].status_label") == "戦闘不能");
    {
        const auto restore = ::core::raii::ScopeExit{
            [flags = g_Game.flags, walk = g_Game.walk_flags, menu = g_InputMasks[FIELD_INPUT_MENU]] {
                g_Game.flags = flags;
                g_Game.walk_flags = walk;
                g_InputMasks[FIELD_INPUT_MENU] = menu;
            }};
        g_Game.flags = 0;
        g_Game.walk_flags = 0;
        g_InputMasks[FIELD_INPUT_MENU] = PADRleft;
        field.party[0] = {.id = CHAR_ID_WHELP, .level = 0u, .hp = 12u, .max_hp = 15u};
        spy.Push(field, 18.0);
        CHECK((spy.flags.at("field.ready") && spy.flags.at("field.can_camp") &&
               spy.labels.at("field.camp_glyph") == "aux_west"));
        CHECK(spy.labels.at("party[0].portrait_src").empty());
        UiActionRouter router = UiRmlBridge::MakeActionRouter();
        const auto open_camp = [&] {
            router.HandleAction({.action_type = 0u,
                                 .screen_id = 1u,
                                 .element_hash = ::core::Fnv1a64Str("field.open_camp"),
                                 .value_i64 = 0});
            const auto mask = router.ConsumeSyntheticInputMask();
            (void)router.ConsumeSyntheticInputMask();
            return MapInputMaskToPsxWireMask(mask);
        };
        CHECK(open_camp() == psx::detail::kSquare);
        g_InputMasks[FIELD_INPUT_MENU] = PADRup;
        spy.Push(field, 18.0);
        CHECK(spy.labels.at("field.camp_glyph") == "aux_north");
        CHECK(open_camp() == psx::detail::kTriangle);
        g_Game.flags = GAME_FLAG_MENU_LOCK;
        CHECK(open_camp() == 0);
        spy.Push(field, 18.0);
        CHECK_FALSE(spy.flags.at("field.can_camp"));
        CHECK_FALSE(spy.flags.at("field.ready"));
    }
    field.party_count = 0u;
    spy.Push(field, 19.0);
    CHECK_FALSE(spy.flags.at("field.ready"));
    spy.bridge.SetVanillaMode(true);
    field.play_frames = 0u;
    spy.Push(field, 20.0);
    CHECK(spy.labels.at("field.play_clock") == "01:01:01");
}

TEST_CASE("UiRmlBridge consolidates boss HP without duplicate roster bars and localizes battle chrome for ja") {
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
    UiSpy spy{&catalog};
    spy.services.active_locale = "ja";
    spy.mask = ScreenMask(UiScreenId::BattleHud);

    // Angler occupies the boss bar without a second roster entry.
    WorldState solo{};
    solo.has_battle = true;
    solo.encounter = 36u; // Canonical boss encounter (Angler)
    solo.party_count = 1u;
    solo.party[0] = {.id = 2u, .level = 30u, .hp = 999u, .max_hp = 999u, .ap = 994u, .max_ap = 999u};
    solo.enemy_count = 1u;
    solo.enemies[0] = {.slot = 0u, .type = 105u, .hp = 9999u, .max_hp = 9999u};
    spy.Push(solo, 12.0);

    CHECK(spy.flags.at("battle.boss.active"));
    CHECK(spy.numbers.at("battle.boss.index") == 0);
    CHECK(spy.numbers.at("battle.enemies.size") == 0);
    CHECK(spy.labels.at("battle.boss.name") == "アングラー");
    CHECK(spy.labels.at("party[0].name") == "ガーランド");
    CHECK(spy.labels.at("party[0].portrait_src") == "game://ui/portrait_garr.png");
    CHECK(spy.labels.at("battle.label.phase") == "フェーズ");
    CHECK(spy.labels.at("battle.label.attack") == "こうげき");
    CHECK(spy.labels.at("battle.label.ability") == "とくぎ");
    CHECK(spy.labels.at("battle.label.item") == "アイテム");
    CHECK(spy.labels.at("battle.label.gene") == "ジーン");
    CHECK(spy.labels.at("battle.label.defend") == "ぼうぎょ");
    CHECK(spy.labels.at("battle.label.dragon_genes") == "ドラゴン変身");

    // The second enemy keeps its original index when the boss is filtered out.
    WorldState with_add = solo;
    with_add.enemy_count = 2u;
    with_add.enemies[1] = {.slot = 1u, .type = 12u, .hp = 300u, .max_hp = 300u};
    spy.Push(with_add, 13.0);

    CHECK(spy.flags.at("battle.boss.active"));
    CHECK(spy.numbers.at("battle.boss.index") == 0);
    CHECK(spy.numbers.at("battle.enemies.size") == 1);
    CHECK(spy.numbers.at("battle.enemies[0].index") == 1);
    CHECK_FALSE(spy.flags.at("battle.ready"));

    const auto restore = ::core::raii::ScopeExit{
        [thread = g_SysThreads[0], battle = g_Battle, member = g_Game.members[0], size = g_Game.party_size] {
            g_Game.party_size = size;
            g_Game.members[0] = member;
            g_Battle = battle;
            g_SysThreads[0] = thread;
        }};
    CheckNativeBattleCommands(spy, with_add);
    CheckFieldHUD(spy);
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
    CHECK((!arena.interior && arena.phase == sdk::PresentationPhase::Battle && arena.sun_min_z >= 0.24f));
    field.battle_visual_flags = SceneBattleVisSpellActive | SceneBattleVisBoss;
    const auto cast = ResolveBiomeLightingProfile(field);
    CHECK((cast.phase == sdk::PresentationPhase::Casting && cast.family == arena.family &&
           cast.sun_elevation == arena.sun_elevation));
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

TEST_CASE("Orthogonal composable packs execute deterministically in live Luau RulePipelines") {
    const std::filesystem::path packs{BOF3_TEST_PACKS_DIR};
    REQUIRE(std::filesystem::is_regular_file(packs / "catalog.toml"));

    const auto read_control = [&](StrView pack_dir) {
        const auto script_path = packs / pack_dir / "scripts/control.luau";
        REQUIRE(std::filesystem::is_regular_file(script_path));
        return fixtures::ToText(fixtures::ReadHostFile(script_path));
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
        BindModHost({.luau = &luau, .rules = &rules});
        CHECK(Port_HookValue(HOOK_LIMIT_DAMAGE, Port_HookCap("damage", 9999)) == 9999);
        ClearModHost();
        CHECK(std::abs(bof3::core::EvaluateLuauRule(&rules, ::core::StrID{"battle.hit"}, 80.0).value - 92.2) < 0.01);
    }

    // 3. Deterministic manifest dependency ordering & explicit conflict rejection via io::PlanPackages.
    const auto parse_pkg = [&](StrView pack_dir) {
        const auto path = packs / pack_dir / "pack.toml";
        REQUIRE(std::filesystem::is_regular_file(path));
        const auto toml = ::core::toml::ParseText(fixtures::ToText(fixtures::ReadHostFile(path)));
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
    const std::filesystem::path table_path{BOF3_TEST_ENCOUNTERS};
    REQUIRE(std::filesystem::is_regular_file(table_path));

    const auto parsed = ::core::json::ParseText(fixtures::ToText(fixtures::ReadHostFile(table_path)));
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

TEST_CASE("Short pad presses survive a skipped poll exactly once") {
    PadPressLatch pad;
    const auto tap = sdk::kInputConfirm | sdk::kInputLeft;
    CHECK(pad.Sample(tap, tap, 1) == tap);
    CHECK(pad.Sample(sdk::kInputRight, 0u, 0) == (sdk::kInputConfirm | sdk::kInputRight));
    CHECK(pad.Sample(0u, 0u, 0) == 0u);
    CHECK(pad.Sample(0u, sdk::kInputMenu, 0) == sdk::kInputMenu);
    CHECK(pad.Sample(tap, 0u, 1) == tap);
    CHECK(pad.Sample(0u, 0u, 0) == 0u);
    CHECK(pad.Sample(tap, tap, 2) == tap);
    CHECK(pad.Sample(0u, 0u, 1) == 0u);
    CHECK(pad.Sample(0u, 0u, 0) == 0u);
}

TEST_CASE("bof3/bridge MapInputMaskToPsxWireMask covers all PS1 inputs, action/leader, and right stick") {
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputUp) == psx::detail::kUp);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputDown) == psx::detail::kDown);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputLeft) == psx::detail::kLeft);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputRight) == psx::detail::kRight);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputConfirm) == psx::detail::kCross);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputCancel) == psx::detail::kTriangle);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputDash) == psx::detail::kCircle);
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

    CHECK(MapInputMaskToPsxWireMask(sdk::kInputAction) == psx::detail::kTriangle);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputPartyMenu) == psx::detail::kSquare);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputLeader) == psx::detail::kL1);
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputLeftTrigger | sdk::kInputLeader) ==
          (psx::detail::kL2 | psx::detail::kL1));
    CHECK(MapInputMaskToPsxWireMask(sdk::kInputRight, -0.75f, 0.1f) == (psx::detail::kR1 | psx::detail::kLeft));
    CHECK(MapInputMaskToPsxWireMask(0u, 0.75f, -0.1f) == (psx::detail::kR1 | psx::detail::kRight));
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
