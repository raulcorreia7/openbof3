#include <engine/core/raii/scope_exit.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <cmath>

namespace sim {

namespace internal {
u32 CbSubmitAuras(void* host, const AuraSample* samples, u32 count) noexcept;
bool CbSubmitVfxCues(void* host, const VfxCue* cues, u32 count) noexcept;
bool CbSubmitLocalLights(void* host, const LocalLight* lights, u32 count) noexcept;
bool CbSubmitShadowCasters(void* host, const ShadowCaster* casters, u32 count) noexcept;
u32 CbGetReplacedUiScreensMask(void* host) noexcept;
u8 CbPollUiAction(void* host, UiActionEvent* out_event) noexcept;
bool CbDrawText(void* host, const contract::UiTextDraw* desc) noexcept;
void CbSetMixQuality(void* host, u8 quality, u8 sfx_ducking) noexcept;
} // namespace internal

void GameHost::InitServiceTables() noexcept {
    m_render_services = {
        contract::kContractABIVersion,   static_cast<u32>(sizeof(contract::RenderServiceTable)),
        &GameHost::CbUploadTexture,      &GameHost::CbSetPalette,
        &GameHost::CbSetCamera,          &GameHost::CbSetEnvironment,
        &GameHost::CbDrawMeshes,         &GameHost::CbDrawSprites,
        &GameHost::CbCreateMesh,         &GameHost::CbDestroyMesh,
        &GameHost::CbDrawRetainedMeshes, &GameHost::CbCaptureBackdrop,
        &GameHost::CbSubmitDrawMeta,     &internal::CbSubmitVfxCues,
        &internal::CbSubmitLocalLights,  &internal::CbSubmitShadowCasters,
        &internal::CbSubmitAuras,        &GameHost::CbSetWorldCamera,
        &GameHost::CbCreateMaterial,     &GameHost::CbDestroyMaterial,
    };
    if (!m_runtime.Bridge().supports_shadow_casters) m_render_services.submit_shadow_casters = nullptr;
    m_audio_services = {
        contract::kContractABIVersion, static_cast<u32>(sizeof(contract::AudioServiceTable)),
        &GameHost::CbLoadBank,         &GameHost::CbPlayMusic,
        &GameHost::CbStopMusic,        &GameHost::CbPlaySound,
        &GameHost::CbPlayVoice,        &GameHost::CbSetReverb,
        &GameHost::CbSetVolume,        &GameHost::CbSubmitPCM,
        &GameHost::CbSetVoiceParams,   &GameHost::CbAttachSynth,
        &internal::CbSetMixQuality,
    };
    m_vfs_services = {
        contract::kContractABIVersion, static_cast<u32>(sizeof(contract::VFSServiceTable)),
        &GameHost::CbStatFile,         &GameHost::CbReadFile,
        &GameHost::CbPrefetchFile,     &GameHost::CbGetContent,
        &GameHost::CbReadFileRange,    &GameHost::CbReadSave,
        &GameHost::CbWriteSave,
    };
    m_ui_services = {
        contract::kContractABIVersion, static_cast<u32>(sizeof(contract::UIServiceTable)),
        &GameHost::CbShowScreen,       &GameHost::CbHideScreen,
        &GameHost::CbSetUIValue,       &GameHost::CbNotify,
        &GameHost::CbRumble,           &internal::CbGetReplacedUiScreensMask,
        &internal::CbPollUiAction,     &internal::CbDrawText,
    };
    m_video_services = {
        contract::kContractABIVersion, static_cast<u32>(sizeof(contract::VideoServiceTable)),
        &GameHost::CbVideoOpen,        &GameHost::CbVideoReadFrame,
        &GameHost::CbVideoClose,
    };
}

GameHost::GameHost(SimRuntime& runtime, core::JobSystem* jobs, core::AssetSystem* assets,
                   core::StringInterner* interner, core::RNGHub* rng)
    : m_runtime(runtime), m_rng(rng) {
    (void)jobs;
    (void)assets;
    (void)interner;

    InitServiceTables();

    m_services.abi_version = contract::kContractABIVersion;
    m_services.struct_size = static_cast<u32>(sizeof(contract::HostServiceTable));
    m_services.capability_flags =
        contract::kServiceCapLogging | contract::kServiceCapArenaTlsf | contract::kServiceCapPodEvents |
        contract::kServiceCapStateHandover | contract::kServiceCapInstanceStorage | contract::kServiceCapInput |
        contract::kServiceCapDraw2D | contract::kServiceCapSystemRegistration | contract::kServiceCapFrameHUD |
        contract::kServiceCapRender | contract::kServiceCapAudio | contract::kServiceCapVFS |
        contract::kServiceCapVideo | contract::kServiceCapWeatherMotion;
    m_services.reserved = 0u;
    m_services.host = this;
    m_services.heap_alloc = &core::HeapAlloc;
    m_services.heap_free = &core::HeapFree;
    m_services.frame_alloc = &GameHost::CbFrameAlloc;
    m_services.scene_alloc = &GameHost::CbSceneAlloc;
    m_services.scene_reset = &GameHost::CbSceneReset;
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
    if (m_runtime.Bridge().collect_ui_commands) {
        m_services.ui = &m_ui_services;
        m_services.capability_flags |= contract::kServiceCapUI;
    }
    m_services.video = &m_video_services;
    SyncActiveLocaleService();

    // Create the shared render channel in the engine before any reloadable module can subscribe.
    m_runtime.Events().reserve<RenderExtractEvent>(0);
    m_runtime.EventsBus().ConnectScoped<PodBoundaryEvent, &GameHost::OnPodBoundaryEvent>(m_host_internal_connections,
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
    return {};
}

f64 GameHost::NativeTickHz() const noexcept {
    if (m_game_module_api == nullptr) return 0.0;
    const f64 hz = contract::ModuleNativeTickHz(m_game_module_api, &m_services);
    constexpr f64 kMaxNativeTickHz = 1000.0;
    if (!std::isfinite(hz) || hz < 1.0 || hz > kMaxNativeTickHz) return 0.0;
    return hz;
}

bool GameHost::IsLibraryMapped(StrView path_substring) noexcept {
    return platform::os::DynLib::IsModuleMapped(path_substring);
}

void GameHost::SetActiveLocale(StrView bcp47) {
    m_runtime.Bridge().active_locale.assign(bcp47);
    SyncActiveLocaleService();
}

void GameHost::SyncActiveLocaleService() noexcept {
    try {
        const Str& bridge_loc = m_runtime.Bridge().active_locale;
        if (m_active_locale_cache != bridge_loc) {
            m_active_locale_cache = bridge_loc;
        }
    } catch (...) {
        m_active_locale_cache.clear();
    }
    m_services.active_locale = m_active_locale_cache.empty() ? nullptr : m_active_locale_cache.c_str();
}

void GameHost::Tick(f64 dt) {
    SyncActiveLocaleService();
    m_runtime.Bridge().frame.ui_commands.text_draws.clear();
    m_extract_text_draw_count = 0u;
    m_runtime.Tick(dt);
    if (m_game_module_api != nullptr && m_game_module_api->on_tick != nullptr) {
        m_game_module_api->on_tick(&m_services, dt);
    }
}

void GameHost::SetPreviewReframing(bool enabled) noexcept {
    if (enabled)
        m_services.capability_flags |= contract::kServiceCapPreviewReframing;
    else
        m_services.capability_flags &= ~contract::kServiceCapPreviewReframing;
}

void GameHost::RenderExtract(f64 alpha, bool precise_geometry) {
    SyncActiveLocaleService();
    auto& frame = m_runtime.Bridge().frame;
    frame.auras.count = 0u;
    if (m_extract_text_draw_count > 0u) {
        const usize drop_td = std::min(m_extract_text_draw_count, frame.ui_commands.text_draws.size());
        frame.ui_commands.text_draws.resize(frame.ui_commands.text_draws.size() - drop_td);
        const usize drop_lbl = std::min(m_extract_text_draw_count, frame.labels.size());
        frame.labels.resize(frame.labels.size() - drop_lbl);
        m_extract_text_draw_count = 0u;
    }
    const usize before_extract = frame.ui_commands.text_draws.size();
    auto track_extract = core::raii::MakeScopeExit([&] {
        const usize after_extract = m_runtime.Bridge().frame.ui_commands.text_draws.size();
        m_extract_text_draw_count = after_extract > before_extract ? (after_extract - before_extract) : 0u;
    });
    const f64 clamped = std::clamp(alpha, 0.0, 1.0);
    if (m_game_module_api != nullptr && m_game_module_api->on_render_extract != nullptr) {
        if (precise_geometry) m_services.capability_flags |= contract::kServiceCapPreciseGeometry;
        m_game_module_api->on_render_extract(&m_services, clamped);
        m_services.capability_flags &= ~contract::kServiceCapPreciseGeometry;
    }
}

} // namespace sim
