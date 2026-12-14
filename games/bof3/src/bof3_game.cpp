#include <bof3/game_state.hpp>
#include <openbof3/sdk/ecs.hpp>
#include <openbof3/sdk/game_api.hpp>

#include <cstddef>

namespace {

using namespace engine::types;
using namespace engine::core::literals;
using bof3::FieldTravelState;
using engine::sim::FieldDesc;
using engine::sim::FieldKind;
using engine::sim::SchemaDesc;
using engine::sim::SimPhase;

void field_travel_tick(void* reg_ptr, f64 dt, void*) {
    auto& reg = *static_cast<entt::registry*>(reg_ptr);
    const auto fdt = static_cast<f32>(dt);
    auto view = reg.view<FieldTravelState>();
    for (const entt::entity entity : view) {
        auto& travel = view.get<FieldTravelState>(entity);
        travel.x += travel.vx * fdt;
        travel.z += travel.vz * fdt;
        ++travel.steps;
    }
}

bool bof3_on_load(const EngineApi* api, bool is_reload) {
    engine::sim::bind_game_meta_context(api);

    SchemaDesc schema{};
    schema.fields = {
        FieldDesc{"x", "x"_id, offsetof(FieldTravelState, x), sizeof(f32), FieldKind::F32},
        FieldDesc{"y", "y"_id, offsetof(FieldTravelState, y), sizeof(f32), FieldKind::F32},
        FieldDesc{"z", "z"_id, offsetof(FieldTravelState, z), sizeof(f32), FieldKind::F32},
        FieldDesc{"vx", "vx"_id, offsetof(FieldTravelState, vx), sizeof(f32), FieldKind::F32},
        FieldDesc{"vz", "vz"_id, offsetof(FieldTravelState, vz), sizeof(f32), FieldKind::F32},
        FieldDesc{"steps", "steps"_id, offsetof(FieldTravelState, steps), sizeof(u32), FieldKind::U32},
        FieldDesc{"area_hash", "area_hash"_id, offsetof(FieldTravelState, area_hash), sizeof(u32), FieldKind::U32},
        FieldDesc{"zenny", "zenny"_id, offsetof(FieldTravelState, zenny), sizeof(i64), FieldKind::I64},
        FieldDesc{"hero_hp", "hero_hp"_id, offsetof(FieldTravelState, hero_hp), sizeof(i64), FieldKind::I64},
    };

    if (!engine::sim::register_game_component<FieldTravelState>(api, "bof3.field_travel"_id, "FieldTravelState",
                                                                schema)) {
        return false;
    }

    if (!is_reload) {
        auto& reg = *static_cast<entt::registry*>(api->registry);
        const entt::entity hero = reg.create();
        reg.emplace<FieldTravelState>(hero, FieldTravelState{2.0f, 1.0f, 2.0f, 1.5f, 0.75f, 0, 0x00A001u, 1500, 320});
    }

    return engine::sim::register_game_system(api, SimPhase::Sim, "bof3.field_travel_tick"_id, &field_travel_tick);
}

void bof3_on_unload(const EngineApi*, bool) {}

void bof3_on_tick(const EngineApi*, f64) {}

const GameApi kBof3GameApi{
    ENGINE_GAME_API_VERSION, static_cast<u32>(sizeof(GameApi)), "bof3.base", &bof3_on_load, &bof3_on_unload,
    &bof3_on_tick,
};

} // namespace

extern "C" {

const GameApi* engine_game_get_api(void) {
    return &kBof3GameApi;
}

const GameApi* openbof3_game_get_api(void) {
    return &kBof3GameApi;
}
}
