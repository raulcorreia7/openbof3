#include <engine/sim/game_host.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <iostream>

#if defined(ENGINE_STATIC_GAME)
extern "C" const GameApi* engine_game_get_api(void);
#endif

namespace {

using namespace engine::sim;
using namespace engine::core::literals;
using Clock = std::chrono::steady_clock;

#if !defined(ENGINE_STATIC_GAME)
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
    const entt::sparse_set* stats_pool = nullptr;
    for (auto&& [id, pool] : world.registry().storage()) {
        if (id != entt::type_hash<entt::entity>::value() && id != entt::type_hash<Transform>::value() &&
            id != entt::type_hash<PrevTransform>::value() && id != entt::type_hash<WorldTransform>::value() &&
            id != entt::type_hash<Teleported>::value() && id != entt::type_hash<Name>::value() &&
            id != entt::type_hash<Parent>::value() && id != entt::type_hash<Children>::value() &&
            id != entt::type_hash<PrefabRef>::value() && pool.size() == 500u) {
            stats_pool = &pool;
            break;
        }
    }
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
