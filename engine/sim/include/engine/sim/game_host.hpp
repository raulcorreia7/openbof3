#pragma once

// Zero-UB dynamic hot-reload and static game-module host for libengine_sim.
// Supports:
//   1. Strictly flat C ABI EngineServices <-> GameModuleApi (zero EnTT/STL across DLL boundary,
//      versioned serialized state handover, flat POD event bridge, 5-tier arena/TLSF, structured logging).
//   2. Backward-compatible EngineApi <-> GameApi for existing modules.

#include <engine/base/arena.hpp>
#include <engine/base/asset_store.hpp>
#include <engine/base/dynlib.hpp>
#include <engine/base/jobs.hpp>
#include <engine/base/log.hpp>
#include <engine/base/memory_context.hpp>
#include <engine/base/rng.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/world.hpp>

#include <contract/game_module.hpp>
#include <cstring>
#include <entt/meta/factory.hpp>
#include <memory>
#include <type_traits>
#include <vector>

namespace sim {

class GameHost {
public:
    explicit GameHost(SimWorld& world, core::JobSystem* jobs = nullptr, core::AssetSystem* assets = nullptr,
                      core::StringInterner* interner = nullptr, core::RNGHub* rng = nullptr);
    ~GameHost();

    GameHost(const GameHost&) = delete;
    GameHost& operator=(const GameHost&) = delete;

    // Dynamic module loading: resolves cross-platform game.dll/.so/.dylib naming,
    // shadow-copies into a private 0700 temp directory, and loads with RTLD_NOW | RTLD_LOCAL.
    // When `entry_symbol` is null, auto-negotiates GameModuleApi first, then legacy GameApi.
    [[nodiscard]] bool LoadDynamic(StrView path_or_stem, cstr entry_symbol = nullptr);

    // Executes the full Pre-Unload Quiesce Protocol, versioned state handover capture,
    // dlclose() + dl_iterate_phdr unmap check, shadow-copy load, ABI validation, on_load(is_reload=true),
    // component schema migration / state restore. Rolls back to the previous module's preserved shadow on
    // failure, including when the source path was overwritten in place.
    [[nodiscard]] bool ReloadDynamic(StrView new_path_or_stem, cstr entry_symbol = nullptr);

    // Polls the loaded source shared library mtime and triggers reload_dynamic() if modified on disk.
    [[nodiscard]] bool PollHotReload();

    // In-process entry-point binding helper used by unit tests; production engine/game builds are always dynamic.
    [[nodiscard]] bool LoadStatic(contract::GameModuleEntryFn get_module_fn);
    [[nodiscard]] bool LoadStatic(EngineGameGetApiFn get_api_fn);

    // Lifecycle changes require an idle world. The host must outlive dispatch.
    void Unload();
    void Tick(f64 dt);
    // Invokes interpolated render extraction (alpha in [0, 1]) for decoupled presentation.
    void RenderExtract(f64 alpha);

    // Captures/restores flat binary module state across Play-In-Editor rollback snapshots.
    [[nodiscard]] bool SaveModuleState(u32& out_schema_version, std::vector<byte>& out_bytes) const;
    [[nodiscard]] bool RestoreModuleState(u32 schema_version, ByteSpan bytes);

    // Engine-side typed helpers for sending/receiving flat C POD boundary events with GameModuleApi modules.
    template <class PodT>
        requires std::is_trivially_copyable_v<PodT>
    bool EmitPodEvent(u64 event_type_id, const PodT& value) {
        return CbEmitEvent(this, event_type_id, &value, sizeof(PodT));
    }

    template <class PodT>
        requires std::is_trivially_copyable_v<PodT>
    bool TriggerPodEvent(u64 event_type_id, const PodT& value) {
        return CbTriggerEvent(this, event_type_id, &value, sizeof(PodT));
    }

    [[nodiscard]] bool IsLoaded() const noexcept { return m_game_module_api != nullptr || m_game_api != nullptr; }
    [[nodiscard]] bool IsModuleContract() const noexcept { return m_game_module_api != nullptr; }
    [[nodiscard]] bool IsStatic() const noexcept { return m_is_static; }
    [[nodiscard]] u64 ReloadGeneration() const noexcept { return m_reload_generation; }
    [[nodiscard]] StrView ActiveGameId() const noexcept;
    [[nodiscard]] const Str& SourcePath() const noexcept { return m_source_path; }
    [[nodiscard]] const Str& ShadowPath() const noexcept { return m_shadow_path; }
    [[nodiscard]] const Str& ShadowDir() const noexcept { return m_shadow_dir; }
    [[nodiscard]] const contract::HostServiceTable& Services() const noexcept { return m_services; }
    [[nodiscard]] const contract::GameModuleContract* ModuleApi() const noexcept { return m_game_module_api; }
    [[nodiscard]] const ::EngineApi& GetEngineApi() const noexcept { return m_api; }
    [[nodiscard]] const ::GameApi* GetGameApi() const noexcept { return m_game_api; }

    // Linux dl_iterate_phdr / Win32 GetModuleHandleW verification that a shared library is no longer mapped.
    [[nodiscard]] static bool IsLibraryMapped(StrView path_substring) noexcept;

private:
    struct RegisteredComponent {
        StrID type_id{};
        entt::id_type storage_id = 0;
        SchemaDesc schema;
        EngineGameSnapshotFn snapshot_fn = nullptr;
        EngineGameRestoreFn restore_fn = nullptr;
    };

    struct SchemaBuffer {
        StrID type_id{};
        SchemaDesc old_schema;
        std::vector<entt::entity> entities;
        std::vector<byte> raw_bytes;
    };

    struct HandoverState {
        u32 schema_version = 0;
        std::vector<byte> bytes;
        bool present = false;
    };

    struct PodEventSub {
        contract::EventSubscription handle = 0;
        u64 type_id = 0;
        contract::PodEventFn fn = nullptr;
        void* user_data = nullptr;
    };

    struct ResolvedModule {
        core::DynLib lib;
        Str shadow;
        Str resolved_source;
        Str entry_symbol;
        const contract::GameModuleContract* module_api = nullptr;
        const GameApi* legacy_api = nullptr;
    };

    static bool CbRegisterComponent(void* host_ptr, u64 type_id_raw, u64 storage_id_raw, const void* schema_ptr,
                                    EngineGameSnapshotFn snapshot_fn, EngineGameRestoreFn restore_fn);
    static bool CbRegisterSystem(void* host, u8 phase, u64 system_id, EngineGameSystemFn fn, void* user_data,
                                 i32 priority);
    static void CbTrackConnection(void* host, void* scoped_conn_ptr);

    static void* CbFrameAlloc(void* host_ptr, usize size, usize align);
    static void* CbSceneAlloc(void* host_ptr, usize size, usize align);
    static void CbSceneReset(void* host_ptr, cstr scene_name, bool decommit_excess);
    static void* CbTlsfAlloc(void* host_ptr, usize size, usize align);
    static void CbTlsfFree(void* host_ptr, void* ptr);
    static bool CbMemoryTelemetry(void* host_ptr, contract::MemoryStats* out_telemetry);
    static void CbLogWrite(u8 channel, u8 level, cstr file, u32 line, cstr message);
    static bool CbLogShouldEmit(u8 channel, u8 level);
    static bool CbEmitEvent(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size);
    static bool CbTriggerEvent(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size);
    static contract::EventSubscription CbSubscribeEvent(void* host_ptr, u64 event_type_id, contract::PodEventFn fn,
                                                        void* user_data);
    static void CbUnsubscribeEvent(void* host_ptr, contract::EventSubscription handle);
    static u64 CbFrameIndex(void* host_ptr);
    static u64 CbRngNextU64(void* host_ptr, u64 stream_id);
    static void* CbInstanceStorage(void* host, usize size, usize alignment) noexcept;
    static bool CbReadInput(void* host, contract::GameInput* out) noexcept;
    static bool CbDraw2d(void* host, const contract::DrawList2D* frame) noexcept;
    static bool CbRegisterModuleSystem(void* host_ptr, u8 phase_raw, cstr system_id, contract::SimSystemFn fn,
                                       void* user_data, i32 priority);
    static bool CbSubmitHud(void* host, const contract::FrameHUD* hud) noexcept;

    static bool CbUploadTexture(void* host, const contract::TextureUpload* texture) noexcept;
    static bool CbSetPalette(void* host, u64 palette_id, const u32* rgba8, usize count) noexcept;
    static bool CbSetCamera(void* host, const contract::CameraView* camera) noexcept;
    static bool CbSetEnvironment(void* host, const contract::SceneEnvironment* env) noexcept;
    static bool CbDrawMeshes(void* host, const contract::MeshDraw* meshes, usize count) noexcept;
    static bool CbDrawSprites(void* host, const contract::SpriteDraw* sprites, usize count) noexcept;

    static bool CbLoadBank(void* host, u64 bank_id, const u8* data, usize size) noexcept;
    static bool CbPlayMusic(void* host, u64 track_id, f32 gain, bool loop) noexcept;
    static bool CbStopMusic(void* host, u32 fade_ms) noexcept;
    static bool CbPlaySound(void* host, const contract::SoundCue* sound) noexcept;
    static bool CbPlayVoice(void* host, u64 stream_id, f32 gain) noexcept;
    static bool CbSetReverb(void* host, u8 mode, u32 preset) noexcept;
    static bool CbSetVolume(void* host, f32 master, f32 music, f32 sfx, bool mono) noexcept;
    static bool CbSubmitPCM(void* host, const i16* stereo, usize frame_count, u32 sample_rate) noexcept;

    static bool CbStatFile(void* host, cstr path, contract::FileStat* out) noexcept;
    static bool CbReadFile(void* host, cstr path, u8* out, usize capacity, usize* out_size) noexcept;
    static bool CbPrefetchFile(void* host, cstr path) noexcept;
    static bool CbGetContent(void* host, u64* out_schema, const void** out_data) noexcept;

    static bool CbShowScreen(void* host, cstr screen_id) noexcept;
    static bool CbHideScreen(void* host, cstr screen_id) noexcept;
    static bool CbSetUIValue(void* host, cstr key, const contract::UIValue* value) noexcept;
    static bool CbNotify(void* host, u8 severity, cstr title, cstr body, f32 ttl_sec) noexcept;
    static bool CbRumble(void* host, const contract::RumblePulse* pulse) noexcept;

    void OnPodBoundaryEvent(const PodBoundaryEvent& ev);

    [[nodiscard]] bool OpenShadowModule(StrView resolved_source, cstr entry_symbol, u64 generation,
                                        ResolvedModule& out);
    [[nodiscard]] static bool OpenShadowLibrary(StrView shadow_path, StrView resolved_source, cstr entry_symbol,
                                                ResolvedModule& out);
    enum class Activation : u8 { Load, Reload, Rollback };
    [[nodiscard]] bool ActivateLoadedModule(ResolvedModule&& mod, Activation activation,
                                            const std::vector<SchemaBuffer>* buffers, const HandoverState* handover);

    std::vector<SchemaBuffer> QuiesceAndSnapshot(bool is_reload, HandoverState* out_handover = nullptr);
    void RestoreAndMigrate(const std::vector<SchemaBuffer>& buffers);
    void CleanupShadowFile() noexcept;

    SimWorld& m_world;
    core::RNGHub* m_rng = nullptr;
    EngineApi m_api{};
    contract::HostServiceTable m_services{};
    contract::RenderServiceTable m_render_services{};
    contract::AudioServiceTable m_audio_services{};
    contract::VFSServiceTable m_vfs_services{};
    contract::UIServiceTable m_ui_services{};
    std::unique_ptr<void, decltype(&core::HeapFree)> m_instance{nullptr, &core::HeapFree};
    usize m_instance_size{};
    usize m_instance_alignment{};
    bool m_module_active{};

    core::DynLib m_dynlib;
    Str m_shadow_dir;
    u64 m_shadow_sequence{};
    Str m_shadow_path;
    Str m_source_path;
    Str m_active_entry_symbol;
    i64 m_source_mtime{};
    bool m_has_source_mtime = false;
    u64 m_reload_generation = 0;
    const contract::GameModuleContract* m_game_module_api = nullptr;
    const GameApi* m_game_api = nullptr;
    bool m_is_static = false;

    u64 m_next_pod_sub_handle = 1;
    std::vector<PodEventSub> m_pod_event_subs;
    ConnectionGroup m_host_internal_connections;

    std::vector<StrID> m_registered_systems;
    ConnectionGroup m_game_connections;
    std::vector<RegisteredComponent> m_registered_components;
};

// --- Flat C ABI convenience helpers for GameModuleApi modules (zero EnTT/STL across DLL boundary) ---
inline constexpr usize kServiceLogBufferBytes = 512;
inline void ServiceLog(const contract::HostServiceTable* services, core::LogChannel channel, core::LogLevel level,
                       StrView message, cstr file = nullptr, u32 line = 0) noexcept {
    if (services == nullptr || services->log_write == nullptr) return;
    const u8 ch = static_cast<u8>(channel);
    const u8 lvl = static_cast<u8>(level);
    if (services->log_should_emit != nullptr && !services->log_should_emit(ch, lvl)) return;
    core::SmallStr<kServiceLogBufferBytes> buf{};
    if (buf.Assign(message)) {
        services->log_write(ch, lvl, file, line, buf.CStr());
        return;
    }
    try {
        const Str heap_msg(message);
        services->log_write(ch, lvl, file, line, heap_msg.c_str());
    } catch (...) {
        services->log_write(ch, lvl, file, line, "log allocation failed");
    }
}

template <class PodT>
    requires std::is_trivially_copyable_v<PodT>
[[nodiscard]] inline bool ServiceEmitPod(const contract::HostServiceTable* services, u64 event_type_id,
                                         const PodT& payload) noexcept {
    if (services == nullptr || services->emit_event == nullptr) return false;
    return services->emit_event(services->host, event_type_id, &payload, sizeof(PodT));
}

template <class PodT>
    requires std::is_trivially_copyable_v<PodT>
[[nodiscard]] inline bool ServiceTriggerPod(const contract::HostServiceTable* services, u64 event_type_id,
                                            const PodT& payload) noexcept {
    if (services == nullptr || services->trigger_event == nullptr) return false;
    return services->trigger_event(services->host, event_type_id, &payload, sizeof(PodT));
}

// --- Legacy EngineApi helpers (retained unchanged for existing EngineApi/GameApi modules) ---

// EnTT meta operations pass world.meta_ctx() explicitly; retained as a no-op for legacy GameApi modules.
inline void BindGameMetaContext(const EngineApi*) noexcept {}

template <class GameT>
[[nodiscard]] inline bool RegisterGameComponent(const EngineApi* api, StrID type_id, cstr name, SchemaDesc schema) {
    static_assert(std::is_trivially_copyable_v<GameT>,
                  "Game-owned hot-reloadable components must be trivially copyable PODs");
    if (api == nullptr || api->register_component == nullptr || api->meta_ctx == nullptr) return false;

    schema.type_id = type_id;
    if (schema.name.empty() && name != nullptr) schema.name = name;
    schema.size = sizeof(GameT);
    schema.align = alignof(GameT);
    for (FieldDesc& f : schema.fields) {
        if (f.id.empty()) f.id = StrID{f.name};
    }
    schema.layout_hash = ComputeSchemaHash(schema);

    auto& ctx = *static_cast<entt::meta_ctx*>(api->meta_ctx);
    (void)entt::meta_factory<GameT>{ctx}.type(type_id.hash, name);

    auto snapshot_thunk = +[](void* reg_ptr, void* out_ctx, EngineGameSnapshotEmitFn emit) {
        auto& reg = *static_cast<entt::registry*>(reg_ptr);
        auto view = reg.view<const GameT>();
        for (const entt::entity e : view) {
            const GameT& comp = view.template get<const GameT>(e);
            emit(out_ctx, static_cast<u64>(entt::to_integral(e)), &comp, sizeof(GameT));
        }
    };

    auto restore_thunk = +[](void* reg_ptr, u64 entity_bits, const void* data, usize size) {
        if (size != sizeof(GameT) || data == nullptr) return;
        auto& reg = *static_cast<entt::registry*>(reg_ptr);
        const auto e = static_cast<entt::entity>(entity_bits);
        if (!reg.valid(e)) return;
        GameT comp{};
        std::memcpy(&comp, data, sizeof(GameT));
        reg.emplace_or_replace<GameT>(e, comp);
    };

    const entt::id_type storage_id = entt::type_hash<GameT>::value();
    return api->register_component(api->host, type_id.hash, static_cast<u64>(storage_id), &schema, snapshot_thunk,
                                   restore_thunk);
}

[[nodiscard]] inline bool RegisterGameSystem(const EngineApi* api, SimPhase phase, StrID system_id,
                                             EngineGameSystemFn fn, void* user_data = nullptr,
                                             i32 priority = 0) noexcept {
    if (api == nullptr || api->register_system == nullptr || fn == nullptr) return false;
    return api->register_system(api->host, static_cast<u8>(phase), system_id.hash, fn, user_data, priority);
}

inline void TrackGameConnection(const EngineApi* api, entt::scoped_connection conn) noexcept {
    if (api != nullptr && api->track_connection != nullptr) {
        api->track_connection(api->host, &conn);
    }
}

} // namespace sim
