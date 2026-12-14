#include <openbof3/sdk/ecs.hpp>
#include <openbof3/sdk/game_api.hpp>

#include <cstddef>
#include <cstdint>

namespace {

using namespace engine::types;
using namespace engine::core::literals;
using engine::core::StrId;
using engine::sim::FieldDesc;
using engine::sim::FieldKind;
using engine::sim::SchemaDesc;
using engine::sim::SimPhase;

struct RoverMotion {
    f32 x = 0.0f;
    f32 z = 0.0f;
    f32 vx = 2.0f;
    f32 vz = 1.0f;
    u32 steps = 0;
};

static_assert(std::is_trivially_copyable_v<RoverMotion>);

void rover_step(void* reg_ptr, f64 dt, void*) {
    auto& reg = *static_cast<entt::registry*>(reg_ptr);
    const f32 fdt = static_cast<f32>(dt);
    auto view = reg.view<RoverMotion>();
    for (auto entity : view) {
        auto& m = view.get<RoverMotion>(entity);
        m.x += m.vx * fdt;
        m.z += m.vz * fdt;
        ++m.steps;
    }
}

bool sandbox_on_load(const EngineApi* api, bool is_reload) {
    engine::sim::bind_game_meta_context(api);

    SchemaDesc schema{};
    schema.fields = {
        FieldDesc{"x", "x"_id, offsetof(RoverMotion, x), sizeof(f32), FieldKind::F32},
        FieldDesc{"z", "z"_id, offsetof(RoverMotion, z), sizeof(f32), FieldKind::F32},
        FieldDesc{"vx", "vx"_id, offsetof(RoverMotion, vx), sizeof(f32), FieldKind::F32},
        FieldDesc{"vz", "vz"_id, offsetof(RoverMotion, vz), sizeof(f32), FieldKind::F32},
        FieldDesc{"steps", "steps"_id, offsetof(RoverMotion, steps), sizeof(u32), FieldKind::U32},
    };

    if (!engine::sim::register_game_component<RoverMotion>(api, StrId{"sandbox.rover_motion"}, "RoverMotion", schema)) {
        return false;
    }

    if (!is_reload) {
        auto& reg = *static_cast<entt::registry*>(api->registry);
        for (u32 i = 0; i < 8; ++i) {
            const auto e = reg.create();
            reg.emplace<RoverMotion>(e, RoverMotion{static_cast<f32>(i), 0.0f, 2.0f, 0.5f, 0});
        }
    }

    return engine::sim::register_game_system(api, SimPhase::Sim, StrId{"sandbox.rover_step"}, &rover_step);
}

void sandbox_on_unload(const EngineApi*, bool) {}

void sandbox_on_tick(const EngineApi*, f64) {}

const GameApi kSandboxApi{
    ENGINE_GAME_API_VERSION,
    static_cast<u32>(sizeof(GameApi)),
    "sandbox.tc",
    &sandbox_on_load,
    &sandbox_on_unload,
    &sandbox_on_tick,
};

} // namespace

extern "C" {

const GameApi* engine_game_get_api(void) {
    return &kSandboxApi;
}

const GameApi* openbof3_game_get_api(void) {
    return &kSandboxApi;
}

}
