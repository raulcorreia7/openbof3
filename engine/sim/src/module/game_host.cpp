#include <engine/sim/game_host.hpp>

#include <algorithm>

namespace engine::sim {

GameHost::GameHost(SimWorld& world, core::JobSystem* jobs, core::AssetStore* assets, core::StringInterner* interner,
                   core::RngHub* rng)
    : world_(world), rng_(rng) {
    core::StringInterner* effective_interner = interner != nullptr ? interner : &core::global_interner();

    api_.abi_version = ENGINE_GAME_API_VERSION;
    api_.struct_size = static_cast<u32>(sizeof(EngineApi));
    api_.host = this;
    api_.world = &world_;
    api_.registry = &world_.registry();
    api_.meta_ctx = &world_.meta_ctx();
    api_.jobs = jobs;
    api_.assets = assets;
    api_.interner = effective_interner;
    api_.rng = rng;
    api_.alloc_fn = &core::engine_alloc;
    api_.free_fn = &core::engine_free;
    api_.register_component = &GameHost::cb_register_component;
    api_.register_system = &GameHost::cb_register_system;
    api_.track_connection = &GameHost::cb_track_connection;

    services_.abi_version = ENGINE_CONTRACT_ABI_VERSION;
    services_.struct_size = static_cast<u32>(sizeof(EngineServices));
    services_.capability_flags = ENGINE_SERVICE_CAP_LOGGING | ENGINE_SERVICE_CAP_ARENA_TLSF |
                                 ENGINE_SERVICE_CAP_POD_EVENTS | ENGINE_SERVICE_CAP_STATE_HANDOVER |
                                 ENGINE_SERVICE_CAP_INSTANCE_STORAGE | ENGINE_SERVICE_CAP_INPUT |
                                 ENGINE_SERVICE_CAP_DRAW_2D | ENGINE_SERVICE_CAP_SYSTEM_REGISTRATION |
                                 ENGINE_SERVICE_CAP_FRAME_HUD;
    services_.reserved = 0u;
    services_.host = this;
    services_.heap_alloc = &core::engine_alloc;
    services_.heap_free = &core::engine_free;
    services_.frame_alloc = &GameHost::cb_frame_alloc;
    services_.scene_alloc = &GameHost::cb_scene_alloc;
    services_.scene_reset = &GameHost::cb_scene_reset;
    // Publish allocation callbacks only after the live world's fixed pool is ready.
    (void)world_.tlsf_pool();
    services_.tlsf_alloc = &GameHost::cb_tlsf_alloc;
    services_.tlsf_free = &GameHost::cb_tlsf_free;
    services_.memory_telemetry = &GameHost::cb_memory_telemetry;
    services_.log_write = &GameHost::cb_log_write;
    services_.log_should_emit = &GameHost::cb_log_should_emit;
    services_.emit_event = &GameHost::cb_emit_event;
    services_.trigger_event = &GameHost::cb_trigger_event;
    services_.subscribe_event = &GameHost::cb_subscribe_event;
    services_.unsubscribe_event = &GameHost::cb_unsubscribe_event;
    services_.frame_index = &GameHost::cb_frame_index;
    services_.rng_next_u64 = &GameHost::cb_rng_next_u64;
    services_.instance_storage = &GameHost::cb_instance_storage;
    services_.read_input = &GameHost::cb_read_input;
    services_.draw_2d = &GameHost::cb_draw_2d;
    services_.register_system = &GameHost::cb_register_module_system;
    services_.submit_hud = &GameHost::cb_submit_hud;

    // Create the shared render channel in the engine before any reloadable module can subscribe.
    world_.events().reserve<RenderExtractEvent>(0);
    world_.event_bus().connect_scoped<PodBoundaryEvent, &GameHost::on_pod_boundary_event>(host_internal_connections_,
                                                                                          *this);
}

GameHost::~GameHost() {
    unload();
    host_internal_connections_.disconnect_all();
}

StrView GameHost::active_game_id() const noexcept {
    if (game_module_api_ != nullptr && game_module_api_->game_id != nullptr) {
        return StrView{game_module_api_->game_id};
    }
    if (game_api_ != nullptr && game_api_->game_id != nullptr) {
        return StrView{game_api_->game_id};
    }
    return {};
}

bool GameHost::is_library_mapped(StrView path_substring) noexcept {
    return core::DynLib::is_module_mapped(path_substring);
}

void GameHost::tick(f64 dt) {
    world_.tick(dt);
    if (game_module_api_ != nullptr) {
        if (game_module_api_->on_tick != nullptr) {
            game_module_api_->on_tick(&services_, dt);
        }
    } else if (game_api_ != nullptr && game_api_->on_tick != nullptr) {
        game_api_->on_tick(&api_, dt);
    }
}

void GameHost::render_extract(f64 alpha) {
    const f64 clamped = std::clamp(alpha, 0.0, 1.0);
    if (game_module_api_ != nullptr && game_module_api_->on_render_extract != nullptr) {
        game_module_api_->on_render_extract(&services_, clamped);
    } else if (game_api_ != nullptr) {
        world_.event_bus().trigger<RenderExtractEvent>(RenderExtractEvent{clamped});
    }
}

} // namespace engine::sim
