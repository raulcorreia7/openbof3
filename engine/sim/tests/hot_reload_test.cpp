#include <engine/sim/game_host.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <entt/locator/locator.hpp>
#include <entt/meta/resolve.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

static_assert(sizeof(entt::id_type) == sizeof(std::uint64_t), "EnTT targets must share 64-bit ENTT_ID_TYPE");
#if !defined(ENTT_USE_ATOMIC)
  #error "EnTT targets must define ENTT_USE_ATOMIC"
#endif

#if defined(ENGINE_STATIC_GAME)
extern "C" const GameApi* engine_game_get_api(void);
#endif

namespace hot_reload_test_types {

struct ThreadOnlyTagA {
    int v = 1;
};
struct ThreadOnlyTagB {
    int v = 2;
};

} // namespace hot_reload_test_types

namespace {

using namespace engine::sim;
using namespace engine::core::literals;
using hot_reload_test_types::ThreadOnlyTagA;
using hot_reload_test_types::ThreadOnlyTagB;
using Clock = std::chrono::steady_clock;

#if !defined(ENGINE_STATIC_GAME)
const entt::sparse_set* find_stats_pool(SimWorld& world) {
    for (auto&& [id, pool] : world.registry().storage()) {
        if (id != entt::type_hash<entt::entity>::value() && id != entt::type_hash<Transform>::value() &&
            id != entt::type_hash<PrevTransform>::value() && id != entt::type_hash<WorldTransform>::value() &&
            id != entt::type_hash<Teleported>::value() && id != entt::type_hash<Name>::value() &&
            id != entt::type_hash<Parent>::value() && id != entt::type_hash<Children>::value() &&
            id != entt::type_hash<PrefabRef>::value() && pool.size() == 500u) {
            return &pool;
        }
    }
    return nullptr;
}

TEST_CASE("hot_reload_test: test_dynamic_hot_reload_and_migration") {
    SimWorld world;
    GameHost host{world};

    REQUIRE_MESSAGE(host.load_dynamic(TEST_GAME_V1_PATH), "failed to load test_game_v1.so");
    REQUIRE_MESSAGE((host.is_loaded() && !host.is_static()), "GameHost state mismatch after v1 load");
    const Str v1_shadow = host.shadow_path();
    REQUIRE_MESSAGE(GameHost::is_library_mapped(v1_shadow), "v1 shadow library should be mapped");

    // Tick v1 3 times: hp increases by 3 (100 + i -> 103 + i), mp stays 50 + i.
    for (int t = 0; t < 3; ++t) {
        host.tick(1.0 / 60.0);
    }

    // Measure live hot reload v1 -> v2 (with field reordering + added `shield` field).
    const auto t0 = Clock::now();
    REQUIRE_MESSAGE(host.reload_dynamic(TEST_GAME_V2_PATH), "reload_dynamic v1 -> v2 failed");
    const auto t1 = Clock::now();
    const f64 reload_ms = std::chrono::duration<f64, std::milli>(t1 - t0).count();

    std::cout << "hot_reload_ms=" << reload_ms << " v1_unmapped=true\n";
    REQUIRE_MESSAGE(reload_ms < 750.0, "hot reload exceeded 750 ms target");

    // Verify via dl_iterate_phdr that v1 shadow .so is 100% unmapped and v2 is mapped.
    REQUIRE_MESSAGE(!GameHost::is_library_mapped(v1_shadow), "v1 shadow .so is STILL mapped after dlclose!");
    const Str v2_shadow = host.shadow_path();
    REQUIRE_MESSAGE(GameHost::is_library_mapped(v2_shadow), "v2 shadow .so should be mapped");
    REQUIRE_MESSAGE(StrView{host.game_api()->game_id} == "test_game_v2", "game_id did not switch to test_game_v2");

    // Verify all 500 entities kept exact Transform (zero-copy) and migrated TestStats fields!
    const SchemaDesc* v2_schema = world.reflection().find("TestStats"_id);
    REQUIRE_MESSAGE((v2_schema != nullptr && v2_schema->size == sizeof(i64) * 3), "v2 TestStats schema mismatch");

    // Tick v2 twice: shield increases from 0 -> 20 while hp/mp stay preserved.
    host.tick(1.0 / 60.0);
    host.tick(1.0 / 60.0);

    // Verify all 500 live entities kept exact Transform and migrated TestStats fields.
    auto tr_view = world.registry().view<const Transform>();
    REQUIRE_MESSAGE(tr_view.size() == 500u, "expected 500 live entities after reload");

    // Locate the TestStats pool in registry (the only non-core pool with 500 entities).
    const entt::sparse_set* stats_pool = find_stats_pool(world);
    REQUIRE_MESSAGE(stats_pool != nullptr, "could not locate migrated v2 TestStats pool");

    for (const entt::entity e : tr_view) {
        const auto& tr = tr_view.get<const Transform>(e);
        const i64 i = static_cast<i64>(std::llround(tr.position.x));
        REQUIRE_MESSAGE(std::abs(tr.position.y - static_cast<f32>(i * 2)) < 1e-4f,
                        "Transform.y corrupted across reload");
        REQUIRE_MESSAGE(std::abs(tr.position.z - static_cast<f32>(i * 3)) < 1e-4f,
                        "Transform.z corrupted across reload");

        const void* raw = stats_pool->value(e);
        REQUIRE_MESSAGE(raw != nullptr, "entity missing migrated TestStats component");

        i64 hp = -1;
        i64 mp = -1;
        i64 shield = -1;
        REQUIRE_MESSAGE(ReflectionCatalog::read_field_bytes(*v2_schema, "hp"_id, raw,
                                                            MutByteSpan{reinterpret_cast<byte*>(&hp), sizeof(hp)}),
                        "read hp failed");
        REQUIRE_MESSAGE(ReflectionCatalog::read_field_bytes(*v2_schema, "mp"_id, raw,
                                                            MutByteSpan{reinterpret_cast<byte*>(&mp), sizeof(mp)}),
                        "read mp failed");
        REQUIRE_MESSAGE(
            ReflectionCatalog::read_field_bytes(*v2_schema, "shield"_id, raw,
                                                MutByteSpan{reinterpret_cast<byte*>(&shield), sizeof(shield)}),
            "read shield failed");

        REQUIRE_MESSAGE(hp == 103 + i, "migrated hp mismatch");
        REQUIRE_MESSAGE(mp == 50 + i, "migrated mp mismatch");
        REQUIRE_MESSAGE(shield == 20, "v2 shield tick mismatch (expected 0 + 10 + 10 = 20)");
    }

    const Str shadow_dir = host.shadow_dir();
    REQUIRE(!shadow_dir.empty());
    std::error_code ec;
    const auto perms = std::filesystem::status(shadow_dir, ec).permissions();
    REQUIRE(!ec);
    CHECK((perms & std::filesystem::perms::group_all) == std::filesystem::perms::none);
    CHECK((perms & std::filesystem::perms::others_all) == std::filesystem::perms::none);

    host.unload();
    REQUIRE_MESSAGE(!host.is_loaded(), "GameHost still loaded after unload()");
    REQUIRE_MESSAGE(!GameHost::is_library_mapped(v2_shadow), "v2 shadow .so is STILL mapped after unload!");
    CHECK(!std::filesystem::exists(shadow_dir, ec));
}

TEST_CASE("hot_reload_test: legacy_same_path_rollback_preserves_working_shadow") {
    auto tmp_dir = engine::core::create_private_temp_dir("engine_hotreload_legacy_");
    REQUIRE(tmp_dir.has_value());
    const std::filesystem::path dir{*tmp_dir};
    struct DirCleanup {
        std::filesystem::path path;
        ~DirCleanup() {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    } cleanup{dir};

    const std::filesystem::path live_path = dir / "legacy_game.so";
    std::error_code ec;
    std::filesystem::copy_file(TEST_GAME_V1_PATH, live_path, std::filesystem::copy_options::overwrite_existing, ec);
    REQUIRE(!ec);

    SimWorld world;
    GameHost host{world};
    REQUIRE_MESSAGE(host.load_dynamic(live_path.string()), "failed to load legacy v1 copy");
    REQUIRE(host.is_loaded());
    CHECK(StrView{host.game_api()->game_id} == "test_game_v1");
    const Str v1_shadow = host.shadow_path();
    const u64 gen = host.reload_generation();
    REQUIRE(GameHost::is_library_mapped(v1_shadow));

    for (int t = 0; t < 3; ++t) {
        host.tick(1.0 / 60.0);
    }

    // Same-path overwrite with an invalid library must roll back to the preserved working shadow.
    {
        std::ofstream out(live_path, std::ios::binary | std::ios::trunc);
        out << "corrupt legacy module";
    }
    CHECK_FALSE(host.reload_dynamic(live_path.string()));
    REQUIRE(host.is_loaded());
    CHECK(StrView{host.game_api()->game_id} == "test_game_v1");
    CHECK(host.reload_generation() == gen);
    CHECK(host.shadow_path() == v1_shadow);
    REQUIRE(GameHost::is_library_mapped(v1_shadow));
    CHECK(world.registry().view<const Transform>().size() == 500u);

    const SchemaDesc* schema = world.reflection().find("TestStats"_id);
    REQUIRE(schema != nullptr);
    CHECK(schema->size == sizeof(i64) * 2);
    const entt::sparse_set* stats_pool = find_stats_pool(world);
    REQUIRE_MESSAGE(stats_pool != nullptr, "rollback did not restore TestStats components");

    host.tick(1.0 / 60.0);
    auto tr_view = world.registry().view<const Transform>();
    bool checked = false;
    for (const entt::entity e : tr_view) {
        const auto& tr = tr_view.get<const Transform>(e);
        if (std::llround(tr.position.x) != 0) continue;
        const void* raw = stats_pool->value(e);
        REQUIRE(raw != nullptr);
        i64 hp = -1;
        REQUIRE(ReflectionCatalog::read_field_bytes(*schema, "hp"_id, raw,
                                                    MutByteSpan{reinterpret_cast<byte*>(&hp), sizeof(hp)}));
        CHECK(hp == 104);
        checked = true;
        break;
    }
    CHECK(checked);

    // Recovery: copying v2 onto the same path reloads cleanly and retires the old shadow.
    std::filesystem::copy_file(TEST_GAME_V2_PATH, live_path, std::filesystem::copy_options::overwrite_existing, ec);
    REQUIRE(!ec);
    REQUIRE(host.reload_dynamic(live_path.string()));
    CHECK(StrView{host.game_api()->game_id} == "test_game_v2");
    CHECK(host.reload_generation() == gen + 1u);
    CHECK_FALSE(GameHost::is_library_mapped(v1_shadow));
    const Str v2_shadow = host.shadow_path();
    REQUIRE(GameHost::is_library_mapped(v2_shadow));

    host.unload();
    CHECK_FALSE(host.is_loaded());
    CHECK_FALSE(GameHost::is_library_mapped(v2_shadow));
}

TEST_CASE("hot_reload_test: independent_worlds_and_meta_contexts") {
    // Missing-ID cold lookup on a fresh world must succeed cleanly without relying on a pre-bound locator.
    {
        SimWorld cold_world;
        CHECK_FALSE(static_cast<bool>(entt::resolve(cold_world.meta_ctx(), "MissingType"_id.hash)));
    }

    // Seed a sentinel default locator context so any accidental bind_meta_ctx_locator(&world)
    // or locator::reset() by GameHost load/reload/unload is immediately detected.
    const entt::meta_ctx* const sentinel_ctx = &entt::locator<entt::meta_ctx>::value_or();

    SimWorld world_a;
    SimWorld world_b;
    GameHost host_a{world_a};
    GameHost host_b{world_b};

    REQUIRE(host_a.load_dynamic(TEST_GAME_V1_PATH));
    REQUIRE(host_b.load_dynamic(TEST_GAME_V2_PATH));
    REQUIRE(entt::locator<entt::meta_ctx>::has_value());
    CHECK(&entt::locator<entt::meta_ctx>::value() == sentinel_ctx);
    CHECK_FALSE(static_cast<bool>(entt::resolve(*sentinel_ctx, "TestStats"_id.hash)));

    REQUIRE(static_cast<bool>(entt::resolve(world_a.meta_ctx(), "TestStats"_id.hash)));
    REQUIRE(static_cast<bool>(entt::resolve(world_b.meta_ctx(), "TestStats"_id.hash)));
    const SchemaDesc* schema_a = world_a.reflection().find("TestStats"_id);
    const SchemaDesc* schema_b = world_b.reflection().find("TestStats"_id);
    REQUIRE(schema_a != nullptr);
    REQUIRE(schema_b != nullptr);
    CHECK(schema_a->size == sizeof(i64) * 2);
    CHECK(schema_b->size == sizeof(i64) * 3);

    // Unloading host_b must clear only world_b's metadata and never disturb world_a or the locator.
    host_b.unload();
    REQUIRE(entt::locator<entt::meta_ctx>::has_value());
    CHECK(&entt::locator<entt::meta_ctx>::value() == sentinel_ctx);
    CHECK_FALSE(static_cast<bool>(entt::resolve(world_b.meta_ctx(), "TestStats"_id.hash)));
    CHECK(world_b.reflection().find("TestStats"_id) == nullptr);

    REQUIRE(static_cast<bool>(entt::resolve(world_a.meta_ctx(), "TestStats"_id.hash)));
    REQUIRE(world_a.reflection().find("TestStats"_id) != nullptr);
    host_a.tick(1.0 / 60.0);
    CHECK(world_a.registry().view<const Transform>().size() == 500u);

    host_a.unload();
    REQUIRE(entt::locator<entt::meta_ctx>::has_value());
    CHECK(&entt::locator<entt::meta_ctx>::value() == sentinel_ctx);
    CHECK_FALSE(static_cast<bool>(entt::resolve(world_a.meta_ctx(), "TestStats"_id.hash)));

    // Exercise concurrent SimWorld + meta_ctx creation across two threads under ENTT_USE_ATOMIC.
    entt::id_type id_a = 0;
    entt::id_type id_b = 0;
    std::thread t1([&] {
        SimWorld w;
        const auto e = w.registry().create();
        w.registry().emplace<ThreadOnlyTagA>(e);
        id_a = entt::type_index<ThreadOnlyTagA>::value();
    });
    std::thread t2([&] {
        SimWorld w;
        const auto e = w.registry().create();
        w.registry().emplace<ThreadOnlyTagB>(e);
        id_b = entt::type_index<ThreadOnlyTagB>::value();
    });
    t1.join();
    t2.join();
    CHECK(id_a != id_b);
}
#else
TEST_CASE("hot_reload_test: test_static_game_mode") {
    SimWorld world;
    GameHost host{world};

    REQUIRE_MESSAGE(host.load_static(&engine_game_get_api), "failed to load static game module");
    REQUIRE_MESSAGE((host.is_loaded() && host.is_static()), "GameHost state mismatch in static mode");
    REQUIRE_MESSAGE(StrView{host.game_api()->game_id} == "test_game_v1", "static game_id mismatch");

    for (int t = 0; t < 3; ++t) {
        host.tick(1.0 / 60.0);
    }

    auto tr_view = world.registry().view<const Transform>();
    REQUIRE_MESSAGE(tr_view.size() == 500u, "expected 500 live entities in static mode");

    const SchemaDesc* v1_schema = world.reflection().find("TestStats"_id);
    REQUIRE_MESSAGE(v1_schema != nullptr, "static mode TestStats schema missing");

    host.unload();
    REQUIRE_MESSAGE(!host.is_loaded(), "static GameHost still loaded after unload()");
}
#endif

} // namespace
