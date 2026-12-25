#include <engine/core/scalars.hpp>
#include <openbof/contract.hpp>

#include <cstring>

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

    if (services->render && services->render->set_camera && services->render->draw_meshes &&
        services->render->draw_sprites) {
        openbof::CameraView cam{};
        cam.target = {0.0f, 0.0f, 0.0f};
        cam.angles = {0.0f, 0.0f, 0.0f};
        cam.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
        cam.distance = 8.0f;
        cam.focal_length = 1.6f;
        cam.near_plane = 0.1f;
        cam.far_plane = 200.0f;
        cam.allow_widescreen = true;
        (void)services->render->set_camera(services->host, &cam);

        const openbof::MeshVertex verts[3] = {
            {{-2.0f, -1.5f, 0.0f}, {0.0f, 0.0f}, {0.9f, 0.2f, 0.2f, 1.0f}, {0.0f, 0.0f, 1.0f}},
            {{2.0f, -1.5f, 0.0f}, {1.0f, 0.0f}, {0.9f, 0.2f, 0.2f, 1.0f}, {0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.5f, 0.0f}, {0.5f, 1.0f}, {0.9f, 0.2f, 0.2f, 1.0f}, {0.0f, 0.0f, 1.0f}},
        };
        openbof::MeshDraw mesh{};
        mesh.vertices = verts;
        mesh.vertex_count = 3u;
        mesh.layer = 1u;
        mesh.depth_test = true;
        mesh.depth_write = true;
        (void)services->render->draw_meshes(services->host, &mesh, 1u);

        openbof::SpriteDraw sprite{};
        sprite.position = {1.5f, -0.5f, 0.5f};
        sprite.size = {1.2f, 1.2f};
        sprite.pivot = {0.5f, 1.0f};
        sprite.uv_max = {1.0f, 1.0f};
        sprite.color = {0.2f, 0.4f, 1.0f, 1.0f};
        sprite.layer = 2u;
        sprite.world_space = true;
        sprite.depth_test = true;
        (void)services->render->draw_sprites(services->host, &sprite, 1u);
    }

    const openbof::Quad2D quad{
        state->pos_x, state->pos_y, 0.25f, 0.25f, {0.2f, 0.8f, 0.4f, 1.0f}, 1u,
    };
    const openbof::DrawList2D list{
        {0.05f, 0.05f, 0.1f, 1.0f},
        &quad,
        1u,
    };
    (void)services->draw_2d(services->host, &list);

    if (services->submit_hud) {
        openbof::Label2D lbl{};
        lbl.x = 0.05f;
        lbl.y = 0.05f;
        lbl.height = 0.14f;
        lbl.text = "E1";
        lbl.color = {1.0f, 1.0f, 1.0f, 1.0f};
        lbl.layer = 5u;
        openbof::FrameHUD hud{};
        hud.active_mode = "test";
        hud.location = "area";
        hud.status_banner = "ok";
        hud.labels = &lbl;
        hud.label_count = 1u;
        (void)services->submit_hud(services->host, &hud);
    }
}

bool TestQueryDomainJson(const openbof::HostServiceTable* services, openbof::StrView domain_name, char* out_json,
                         usize out_capacity, usize* out_size) {
    if (!services || !domain_name.utf8 || !out_size) return false;
    const char* payload = nullptr;
    if (domain_name.size == 5u && std::memcmp(domain_name.utf8, "party", 5u) == 0) {
        payload = R"({"leader":"ModuleHero","members":[{"name":"ModuleHero","level":5}]})";
    } else {
        return false;
    }
    const usize len = std::strlen(payload);
    *out_size = len;
    if (!out_json || out_capacity < len + 1u) return false;
    std::memcpy(out_json, payload, len + 1u);
    return true;
}

bool TestExecDevCommand(const openbof::HostServiceTable* services, openbof::StrView command_line, char* out_reply,
                        usize out_capacity, usize* out_size) {
    if (!services || !command_line.utf8 || !out_size) return false;
    const char* reply = nullptr;
    if (command_line.size == 4u && std::memcmp(command_line.utf8, "ping", 4u) == 0) {
        reply = "pong_from_module";
    } else {
        return false;
    }
    const usize len = std::strlen(reply);
    *out_size = len;
    if (!out_reply || out_capacity < len + 1u) return false;
    std::memcpy(out_reply, reply, len + 1u);
    return true;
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
    nullptr,
    &TestQueryDomainJson,
    &TestExecDevCommand,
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
