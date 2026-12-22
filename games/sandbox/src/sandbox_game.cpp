#define OPENBOF3_IMPLEMENT_GAME_MODULE
#include <openbof/sdk/game_api.h>

#include "sandbox_render.hpp"
#include "sandbox_state.hpp"

#include <cstring>
#include <new>

namespace {

using namespace sandbox;

bool sandbox_on_load(const EngineServices* services, bool is_reload) {
    if (!engine_supports_play(services) || services->frame_index == nullptr) return false;
    SandboxState* storage = get_state(services);
    if (!storage) return false;

    auto* state = new (storage) SandboxState{};
    state->services = services;
    if (!is_reload) {
        init_bodies(state->bodies);
    }

    if (engine_supports_system_registration(services)) {
        if (!services->register_system(services->host, ENGINE_SIM_PHASE_SIM, "sandbox.rover_step", &rover_step_cb,
                                       state, 0)) {
            return false;
        }
        state->system_registered = true;
    }
    return true;
}

void sandbox_on_unload(const EngineServices*, bool) {}

void sandbox_on_tick(const EngineServices* services, f64 dt) {
    SandboxState* state = get_state(services);
    if (!state) return;
    if (!state->system_registered) {
        rover_step(*state, dt);
    }
}

void sandbox_on_render_extract(const EngineServices* services, f64) {
    const SandboxState* state = get_state(services);
    if (!state) return;
    render_rover(services, *state);
}

bool sandbox_serialize_state(const EngineServices* services, const EngineStateWriter* writer) {
    const SandboxState* state = get_state(services);
    if (!state || !writer || !writer->write) return false;
    SandboxSnapshot snap{};
    snap.magic = kStateMagic;
    snap.body_count = static_cast<u32>(state->bodies.size());
    snap.bodies = state->bodies;
    return writer->write(writer->ctx, kStateSchemaVersion, &snap, sizeof(snap));
}

bool sandbox_deserialize_state(const EngineServices* services, const EngineStateView* view) {
    if (!view || !view->data || view->schema_version != kStateSchemaVersion || view->size != sizeof(SandboxSnapshot)) {
        return false;
    }
    SandboxState* state = get_state(services);
    if (!state) return false;

    SandboxSnapshot snap{};
    std::memcpy(&snap, view->data, sizeof(snap));
    if (snap.magic != kStateMagic || snap.body_count != kBodyCount) return false;

    for (const auto& body : snap.bodies) {
        if (!std::isfinite(body.x) || !std::isfinite(body.z) || !std::isfinite(body.vx) || !std::isfinite(body.vz)) {
            return false;
        }
        if (body.role != kRolePlayer && body.role != kRoleBeacon) return false;
    }
    state->bodies = snap.bodies;
    return true;
}

constexpr GameModuleApi kSandboxModuleApi{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<u32>(sizeof(GameModuleApi)),
    kStateSchemaVersion,
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER |
        ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT,
    "sandbox.tc",
    "0.1.0",
    &sandbox_on_load,
    nullptr,
    &sandbox_on_unload,
    &sandbox_on_tick,
    &sandbox_on_render_extract,
    &sandbox_serialize_state,
    &sandbox_deserialize_state,
};

} // namespace

extern "C" {

// Legacy shared-registry symbols (engine_game_get_api / openbof3_game_get_api) are intentionally
// removed: no caller or test loads them explicitly from libsandbox_game.so, and GameHost always
// negotiates the flat C11 GameModuleApi entry point below.
OPENBOF3_GAME_MODULE_EXPORT const GameModuleApi* engine_game_module_get_api(void) {
    return &kSandboxModuleApi;
}
}
