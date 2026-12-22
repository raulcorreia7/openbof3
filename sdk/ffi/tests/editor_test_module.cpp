#include <engine/sim/game_api_abi.h>
#include <foundation/base/scalars.hpp>

namespace {

using namespace foundation::scalars;

struct EditorTestState {
    u64 ticks = 0u;
    f32 pos_x = 0.25f;
    f32 pos_y = 0.25f;
};

struct EditorTestSnapshot {
    u64 ticks = 0u;
    f32 pos_x = 0.25f;
    f32 pos_y = 0.25f;
};

bool test_on_load(const EngineServices* services, bool is_reload) {
    if (!engine_validate_services_abi(services)) return false;
    auto* state =
        static_cast<EditorTestState*>(services->instance_storage(services->host, sizeof(EditorTestState), 8u));
    if (!state) return false;
    if (!is_reload) {
        *state = EditorTestState{};
    }
    if (services->log_write) {
        services->log_write(ENGINE_LOG_CHANNEL_GAME, ENGINE_LOG_LEVEL_INFO, __FILE__, static_cast<u32>(__LINE__),
                            is_reload ? "editor_test_module reloaded" : "editor_test_module loaded");
    }
    return true;
}

void test_on_unload(const EngineServices* services, bool is_reload) {
    if (services && services->log_write) {
        services->log_write(ENGINE_LOG_CHANNEL_GAME, ENGINE_LOG_LEVEL_INFO, __FILE__, static_cast<u32>(__LINE__),
                            is_reload ? "editor_test_module reloading" : "editor_test_module unloaded");
    }
}

void test_on_tick(const EngineServices* services, f64 dt) {
    auto* state =
        static_cast<EditorTestState*>(services->instance_storage(services->host, sizeof(EditorTestState), 8u));
    if (!state) return;
    if (services->frame_alloc) {
        (void)services->frame_alloc(services->host, 256u, 16u);
    }
    ++state->ticks;
    EngineGameInput input{};
    if (services->read_input && services->read_input(services->host, &input)) {
        const f32 step = static_cast<f32>(dt) * 0.5f;
        state->pos_x += input.move_x * step;
        state->pos_y += input.move_y * step;
        if ((input.held_mask & ENGINE_INPUT_RIGHT) != 0u) state->pos_x += 0.25f;
        if ((input.held_mask & ENGINE_INPUT_LEFT) != 0u) state->pos_x -= 0.25f;
    }
}

void test_on_render_extract(const EngineServices* services, f64) {
    auto* state =
        static_cast<EditorTestState*>(services->instance_storage(services->host, sizeof(EditorTestState), 8u));
    if (!state || !services->draw_2d) return;

    const EngineQuad quad{
        state->pos_x, state->pos_y, 0.25f, 0.25f, {0.2f, 0.8f, 0.4f, 1.0f}, 1u,
    };
    const EngineDrawList list{
        {0.05f, 0.05f, 0.1f, 1.0f},
        &quad,
        1u,
    };
    (void)services->draw_2d(services->host, &list);
}

bool test_serialize_state(const EngineServices* services, const EngineStateWriter* writer) {
    if (!services || !writer || !writer->write) return false;
    auto* state =
        static_cast<EditorTestState*>(services->instance_storage(services->host, sizeof(EditorTestState), 8u));
    if (!state) return false;
    const EditorTestSnapshot snap{state->ticks, state->pos_x, state->pos_y};
    return writer->write(writer->ctx, 1u, &snap, sizeof(snap));
}

bool test_deserialize_state(const EngineServices* services, const EngineStateView* view) {
    if (!services || !view || !view->data || view->schema_version != 1u || view->size != sizeof(EditorTestSnapshot)) {
        return false;
    }
    auto* state =
        static_cast<EditorTestState*>(services->instance_storage(services->host, sizeof(EditorTestState), 8u));
    if (!state) return false;
    const auto* snap = static_cast<const EditorTestSnapshot*>(view->data);
    state->ticks = snap->ticks;
    state->pos_x = snap->pos_x;
    state->pos_y = snap->pos_y;
    return true;
}

const GameModuleApi kEditorTestModuleApi{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<u32>(sizeof(GameModuleApi)),
    1u,
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER,
    "editor.test.module",
    "1.0.0",
    &test_on_load,
    nullptr,
    &test_on_unload,
    &test_on_tick,
    &test_on_render_extract,
    &test_serialize_state,
    &test_deserialize_state,
};

} // namespace

extern "C" {
#if defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const GameModuleApi* engine_game_module_get_api(void) {
    return &kEditorTestModuleApi;
}
}
