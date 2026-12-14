#include <engine/sim/game_host.hpp>

#include <cstddef>

namespace {

using namespace engine::sim;
using namespace engine::core::literals;

// V2 reorders hp/mp AND adds a brand-new `shield` field!
struct TestStats {
    i64 mp = 0;
    i64 shield = 0;
    i64 hp = 0;
};

void stats_tick_v2(void* reg_ptr, f64, void*) {
    auto& reg = *static_cast<entt::registry*>(reg_ptr);
    auto view = reg.view<TestStats>();
    for (const entt::entity e : view) {
        view.get<TestStats>(e).shield += 10;
    }
}

bool game_on_load_v2(const EngineApiV1* api, bool) {
    bind_game_meta_context(api);

    SchemaDesc schema{};
    schema.fields = {
        FieldDesc{"mp", "mp"_id, offsetof(TestStats, mp), sizeof(i64), FieldKind::I64},
        FieldDesc{"shield", "shield"_id, offsetof(TestStats, shield), sizeof(i64), FieldKind::I64},
        FieldDesc{"hp", "hp"_id, offsetof(TestStats, hp), sizeof(i64), FieldKind::I64},
    };
    if (!register_game_component<TestStats>(api, "TestStats"_id, "TestStats", schema)) {
        return false;
    }

    return register_game_system(api, SimPhase::Sim, "stats_tick"_id, &stats_tick_v2);
}

void game_on_unload_v2(const EngineApiV1*, bool) {}

void game_on_tick_v2(const EngineApiV1*, f64) {}

const GameApiV1 kGameApiV2{
    ENGINE_GAME_API_VERSION,
    static_cast<u32>(sizeof(GameApiV1)),
    "test_game_v2",
    &game_on_load_v2,
    &game_on_unload_v2,
    &game_on_tick_v2,
};

} // namespace

extern "C" {
#if defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const GameApiV1* engine_game_get_api(void) {
    return &kGameApiV2;
}
}
