#include <engine/sim/game_host.hpp>

#include <cstddef>

namespace test_game {

using engine::i64;
using engine::u64;

struct TestStats {
    i64 hp = 0;
    i64 mp = 0;
};

struct Observer {
    u64 seen = 0;
    void on_add(entt::registry&, entt::entity) { ++seen; }
};

} // namespace test_game

namespace {

using namespace engine::sim;
using namespace engine::core::literals;
using test_game::Observer;
using test_game::TestStats;

Observer g_observer{};

void stats_tick_v1(void* reg_ptr, f64, void*) {
    auto& reg = *static_cast<entt::registry*>(reg_ptr);
    auto view = reg.view<TestStats>();
    for (const entt::entity e : view) {
        view.get<TestStats>(e).hp += 1;
    }
}

bool game_on_load_v1(const EngineApi* api, bool is_reload) {
    bind_game_meta_context(api);

    SchemaDesc schema{};
    schema.fields = {
        FieldDesc{"hp", "hp"_id, offsetof(TestStats, hp), sizeof(i64), FieldKind::I64},
        FieldDesc{"mp", "mp"_id, offsetof(TestStats, mp), sizeof(i64), FieldKind::I64},
    };
    if (!register_game_component<TestStats>(api, "TestStats"_id, "TestStats", schema)) {
        return false;
    }

    if (!register_game_system(api, SimPhase::Sim, "stats_tick"_id, &stats_tick_v1)) {
        return false;
    }

    auto& reg = *static_cast<entt::registry*>(api->registry);
    track_game_connection(api, reg.on_construct<TestStats>().connect<&Observer::on_add>(g_observer));

    if (!is_reload) {
        for (i64 i = 0; i < 500; ++i) {
            const entt::entity e = reg.create();
            reg.emplace<Transform>(
                e, Transform{Vec3{static_cast<f32>(i), static_cast<f32>(i * 2), static_cast<f32>(i * 3)}});
            reg.emplace<TestStats>(e, TestStats{100 + i, 50 + i});
        }
    }

    return true;
}

void game_on_unload_v1(const EngineApi*, bool) {}

void game_on_tick_v1(const EngineApi*, f64) {}

const GameApi kGameApi{
    ENGINE_GAME_API_VERSION, static_cast<u32>(sizeof(GameApi)), "test_game_v1", &game_on_load_v1, &game_on_unload_v1,
    &game_on_tick_v1,
};

} // namespace

extern "C" {
#if defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const GameApi*
engine_game_get_api(void) {
    return &kGameApi;
}
}
