#include <engine/sim/game_host.hpp>

#include <algorithm>

namespace sim {

GameHost::GameHost(SimWorld& world, core::JobSystem* jobs, core::AssetSystem* assets, core::StringInterner* interner,
                   core::RNGHub* rng)
    : m_world(world), m_rng(rng) {
    core::StringInterner* effective_interner = interner != nullptr ? interner : &core::GlobalInterner();

    m_api.abi_version = ENGINE_GAME_API_VERSION;
    m_api.struct_size = static_cast<u32>(sizeof(EngineApi));
    m_api.host = this;
    m_api.world = &m_world;
    m_api.registry = &m_world.Registry();
    m_api.meta_ctx = &m_world.MetaCtx();
    m_api.jobs = jobs;
    m_api.assets = assets;
    m_api.interner = effective_interner;
    m_api.rng = rng;
    m_api.alloc_fn = &core::HeapAlloc;
    m_api.free_fn = &core::HeapFree;
    m_api.register_component = &GameHost::CbRegisterComponent;
    m_api.register_system = &GameHost::CbRegisterSystem;
    m_api.track_connection = &GameHost::CbTrackConnection;

    m_render_services = {
        contract::kContractABIVersion, static_cast<u32>(sizeof(contract::RenderServiceTable)),
        &GameHost::CbUploadTexture,    &GameHost::CbSetPalette,
        &GameHost::CbSetCamera,        &GameHost::CbSetEnvironment,
        &GameHost::CbDrawMeshes,       &GameHost::CbDrawSprites,
    };
    m_audio_services = {
        contract::kContractABIVersion, static_cast<u32>(sizeof(contract::AudioServiceTable)),
        &GameHost::CbLoadBank,         &GameHost::CbPlayMusic,
        &GameHost::CbStopMusic,        &GameHost::CbPlaySound,
        &GameHost::CbPlayVoice,        &GameHost::CbSetReverb,
        &GameHost::CbSetVolume,        &GameHost::CbSubmitPCM,
    };
    m_vfs_services = {
        contract::kContractABIVersion, static_cast<u32>(sizeof(contract::VFSServiceTable)),
        &GameHost::CbStatFile,         &GameHost::CbReadFile,
        &GameHost::CbPrefetchFile,     &GameHost::CbGetContent,
    };
    m_ui_services = {
        contract::kContractABIVersion, static_cast<u32>(sizeof(contract::UIServiceTable)),
        &GameHost::CbShowScreen,       &GameHost::CbHideScreen,
        &GameHost::CbSetUIValue,       &GameHost::CbNotify,
        &GameHost::CbRumble,
    };

    m_services.abi_version = contract::kContractABIVersion;
    m_services.struct_size = static_cast<u32>(sizeof(contract::HostServiceTable));
    m_services.capability_flags =
        contract::kServiceCapLogging | contract::kServiceCapArenaTlsf | contract::kServiceCapPodEvents |
        contract::kServiceCapStateHandover | contract::kServiceCapInstanceStorage | contract::kServiceCapInput |
        contract::kServiceCapDraw2D | contract::kServiceCapSystemRegistration | contract::kServiceCapFrameHUD |
        contract::kServiceCapRender | contract::kServiceCapAudio | contract::kServiceCapVFS | contract::kServiceCapUI;
    m_services.reserved = 0u;
    m_services.host = this;
    m_services.heap_alloc = &core::HeapAlloc;
    m_services.heap_free = &core::HeapFree;
    m_services.frame_alloc = &GameHost::CbFrameAlloc;
    m_services.scene_alloc = &GameHost::CbSceneAlloc;
    m_services.scene_reset = &GameHost::CbSceneReset;
    // Publish allocation callbacks only after the live world's fixed pool is ready.
    (void)m_world.TlsfPool();
    m_services.tlsf_alloc = &GameHost::CbTlsfAlloc;
    m_services.tlsf_free = &GameHost::CbTlsfFree;
    m_services.memory_telemetry = &GameHost::CbMemoryTelemetry;
    m_services.log_write = &GameHost::CbLogWrite;
    m_services.log_should_emit = &GameHost::CbLogShouldEmit;
    m_services.emit_event = &GameHost::CbEmitEvent;
    m_services.trigger_event = &GameHost::CbTriggerEvent;
    m_services.subscribe_event = &GameHost::CbSubscribeEvent;
    m_services.unsubscribe_event = &GameHost::CbUnsubscribeEvent;
    m_services.frame_index = &GameHost::CbFrameIndex;
    m_services.rng_next_u64 = &GameHost::CbRngNextU64;
    m_services.instance_storage = &GameHost::CbInstanceStorage;
    m_services.read_input = &GameHost::CbReadInput;
    m_services.draw_2d = &GameHost::CbDraw2d;
    m_services.register_system = &GameHost::CbRegisterModuleSystem;
    m_services.submit_hud = &GameHost::CbSubmitHud;
    m_services.render = &m_render_services;
    m_services.audio = &m_audio_services;
    m_services.vfs = &m_vfs_services;
    m_services.ui = &m_ui_services;

    // Create the shared render channel in the engine before any reloadable module can subscribe.
    m_world.Events().reserve<RenderExtractEvent>(0);
    m_world.EventsBus().ConnectScoped<PodBoundaryEvent, &GameHost::OnPodBoundaryEvent>(m_host_internal_connections,
                                                                                       *this);
}

GameHost::~GameHost() {
    Unload();
    m_host_internal_connections.DisconnectAll();
}

StrView GameHost::ActiveGameId() const noexcept {
    if (m_game_module_api != nullptr && m_game_module_api->game_id != nullptr) {
        return StrView{m_game_module_api->game_id};
    }
    if (m_game_api != nullptr && m_game_api->game_id != nullptr) {
        return StrView{m_game_api->game_id};
    }
    return {};
}

bool GameHost::IsLibraryMapped(StrView path_substring) noexcept {
    return core::DynLib::IsModuleMapped(path_substring);
}

void GameHost::Tick(f64 dt) {
    m_world.Tick(dt);
    if (m_game_module_api != nullptr) {
        if (m_game_module_api->on_tick != nullptr) {
            m_game_module_api->on_tick(&m_services, dt);
        }
    } else if (m_game_api != nullptr && m_game_api->on_tick != nullptr) {
        m_game_api->on_tick(&m_api, dt);
    }
}

void GameHost::RenderExtract(f64 alpha) {
    const f64 clamped = std::clamp(alpha, 0.0, 1.0);
    if (m_game_module_api != nullptr && m_game_module_api->on_render_extract != nullptr) {
        m_game_module_api->on_render_extract(&m_services, clamped);
    } else if (m_game_api != nullptr) {
        m_world.EventsBus().Trigger<RenderExtractEvent>(RenderExtractEvent{clamped});
    }
}

} // namespace sim
