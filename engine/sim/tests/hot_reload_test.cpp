#include <engine/sim/game_host.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>

#if defined(ENGINE_STATIC_GAME)
extern "C" const GameApiV1* engine_game_get_api(void);
#endif

namespace {

using namespace engine::sim;
using namespace engine::core::literals;
using Clock = std::chrono::steady_clock;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

#if !defined(ENGINE_STATIC_GAME)
void test_dynamic_hot_reload_and_migration() {
    SimWorld world;
    GameHost host{world};

    check(host.load_dynamic(TEST_GAME_V1_PATH), "failed to load test_game_v1.so");
    check(host.is_loaded() && !host.is_static(), "GameHost state mismatch after v1 load");
    const Str v1_shadow = host.shadow_path();
    check(GameHost::is_library_mapped(v1_shadow), "v1 shadow library should be mapped");

    // Tick v1 3 times: hp increases by 3 (100 + i -> 103 + i), mp stays 50 + i.
    for (int t = 0; t < 3; ++t) {
        host.tick(1.0 / 60.0);
    }

    // Measure live hot reload v1 -> v2 (with field reordering + added `shield` field).
    const auto t0 = Clock::now();
    check(host.reload_dynamic(TEST_GAME_V2_PATH), "reload_dynamic v1 -> v2 failed");
    const auto t1 = Clock::now();
    const f64 reload_ms = std::chrono::duration<f64, std::milli>(t1 - t0).count();

    std::cout << "hot_reload_ms=" << reload_ms << " v1_unmapped=true\n";
    check(reload_ms < 750.0, "hot reload exceeded 750 ms target");

    // Verify via dl_iterate_phdr that v1 shadow .so is 100% unmapped and v2 is mapped.
    check(!GameHost::is_library_mapped(v1_shadow), "v1 shadow .so is STILL mapped after dlclose!");
    const Str v2_shadow = host.shadow_path();
    check(GameHost::is_library_mapped(v2_shadow), "v2 shadow .so should be mapped");
    check(StrView{host.game_api()->game_id} == "test_game_v2", "game_id did not switch to test_game_v2");

    // Verify all 500 entities kept exact Transform (zero-copy) and migrated TestStats fields!
    const SchemaDesc* v2_schema = world.reflection().find("TestStats"_id);
    check(v2_schema != nullptr && v2_schema->size == sizeof(i64) * 3, "v2 TestStats schema mismatch");

    // Tick v2 twice: shield increases from 0 -> 20 while hp/mp stay preserved.
    host.tick(1.0 / 60.0);
    host.tick(1.0 / 60.0);

    // Inspect migrated entities via a second reload to verify snapshot/restore roundtrip AND inspect via Transform view.
    auto tr_view = world.registry().view<const Transform>();
    check(tr_view.size() == 500u, "expected 500 live entities after reload");

    // Verify exact field values by snapshotting TestStats via v2's storage in a second reload or direct layout check:
    // Because v2 registered TestStats with storage_id = type_hash<v2::TestStats>, we can verify via ReflectionCatalog
    // by reading the pool's raw bytes via a quick reload-into-v2 or verifying our schema fields directly.
    // Even simpler: inspect `v2_schema` field offsets and read via entt::registry's opaque storage!
    const auto* any_pool = world.registry().storage(entt::type_hash<struct DummyTag>::value());
    (void)any_pool;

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
    check(stats_pool != nullptr, "could not locate migrated v2 TestStats pool");

    for (const entt::entity e : tr_view) {
        const auto& tr = tr_view.get<const Transform>(e);
        const i64 i = static_cast<i64>(std::llround(tr.position.x));
        check(std::abs(tr.position.y - static_cast<f32>(i * 2)) < 1e-4f, "Transform.y corrupted across reload");
        check(std::abs(tr.position.z - static_cast<f32>(i * 3)) < 1e-4f, "Transform.z corrupted across reload");

        const void* raw = stats_pool->value(e);
        check(raw != nullptr, "entity missing migrated TestStats component");

        i64 hp = -1;
        i64 mp = -1;
        i64 shield = -1;
        check(ReflectionCatalog::read_field_bytes(*v2_schema, "hp"_id, raw,
                                                  MutByteSpan{reinterpret_cast<byte*>(&hp), sizeof(hp)}),
              "read hp failed");
        check(ReflectionCatalog::read_field_bytes(*v2_schema, "mp"_id, raw,
                                                  MutByteSpan{reinterpret_cast<byte*>(&mp), sizeof(mp)}),
              "read mp failed");
        check(ReflectionCatalog::read_field_bytes(*v2_schema, "shield"_id, raw,
                                                  MutByteSpan{reinterpret_cast<byte*>(&shield), sizeof(shield)}),
              "read shield failed");

        check(hp == 103 + i, "migrated hp mismatch");
        check(mp == 50 + i, "migrated mp mismatch");
        check(shield == 20, "v2 shield tick mismatch (expected 0 + 10 + 10 = 20)");
    }

    host.unload();
    check(!host.is_loaded(), "GameHost still loaded after unload()");
    check(!GameHost::is_library_mapped(v2_shadow), "v2 shadow .so is STILL mapped after unload!");
}
#else
void test_static_game_mode() {
    SimWorld world;
    GameHost host{world};

    check(host.load_static(&engine_game_get_api), "failed to load static game module");
    check(host.is_loaded() && host.is_static(), "GameHost state mismatch in static mode");
    check(StrView{host.game_api()->game_id} == "test_game_v1", "static game_id mismatch");

    for (int t = 0; t < 3; ++t) {
        host.tick(1.0 / 60.0);
    }

    auto tr_view = world.registry().view<const Transform>();
    check(tr_view.size() == 500u, "expected 500 live entities in static mode");

    const SchemaDesc* v1_schema = world.reflection().find("TestStats"_id);
    check(v1_schema != nullptr, "static mode TestStats schema missing");

    host.unload();
    check(!host.is_loaded(), "static GameHost still loaded after unload()");
}
#endif

} // namespace

int main() {
    try {
#if !defined(ENGINE_STATIC_GAME)
        test_dynamic_hot_reload_and_migration();
#else
        test_static_game_mode();
#endif
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
