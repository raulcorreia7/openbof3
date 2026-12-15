#include <bof3/content.hpp>
#include <bof3/events.hpp>
#include <bof3/game_state.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/core/arena.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/rng.hpp>
#include <engine/core/vfs.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/world.hpp>
#include <foundation/host/directory_mount.hpp>
#include <foundation/host/zip_mount.hpp>
#include <openbof3/sdk/pack.hpp>

#include "../src/mod_menu.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <sstream>
#include <stdexcept>
#include <vector>
#include <zlib.h>

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
namespace {
thread_local bool g_count_steady_allocs = false;
std::atomic<std::uint64_t> g_steady_allocs{0};
} // namespace

#if defined(__GNUC__) || defined(__clang__)
#define SLICE_NOINLINE __attribute__((noinline))
#else
#define SLICE_NOINLINE
#endif

SLICE_NOINLINE void* operator new(std::size_t size) {
    if (g_count_steady_allocs) {
        g_steady_allocs.fetch_add(1, std::memory_order_relaxed);
    }
    void* p = std::malloc(size == 0 ? 1 : size);
    if (!p) throw std::bad_alloc();
    return p;
}
SLICE_NOINLINE void operator delete(void* ptr) noexcept {
    std::free(ptr);
}
SLICE_NOINLINE void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}
#endif

namespace {

using namespace bof3;
using namespace engine::core;
using namespace engine::sim;
using Clock = std::chrono::steady_clock;

Str read_file_str(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("failed to read file: " + path.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void write_pk4_archive(const std::filesystem::path& pk4_path, Span<const std::pair<StrView, ByteSpan>> files) {
    auto push16 = [](std::vector<u8>& buf, u16 v) {
        buf.push_back(static_cast<u8>(v & 0xFFu));
        buf.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
    };
    auto push32 = [](std::vector<u8>& buf, u32 v) {
        buf.push_back(static_cast<u8>(v & 0xFFu));
        buf.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
        buf.push_back(static_cast<u8>((v >> 16u) & 0xFFu));
        buf.push_back(static_cast<u8>((v >> 24u) & 0xFFu));
    };
    std::vector<u8> out;
    std::vector<u8> cd;
    for (const auto& [name, data] : files) {
        const u32 local_off = static_cast<u32>(out.size());
        const u32 crc =
            static_cast<u32>(::crc32(0u, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
        const u32 sz = static_cast<u32>(data.size());
        const u16 nlen = static_cast<u16>(name.size());
        push32(out, 0x04034B50u);
        push16(out, 20u);
        push16(out, 0x0800u);
        push16(out, 0u);
        push16(out, 0u);
        push16(out, 0x0021u);
        push32(out, crc);
        push32(out, sz);
        push32(out, sz);
        push16(out, nlen);
        push16(out, 0u);
        out.insert(out.end(), name.begin(), name.end());
        const auto* raw = reinterpret_cast<const u8*>(data.data());
        out.insert(out.end(), raw, raw + data.size());

        push32(cd, 0x02014B50u);
        push16(cd, 20u);
        push16(cd, 20u);
        push16(cd, 0x0800u);
        push16(cd, 0u);
        push16(cd, 0u);
        push16(cd, 0x0021u);
        push32(cd, crc);
        push32(cd, sz);
        push32(cd, sz);
        push16(cd, nlen);
        push16(cd, 0u);
        push16(cd, 0u);
        push16(cd, 0u);
        push16(cd, 0u);
        push32(cd, 0u);
        push32(cd, local_off);
        cd.insert(cd.end(), name.begin(), name.end());
    }
    const u32 cd_off = static_cast<u32>(out.size());
    const u32 cd_sz = static_cast<u32>(cd.size());
    out.insert(out.end(), cd.begin(), cd.end());
    push32(out, 0x06054B50u);
    push16(out, 0u);
    push16(out, 0u);
    push16(out, static_cast<u16>(files.size()));
    push16(out, static_cast<u16>(files.size()));
    push32(out, cd_sz);
    push32(out, cd_off);
    push16(out, 0u);
    std::ofstream ofs(pk4_path, std::ios::binary | std::ios::trunc);
    REQUIRE_MESSAGE(static_cast<bool>(ofs), "failed to create test .pk4");
    ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    REQUIRE_MESSAGE(static_cast<bool>(ofs), "failed to write test .pk4");
}

TEST_CASE("game rejects a mismatched content schema before reading adapter data") {
    SimWorld world;
    auto& bridge = world.registry().ctx().emplace<HostBridge>();
    bridge.content = {1, std::make_shared<const int>(0)};
    GameHost host(world);
    CHECK_FALSE(host.load_dynamic(GAME_LIB_PATH));
    CHECK(bridge.frame.status_banner == "Incompatible content package");
}

// AC #1: Area -> 120+ fps Interpolation + 3D Physics -> Shop -> Battle -> Synthetic Save/Reload + ZeroFrameAllocations
TEST_CASE("playable_slice_test: test_playable_slice_and_vanilla_caps") {
    SimWorld world;
    register_game_pipelines(world);

    // Load opt-in vanilla_caps pack
    LuauHost luau(world);
    ModScriptSet caps_mod{};
    caps_mod.mod_id = "bof3.vanilla_caps";
    caps_mod.control_luau = read_file_str(VANILLA_CAPS_LUAU);
    const std::array<ModScriptSet, 1> mods{caps_mod};
    REQUIRE_MESSAGE(luau.run_stage2_control(mods).has_value(), "vanilla_caps control.luau failed");

    // 1. Area traversal with deterministic 3D PhysicsWorld + 120+ fps interpolation
    FieldArea area{"cedar_woods", 32, 32, Vec3{2.0f, 1.0f, 2.0f}};
    PhysicsWorld physics;
    Heightfield hf{};
    hf.width = area.width;
    hf.depth = area.height;
    hf.cell_size = 1.0f;
    hf.heights.assign(static_cast<usize>(area.width) * area.height, 0.0f);
    physics.set_heightfield(std::move(hf));
    CharacterBody hero_body{};
    hero_body.position = area.player_pos;
    const u32 body_id = physics.create_character(hero_body);

    const entt::entity hero = world.registry().create();
    world.registry().emplace<Transform>(hero, Transform{area.player_pos});
    world.registry().emplace<PrevTransform>(hero, PrevTransform{area.player_pos});
    world.registry().emplace<ActorStats>(hero, ActorStats{180, 180, 40, 40, 32, 18, 22, 15, 8, {}});

    Party party;
    party.members.push_back(hero);
    apply_caps_to_party(world, party);

    // Steady-state 120-frame traversal + interpolation (verifies ZeroFrameAllocations!)
    constexpr f32 kDt = 1.0f / 60.0f;
    [[maybe_unused]] constexpr u32 kWarmupFrames = 10;
    for (u32 frame = 0; frame < 130; ++frame) {
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
        if (frame == kWarmupFrames) {
            g_steady_allocs.store(0, std::memory_order_relaxed);
            g_count_steady_allocs = true;
        }
#endif
        engine::client::capture_prev_transforms(world.registry());
        CharacterInput in{};
        in.wish_velocity = Vec3{2.5f, 0.0f, 1.0f};
        const std::array<std::pair<u32, CharacterInput>, 1> frame_in{{{body_id, in}}};
        physics.step(kDt, frame_in);
        if (const auto* b = physics.character(body_id)) {
            world.registry().get<Transform>(hero).position = b->position;
        }
        const auto interp = engine::client::interpolate_transform(world.registry().get<PrevTransform>(hero),
                                                                  world.registry().get<Transform>(hero), false, 0.5f);
        (void)interp;
        global_frame_arena().swap(false);
    }
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_count_steady_allocs = false;
    REQUIRE_MESSAGE(g_steady_allocs.load(std::memory_order_relaxed) == 0,
                    "ZeroFrameAllocations failed in playable slice");
#endif

    if (const auto* b = physics.character(body_id)) {
        area.player_pos = b->position;
    }
    REQUIRE_MESSAGE(area.player_pos.x > 4.0f, "hero did not traverse area");

    // 2. Shop buy & sell routed through ShopPricePipeline
    Inventory inv;
    inv.zenny = 1000;
    ShopStock shop{"mcneil.item_shop"_id, {{101, 50, 10}, {102, 200, 5}}};
    REQUIRE_MESSAGE(shop_buy_item(world, inv, shop, 101, 3), "shop buy herb failed");
    REQUIRE_MESSAGE((inv.zenny == 850 && inv.items[101] == 3), "unexpected post-buy zenny/qty");
    REQUIRE_MESSAGE(shop_sell_item(world, inv, 101, 1, 50), "shop sell herb failed");
    REQUIRE_MESSAGE((inv.zenny == 875 && inv.items[101] == 2), "unexpected post-sell zenny/qty");

    // 3. Battle routed through TurnOrderPipeline + DamageFormulaPipeline
    BattleState battle{};
    battle.active = true;
    battle.combatants.push_back(BattleCombatant{hero, false, 180, 180, 32, 18, 22});
    battle.combatants.push_back(BattleCombatant{entt::null, true, 90, 90, 20, 10, 12});
    while (battle.active && battle.turn_index < 20) {
        resolve_battle_round(world, battle);
    }
    REQUIRE_MESSAGE((battle.victory && battle.turn_index == 2), "battle victory/turn count mismatch");

    // 4. Synthetic save & reload into a fresh SimWorld
    const SaveBlob blob = save_slice_state(world, area, party, inv);
    SimWorld restored_world;
    FieldArea restored_area{};
    Party restored_party{};
    Inventory restored_inv{};
    REQUIRE_MESSAGE(load_slice_state(restored_world, blob, restored_area, restored_party, restored_inv),
                    "load_slice_state failed");
    REQUIRE_MESSAGE(
        (restored_area.area_id == "cedar_woods" && restored_inv.zenny == 875 && restored_inv.items[101] == 2),
        "restored area/inventory mismatch");
    REQUIRE_MESSAGE(restored_party.members.size() == 1, "restored party size mismatch");
    const auto& rst = restored_world.registry().get<ActorStats>(restored_party.members[0]);
    REQUIRE_MESSAGE((rst.hp == 180 && rst.pwr == 32 && rst.level == 8), "restored actor stats mismatch");
}

// AC #2: Mixed .pk4 + loose folder mod, >256th item, VFS provenance, TOML deep merge,
// <5ms Luau hot reload, and <0.75s C++ libbof3_game.so hot reload!
TEST_CASE("playable_slice_test: test_mixed_pk4_live_mod_and_hot_reloads") {
    const auto tmp = std::filesystem::temp_directory_path() / "openbof3_bof241_pk4_test";
    std::filesystem::remove_all(tmp);
    std::filesystem::create_directories(tmp / "loose_override/assets/textures");

    // Minimal valid 1x1 RGBA PNG texture
    const auto png_pk4 = std::to_array<u8>({
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
        0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
        0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
    });
    const auto png_loose = png_pk4;
    {
        std::ofstream out(tmp / "loose_override/assets/textures/hero.png", std::ios::binary);
        out.write(reinterpret_cast<const char*>(png_loose.data()), static_cast<std::streamsize>(png_loose.size()));
    }

    const Str pk4_manifest = R"(
[pack]
id = "mod.hyper_slice"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
)";
    const Str pk4_locale = "[ui]\ntitle = \"Hyper Mod Title\"\n";
    const Str pk4_data_luau = R"luau(
local batch = {}
for i = 1, 300 do
    table.insert(batch, { type = "item", id = "item_" .. tostring(i), price = i * 10 })
end
data.extend(batch)
)luau";
    const Str pk4_control_v1 = R"luau(
local prev = tonumber(saves.get("mod_state")) or 0
saves.set("mod_state", tostring(prev + 1))
rules.add("bof3.luau_damage_mod", "hyper_dmg", "after", 20, function(val, cancelled)
    return val + 50, cancelled
end)
)luau";

    const auto as_span = [](StrView s) { return ByteSpan{reinterpret_cast<const byte*>(s.data()), s.size()}; };
    const std::array<std::pair<StrView, ByteSpan>, 5> pk4_files{{
        {"pack.toml", as_span(pk4_manifest)},
        {"assets/textures/hero.png", ByteSpan{reinterpret_cast<const byte*>(png_pk4.data()), png_pk4.size()}},
        {"locales/en.toml", as_span(pk4_locale)},
        {"scripts/data.luau", as_span(pk4_data_luau)},
        {"scripts/control.luau", as_span(pk4_control_v1)},
    }};
    const auto pk4_path = tmp / "hyper_slice.pk4";
    write_pk4_archive(pk4_path, pk4_files);

    // Mount .pk4 + loose dev folder into ONE unified AsyncVfs mount stack
    JobSystem jobs(2);
    AsyncVfs vfs(jobs);
    auto m_pk4 = foundation::host::make_zip_mount(pk4_path);
    auto m_loose = foundation::host::make_directory_mount((tmp / "loose_override").string());
    REQUIRE_MESSAGE((m_pk4.has_value() && m_loose.has_value()), "failed to mount .pk4 or loose override");
    vfs.add_mount(std::move(*m_pk4), 50, "mod.hyper_slice");
    vfs.add_mount(std::move(*m_loose), 100, "dev.loose_override");

    // Deterministic VFS provenance + PNG FormatAdapter decode
    const auto hero_prov = vfs.resolve_provenance("assets/textures/hero.png");
    const auto loc_prov = vfs.resolve_provenance("locales/en.toml");
    REQUIRE_MESSAGE((hero_prov.has_value() && *hero_prov == "dev.loose_override"),
                    "expected loose folder provenance for hero.png");
    REQUIRE_MESSAGE((loc_prov.has_value() && *loc_prov == "mod.hyper_slice"),
                    "expected .pk4 provenance for locales/en.toml");

    FormatAdapterRegistry adapters;
    register_standard_format_adapters(adapters);
    auto png_decoded =
        adapters.decode(kFormatPng, ByteSpan{reinterpret_cast<const byte*>(png_loose.data()), png_loose.size()});
    REQUIRE_MESSAGE(png_decoded.has_value(), "PNG override decode failed");

    // Key-level TOML deep merge preserving untouched base keys
    const StrView base_locale = "[ui]\ntitle = \"Base BOF3\"\nstart = \"New Game\"\n";
    const std::array<StrView, 2> locale_layers{base_locale, pk4_locale};
    const auto merged_locale = openbof3::sdk::deep_merge_toml_layers(locale_layers);
    REQUIRE_MESSAGE(merged_locale.has_value(), "deep_merge_toml_layers failed");
    REQUIRE_MESSAGE((merged_locale->contains("Hyper Mod Title") && merged_locale->contains("New Game")),
                    "locale deep merge lost sibling key or override");

    // Stage 1 (>256th item #300) + Stage 2 damage RulePipeline + saves.mods[mod_id] + <5ms Luau hot reload
    SimWorld world;
    register_game_pipelines(world);
    LuauHost luau(world);
    ModScriptSet mod{"mod.hyper_slice", pk4_data_luau, {}, {}, pk4_control_v1};
    const std::array<ModScriptSet, 1> ordered_mods{mod};
    REQUIRE_MESSAGE(luau.run_stage1_data(ordered_mods).has_value(), "mod Stage 1 failed");
    REQUIRE_MESSAGE(luau.prototypes().count("item") == 300, "expected 300 item prototypes (>256)");
    REQUIRE_MESSAGE(luau.prototypes().find("item", "item_300") != nullptr, "missing 300th item prototype");
    REQUIRE_MESSAGE(luau.run_stage2_control(ordered_mods).has_value(), "mod Stage 2 failed");
    luau.persist_mod_saves();
    REQUIRE_MESSAGE(world.mod_saves().get("mod.hyper_slice").has_value(), "missing persisted saves.mods[mod_id]");

    // Measure live Luau hot reload (<5ms!)
    const Str pk4_control_v2 = R"luau(
local prev = tonumber(saves.get("mod_state")) or 0
assert(prev == 1, "saves.mod_state not preserved across Luau hot reload")
saves.set("mod_state", tostring(prev + 1))
rules.add("bof3.luau_damage_mod", "hyper_dmg", "after", 20, function(val, cancelled)
    return val + 125, cancelled
end)
)luau";
    const auto t0 = Clock::now();
    REQUIRE_MESSAGE(luau.reload_mod("mod.hyper_slice", pk4_control_v2).has_value(), "Luau hot reload failed");
    const auto luau_reload_ms = std::chrono::duration<f64, std::milli>(Clock::now() - t0).count();
    std::cout << "[bof3_playable_slice] Luau live hot-reload elapsed = " << luau_reload_ms << " ms\n";
    REQUIRE_MESSAGE(luau_reload_ms < 5.0, "Luau hot reload exceeded 5 ms budget");

    // Verify C++ libbof3_game.so hot-reload (<0.75 s) preserving live field, shop and party state across dlclose!
    AssetStore assets(vfs);
    RngHub rng(0xB0F3ULL);
    auto& bridge = world.registry().ctx().emplace<HostBridge>();
    auto fixture = std::make_shared<bof3::GameContent>();
    fixture->items.push_back(bof3::Item{"Herb", 1u, 0u, 12, 0, 0, 0});
    bridge.content = {bof3::GameContent::schema, fixture};
    bridge.profile_dir = tmp.string();
    GameHost host(world, &jobs, &assets, &global_interner(), &rng);
    REQUIRE(host.load_dynamic(GAME_LIB_PATH));
    const auto step = [&](u32 button) {
        bridge.input = {button, button};
        host.tick(1.0 / 60);
    };
    step(HostInputNone);
    REQUIRE(bridge.frame.active_mode == "Title");
    step(HostInputUp);
    step(HostInputUp);
    step(HostInputConfirm);
    REQUIRE(bridge.frame.active_mode == "DevGym");
    const auto initial = bridge.frame.position;
    for (u32 i = 0; i < 30; ++i) step(HostInputRight);
    REQUIRE(bridge.frame.position != initial);
    step(HostInputAuxWest);
    const auto before = bridge.frame.counter("currency").value();
    step(HostInputConfirm);
    REQUIRE(bridge.frame.counter("currency").value() < before);
    step(HostInputCancel);
    const auto after = bridge.frame.counter("currency").value();
    const auto pos = bridge.frame.position;
    const auto shadow = host.shadow_path();

    const auto c0 = Clock::now();
    REQUIRE_MESSAGE(host.reload_dynamic(GAME_LIB_PATH), "C++ libbof3_game.so hot reload failed");
    const auto cpp_reload_ms = std::chrono::duration<f64, std::milli>(Clock::now() - c0).count();
    std::cout << "[bof3_playable_slice] C++ libbof3_game.so hot-reload elapsed = " << cpp_reload_ms << " ms\n";
    REQUIRE_MESSAGE(cpp_reload_ms < 750.0, "C++ hot reload exceeded 750 ms budget");

    REQUIRE_FALSE(GameHost::is_library_mapped(shadow));
    step(HostInputNone);
    CHECK(bridge.frame.active_mode == "DevGym");
    CHECK(bridge.frame.position == pos);
    CHECK(bridge.frame.counter("currency").value() == after);
    CHECK(bridge.frame.counter("party").value() == 3);
    CHECK(bridge.frame.counter("hp").value() == 100);
    host.unload();

    std::filesystem::remove_all(tmp);
}

// AC #3a: Console/Retail limits removed by default; cleanly clamped when vanilla_caps.luau enabled
TEST_CASE("playable_slice_test: test_limits_removed_and_vanilla_caps_toggle") {
    // 1. Uncapped default (NO vanilla_caps): 6 party, 25,000 HP, 4,500 PWR, Lv 250, 10 gear slots, 500 stack, 50M zenny
    SimWorld uncapped_world;
    register_game_pipelines(uncapped_world);

    Party big_party;
    for (u32 i = 0; i < 6; ++i) {
        const entt::entity m = uncapped_world.registry().create();
        ActorStats st{};
        st.hp = 25000;
        st.max_hp = 25000;
        st.pwr = 4500;
        st.def = 2200;
        st.agl = 1500;
        st.level = 250;
        for (u32 s = 0; s < 10; ++s) {
            st.equipment.push_back(EquipmentSlot{StrId{"slot_" + std::to_string(s)}, 1000u + s});
        }
        apply_caps_to_actor(uncapped_world, st);
        uncapped_world.registry().emplace<ActorStats>(m, std::move(st));
        big_party.members.push_back(m);
    }
    apply_caps_to_party(uncapped_world, big_party);

    Inventory big_inv;
    big_inv.zenny = 50000000;
    big_inv.items[300] = 500;
    apply_caps_to_inventory(uncapped_world, big_inv);

    REQUIRE_MESSAGE(big_party.members.size() == 6, "uncapped party must support >3 members");
    const auto& lead = uncapped_world.registry().get<ActorStats>(big_party.members[0]);
    REQUIRE_MESSAGE((lead.max_hp == 25000 && lead.pwr == 4500 && lead.level == 250 && lead.equipment.size() == 10),
                    "uncapped stats/level/equipment must not be clamped by engine/game code");
    REQUIRE_MESSAGE((big_inv.zenny == 50000000 && big_inv.items[300] == 500),
                    "uncapped zenny/stack must not be clamped");

    // 2. Enable vanilla_caps.luau -> all classic console caps enforced cleanly!
    LuauHost luau(uncapped_world);
    ModScriptSet caps_mod{"bof3.vanilla_caps", {}, {}, {}, read_file_str(VANILLA_CAPS_LUAU)};
    const std::array<ModScriptSet, 1> mods{caps_mod};
    REQUIRE_MESSAGE(luau.run_stage2_control(mods).has_value(), "vanilla_caps failed");

    apply_caps_to_party(uncapped_world, big_party);
    apply_caps_to_inventory(uncapped_world, big_inv);
    auto& lead_clamped = uncapped_world.registry().get<ActorStats>(big_party.members[0]);
    apply_caps_to_actor(uncapped_world, lead_clamped);

    REQUIRE_MESSAGE(big_party.members.size() == 3, "vanilla_caps did not clamp party to 3");
    REQUIRE_MESSAGE((lead_clamped.max_hp == 999 && lead_clamped.pwr == 999 && lead_clamped.level == 99 &&
                     lead_clamped.equipment.size() == 6),
                    "vanilla_caps did not clamp stats/level/gear slots");
    REQUIRE_MESSAGE((big_inv.zenny == 9999999 && big_inv.items[300] == 99), "vanilla_caps did not clamp zenny/stack");
}

// AC #3b: Independent versioned DLC layering + clean removal without corrupting base saves
TEST_CASE("playable_slice_test: test_independent_versioned_dlc_layering") {
    using namespace openbof3::sdk;

    const auto p_base = parse_pack_manifest(R"(
[pack]
id = "bof3.base"
version = "0.1.0"
requires_sdk = "1.0.0"
type = "base"
)");
    const auto p_dlc1 = parse_pack_manifest(R"(
[pack]
id = "dlc.extra_dungeon"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "dlc"
[dependencies]
"bof3.base" = "0.1.0"
)");
    const auto p_dlc2 = parse_pack_manifest(R"(
[pack]
id = "dlc.bonus_shop"
version = "1.2.0"
requires_sdk = "1.0.0"
type = "dlc"
load_after = ["dlc.extra_dungeon"]
[dependencies]
"bof3.base" = "0.1.0"
)");
    REQUIRE_MESSAGE((p_base.has_value() && p_dlc1.has_value() && p_dlc2.has_value()), "failed to parse DLC manifests");

    const std::vector<PackManifest> stack{*p_dlc2, *p_base, *p_dlc1};
    const auto plan = resolve_pack_load_order(stack, foundation::io::version{1, 0, 0});
    REQUIRE_MESSAGE((plan.has_value() && plan->order.size() == 3), "DLC topological resolution failed");
    REQUIRE_MESSAGE((plan->order[0].id == "bof3.base" && plan->order[1].id == "dlc.extra_dungeon" &&
                     plan->order[2].id == "dlc.bonus_shop"),
                    "unexpected DLC load order");

    // Additive Stage-1 prototypes across both independent DLCs
    SimWorld world;
    register_game_pipelines(world);
    LuauHost luau(world);
    const std::array<ModScriptSet, 2> dlc_scripts{{
        {"dlc.extra_dungeon", R"(data.extend({{ type = "area", id = "abyss_floor_1" }}))", {}, {}, {}},
        {"dlc.bonus_shop", R"(data.extend({{ type = "item", id = "dlc_elixir", price = 500 }}))", {}, {}, {}},
    }};
    REQUIRE_MESSAGE(luau.run_stage1_data(dlc_scripts).has_value(), "DLC Stage 1 layering failed");
    REQUIRE_MESSAGE((luau.prototypes().find("area", "abyss_floor_1") != nullptr &&
                     luau.prototypes().find("item", "dlc_elixir") != nullptr),
                    "DLC prototypes missing after additive layering");

    // Save with DLCs active, then load into a base-only world (DLCs removed cleanly without corrupting base save!)
    FieldArea area{"cedar_woods", 16, 16, Vec3{3.0f, 1.0f, 4.0f}};
    Party party;
    Inventory inv;
    inv.zenny = 2500;
    const SaveBlob save = save_slice_state(world, area, party, inv);

    SimWorld base_only_world;
    FieldArea out_area{};
    Party out_party{};
    Inventory out_inv{};
    REQUIRE_MESSAGE(load_slice_state(base_only_world, save, out_area, out_party, out_inv),
                    "base-only load failed after removing DLC packs");
    REQUIRE_MESSAGE((out_area.area_id == "cedar_woods" && out_inv.zenny == 2500),
                    "base save corrupted after DLC removal");
}

// AC #4: Dynamic multi-category prototype registration, Luau hot-reload error rollback, and EnTT dispatcher events.
TEST_CASE("playable_slice_test: dynamic_prototypes_hot_reload_rollback_and_entt_events") {
    const auto tmp = std::filesystem::temp_directory_path() / "openbof3_dynamic_reload_test";
    std::filesystem::remove_all(tmp);
    std::filesystem::create_directories(tmp / "scripts");

    const auto write_text = [](const std::filesystem::path& path, StrView text) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        REQUIRE(out.good());
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    };

    write_text(tmp / "mod.toml", R"(
[pack]
id = "mod.dynamic_test"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
)");

    // Register dynamic prototypes across all RPG categories with zero PS1 fixed-array caps.
    write_text(tmp / "scripts/data.luau", R"luau(
local batch = {}
for i = 1, 20 do
    table.insert(batch, { type = "item", id = "mod_item_" .. tostring(i), price = 100 + i })
    table.insert(batch, { type = "skill", id = "mod_skill_" .. tostring(i), ap_cost = i })
    table.insert(batch, { type = "enemy", id = "mod_enemy_" .. tostring(i), hp = 500 * i })
    table.insert(batch, { type = "formation", id = "mod_form_" .. tostring(i), weight = i })
    table.insert(batch, { type = "area", id = "mod_area_" .. tostring(i), width = 32 })
    table.insert(batch, { type = "quest", id = "mod_quest_" .. tostring(i), reward = 250 * i })
end
data.extend(batch)
)luau");
    write_text(tmp / "scripts/control.luau", R"luau(
saves.set("version", "v1")
rules.add("bof3.luau_damage_mod", "mod_bonus", "after", 10, function(val, cancelled)
    return val + 42, cancelled
end)
)luau");

    SimWorld world;
    register_game_pipelines(world);

    struct Observer {
        u32 area_hits = 0u;
        u32 chapter_hits = 0u;
        u32 battle_hits = 0u;
        u32 reload_ok = 0u;
        u32 reload_fail = 0u;
        u32 last_chapter = 0u;

        void on_area(const AreaEnteredEvent&) { ++area_hits; }
        void on_chapter(const ChapterChangedEvent& ev) {
            ++chapter_hits;
            last_chapter = ev.next_chapter;
        }
        void on_battle(const BattleEndedEvent& ev) {
            if (ev.victory) ++battle_hits;
        }
        void on_reload(const ModHotReloadedEvent& ev) {
            if (ev.success)
                ++reload_ok;
            else
                ++reload_fail;
        }
    } obs;

    auto& disp = world.dispatcher();
    disp.sink<AreaEnteredEvent>().connect<&Observer::on_area>(obs);
    disp.sink<ChapterChangedEvent>().connect<&Observer::on_chapter>(obs);
    disp.sink<BattleEndedEvent>().connect<&Observer::on_battle>(obs);
    disp.sink<ModHotReloadedEvent>().connect<&Observer::on_reload>(obs);

    ModMenu mods(world);
    REQUIRE_MESSAGE(mods.load(tmp.string(), tmp.string()), mods.status().c_str());
    CHECK(mods.host().prototypes().count("item") == 20u);
    CHECK(mods.host().prototypes().count("skill") == 20u);
    CHECK(mods.host().prototypes().count("enemy") == 20u);
    CHECK(mods.host().prototypes().count("formation") == 20u);
    CHECK(mods.host().prototypes().count("area") == 20u);
    CHECK(mods.host().prototypes().count("quest") == 20u);

    auto eval_damage = [&]() {
        LuauRuleContext ctx{};
        ctx.value = 100.0;
        (void)world.rules().get_or_create<LuauRuleContext>("bof3.luau_damage_mod"_id).execute(ctx);
        return ctx.value;
    };
    CHECK(eval_damage() == doctest::Approx(142.0));

    // Hot-reload with broken syntax -> fails and preserves prior active rule cleanly!
    write_text(tmp / "scripts/control.luau", "function broken( !!!");
    CHECK_FALSE(mods.reload());
    CHECK(eval_damage() == doctest::Approx(142.0));
    CHECK(obs.reload_fail == 1u);

    // Hot-reload with runtime error -> fails and rolls back to previous known-good control script!
    write_text(tmp / "scripts/control.luau", R"luau(
saves.set("version", "corrupted")
error("simulated runtime failure during reload")
)luau");
    CHECK_FALSE(mods.reload());
    CHECK(eval_damage() == doctest::Approx(142.0));
    CHECK(obs.reload_fail == 2u);

    // Subsequent valid reload succeeds and applies new damage rule cleanly.
    write_text(tmp / "scripts/control.luau", R"luau(
rules.add("bof3.luau_damage_mod", "mod_bonus", "after", 10, function(val, cancelled)
    return val + 99, cancelled
end)
)luau");
    REQUIRE_MESSAGE(mods.reload(), mods.status().c_str());
    CHECK(eval_damage() == doctest::Approx(199.0));
    CHECK(obs.reload_ok == 1u);

    // EnTT dispatcher typed gameplay events fire deterministically without globals.
    disp.trigger(AreaEnteredEvent{"area004", 4u, 0u, {59.0f, 5.0f}, false});
    disp.trigger(ChapterChangedEvent{0u, 1u});
    disp.trigger(BattleEndedEvent{true, false, false, true});

    CHECK(obs.area_hits == 1u);
    CHECK(obs.chapter_hits == 1u);
    CHECK(obs.last_chapter == 1u);
    CHECK(obs.battle_hits == 1u);

    std::filesystem::remove_all(tmp);
}

} // namespace
