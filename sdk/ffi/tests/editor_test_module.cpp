#include <engine/base/scalars.hpp>
#include <openbof/contract.hpp>

namespace {

using namespace core;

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

bool TestOnLoad(const openbof::HostServiceTable* services, bool is_reload) {
    if (!openbof::ValidateServicesABI(services)) return false;
    auto* state =
        static_cast<EditorTestState*>(services->instance_storage(services->host, sizeof(EditorTestState), 8u));
    if (!state) return false;
    if (!is_reload) {
        *state = EditorTestState{};
    }
    if (services->log_write) {
        services->log_write(openbof::kLogChannelGame, openbof::kLogLevelInfo, __FILE__, static_cast<u32>(__LINE__),
                            is_reload ? "editor_test_module reloaded" : "editor_test_module loaded");
    }
    return true;
}

void TestOnUnload(const openbof::HostServiceTable* services, bool is_reload) {
    if (services && services->log_write) {
        services->log_write(openbof::kLogChannelGame, openbof::kLogLevelInfo, __FILE__, static_cast<u32>(__LINE__),
                            is_reload ? "editor_test_module reloading" : "editor_test_module unloaded");
    }
}

void TestOnTick(const openbof::HostServiceTable* services, f64 dt) {
    auto* state =
        static_cast<EditorTestState*>(services->instance_storage(services->host, sizeof(EditorTestState), 8u));
    if (!state) return;
    if (services->frame_alloc) {
        (void)services->frame_alloc(services->host, 256u, 16u);
    }
    ++state->ticks;
    openbof::GameInput input{};
    if (services->read_input && services->read_input(services->host, &input)) {
        const f32 step = static_cast<f32>(dt) * 0.5f;
        state->pos_x += input.move_x * step;
        state->pos_y += input.move_y * step;
        if ((input.held_mask & openbof::kInputRight) != 0u) state->pos_x += 0.25f;
        if ((input.held_mask & openbof::kInputLeft) != 0u) state->pos_x -= 0.25f;
    }
}

void TestOnRenderExtract(const openbof::HostServiceTable* services, f64) {
    auto* state =
        static_cast<EditorTestState*>(services->instance_storage(services->host, sizeof(EditorTestState), 8u));
    if (!state || !services->draw_2d) return;

    const openbof::Quad2D quad{
        state->pos_x, state->pos_y, 0.25f, 0.25f, {0.2f, 0.8f, 0.4f, 1.0f}, 1u,
    };
    const openbof::DrawList2D list{
        {0.05f, 0.05f, 0.1f, 1.0f},
        &quad,
        1u,
    };
    (void)services->draw_2d(services->host, &list);
}

bool TestSerializeState(const openbof::HostServiceTable* services, const openbof::StateWriter* writer) {
    if (!services || !writer || !writer->write) return false;
    auto* state =
        static_cast<EditorTestState*>(services->instance_storage(services->host, sizeof(EditorTestState), 8u));
    if (!state) return false;
    const EditorTestSnapshot snap{state->ticks, state->pos_x, state->pos_y};
    return writer->write(writer->ctx, 1u, &snap, sizeof(snap));
}

bool TestDeserializeState(const openbof::HostServiceTable* services, const openbof::StateView* view) {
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

const openbof::GameModuleContract kEditorTestModuleApi{
    openbof::kContractABIVersion,
    static_cast<u32>(sizeof(openbof::GameModuleContract)),
    1u,
    openbof::kModuleFlagHotReloadable | openbof::kModuleFlagStateHandover,
    "editor.test.module",
    "1.0.0",
    &TestOnLoad,
    nullptr,
    &TestOnUnload,
    &TestOnTick,
    &TestOnRenderExtract,
    &TestSerializeState,
    &TestDeserializeState,
};

} // namespace

extern "C" {
#if defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const openbof::GameModuleContract* engine_game_module_get_api(void) {
    return &kEditorTestModuleApi;
}
}
