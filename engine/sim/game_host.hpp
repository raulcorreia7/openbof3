#pragma once

// Zero-UB dynamic hot-reload and static game-module host for libengine_sim.
// Uses the flat C ABI contract::HostServiceTable <-> contract::GameModuleContract
// (zero C++ STL across DLL boundary, versioned serialized state handover, flat POD
// event bridge, 5-tier arena/TLSF, and structured logging).

#include <engine/core/fn_view.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/strings.hpp>
#include <engine/platform/dynlib.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/runtime.hpp>

#include <contract/game_module.hpp>
#include <memory>
#include <type_traits>
#include <vector>

namespace core {
class AssetSystem;
class JobSystem;
class RNGHub;
class StringInterner;
} // namespace core

namespace io {
class Vfs;
}

namespace sim {

// Native hosts retain the profile directory and define the slot count and exact image size.
class ProfileSaves {
public:
    virtual ~ProfileSaves() = default;
    [[nodiscard]] virtual bool Read(u32 slot, core::MutByteSpan image, bool& present) = 0;
    [[nodiscard]] virtual bool Write(u32 slot, ByteSpan image) = 0;
};

class GameHost {
public:
    explicit GameHost(SimRuntime& runtime, core::JobSystem* jobs = nullptr, core::AssetSystem* assets = nullptr,
                      core::StringInterner* interner = nullptr, core::RNGHub* rng = nullptr);
    ~GameHost();

    GameHost(const GameHost&) = delete;
    GameHost& operator=(const GameHost&) = delete;

    // Dynamic module loading: resolves cross-platform game.dll/.so/.dylib naming,
    // optionally shadow-copies into a private 0700 temp directory (required for same-path hot-reload rollback),
    // and loads with RTLD_NOW | RTLD_LOCAL.
    [[nodiscard]] bool LoadDynamic(StrView path_or_stem, cstr entry_symbol = nullptr, bool shadow_copy = true);

    // Executes the Pre-Unload Quiesce Protocol, versioned state handover capture,
    // dlclose() + dl_iterate_phdr unmap check, shadow-copy load, ABI validation, on_load(is_reload=true),
    // and state restore. Rolls back to the previous module's preserved shadow on failure,
    // including when the source path was overwritten in place.
    [[nodiscard]] bool ReloadDynamic(StrView new_path_or_stem, cstr entry_symbol = nullptr);

    [[nodiscard]] bool RestartDynamic();

    [[nodiscard]] bool SourceChanged() const;
    // Polls the loaded source shared library mtime and triggers ReloadDynamic() if modified on disk.
    [[nodiscard]] bool PollHotReload();

    // In-process entry-point binding helper used by unit tests; production engine/game builds are always dynamic.
    [[nodiscard]] bool LoadStatic(contract::GameModuleEntryFn get_module_fn);

    // Lifecycle changes require an idle world. The host must outlive dispatch.
    void Unload();
    void Tick(f64 dt);
    // Invokes interpolated render extraction (alpha in [0, 1]) for decoupled presentation.
    void RenderExtract(f64 alpha, bool precise_geometry = false);
    void SetPreviewReframing(bool enabled) noexcept;

    // Captures/restores flat binary module state across Play-In-Editor rollback snapshots.
    [[nodiscard]] bool SaveModuleState(u32& out_schema_version, std::vector<byte>& out_bytes) const;
    [[nodiscard]] bool RestoreModuleState(u32 schema_version, ByteSpan bytes);

    // Optional v1.1 module callbacks (guarded by struct_size >= offsetof + sizeof).
    [[nodiscard]] bool ReloadMods(Span<const StrView> mod_paths) const;
    // The reply is valid only during the callback, which runs once on success.
    [[nodiscard]] bool VisitDomainJson(StrView domain_name, core::FnView<void(StrView)> visit) const;
    [[nodiscard]] bool QueryDomainJson(StrView domain_name, Str& out_json) const;
    static constexpr usize kMaxDevCommandReplyBytes = 65536u;
    [[nodiscard]] bool ExecDevCommand(StrView command_line, Str& out_reply) const;

    // Engine-side typed helpers for sending/receiving flat C POD boundary events with GameModuleContract modules.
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

    [[nodiscard]] bool IsLoaded() const noexcept { return m_game_module_api != nullptr; }
    [[nodiscard]] bool IsModuleContract() const noexcept { return m_game_module_api != nullptr; }
    [[nodiscard]] bool IsStatic() const noexcept { return m_is_static; }
    [[nodiscard]] u64 ReloadGeneration() const noexcept { return m_reload_generation; }
    [[nodiscard]] StrView ActiveGameId() const noexcept;
    [[nodiscard]] const Str& SourcePath() const noexcept { return m_source_path; }
    [[nodiscard]] const Str& ShadowPath() const noexcept { return m_shadow_path; }
    [[nodiscard]] const Str& ShadowDir() const noexcept { return m_shadow_dir; }
    [[nodiscard]] const contract::HostServiceTable& Services() const noexcept { return m_services; }
    [[nodiscard]] const contract::GameModuleContract* ModuleApi() const noexcept { return m_game_module_api; }
    [[nodiscard]] f64 NativeTickHz() const noexcept;
    [[nodiscard]] SimRuntime& Runtime() noexcept { return m_runtime; }
    [[nodiscard]] const SimRuntime& Runtime() const noexcept { return m_runtime; }
    [[nodiscard]] core::RNGHub* RngHub() const noexcept { return m_rng; }
    void SetLogicalFrameIndex(u64 frame_index) noexcept {
        m_has_frame_override = true;
        m_logical_frame_base = frame_index;
        m_arena_frame_base = m_runtime.Memory().FrameBuffers().FrameIndex();
    }
    void SetActiveLocale(StrView bcp47);
    // At a module load/reload boundary, reserve mods/ for declared prefixed mounts and the host's order file.
    void SetPackVfs(io::Vfs files);
    [[nodiscard]] bool SetProfileSaves(std::shared_ptr<ProfileSaves> saves) noexcept;
    [[nodiscard]] StrView ActiveLocale() const noexcept { return m_active_locale_cache; }

    // Linux dl_iterate_phdr / Win32 GetModuleHandleW verification that a shared library is no longer mapped.
    [[nodiscard]] static bool IsLibraryMapped(StrView path_substring) noexcept;

private:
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
        platform::os::DynLib lib;
        Str shadow;
        Str resolved_source;
        Str entry_symbol;
        const contract::GameModuleContract* module_api = nullptr;
    };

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
    static bool CbSetWorldCamera(void* host, const contract::WorldCamera* camera) noexcept;
    static contract::MaterialHandle CbCreateMaterial(void* host, const contract::MaterialDesc* desc) noexcept;
    static void CbDestroyMaterial(void* host, contract::MaterialHandle handle) noexcept;
    static bool CbSetEnvironment(void* host, const contract::SceneEnvironment* env) noexcept;
    static bool CbDrawMeshes(void* host, const contract::MeshDraw* meshes, usize count) noexcept;
    static bool CbDrawSprites(void* host, const contract::SpriteDraw* sprites, usize count) noexcept;
    static u64 CbCreateMesh(void* host, const contract::MeshDraw* mesh) noexcept;
    static void CbDestroyMesh(void* host, u64 mesh_handle) noexcept;
    static bool CbDrawRetainedMeshes(void* host, const contract::RetainedMeshDraw* draws, usize count) noexcept;
    static bool CbCaptureBackdrop(void* host, u64 target_texture_id) noexcept;
    static bool CbSubmitDrawMeta(void* host, const contract::DrawMeta* items, usize count) noexcept;

    static bool CbLoadBank(void* host, u64 bank_id, const u8* data, usize size) noexcept;
    static bool CbPlayMusic(void* host, u64 track_id, f32 gain, bool loop) noexcept;
    static bool CbStopMusic(void* host, u32 fade_ms) noexcept;
    static bool CbPlaySound(void* host, const contract::SoundCue* sound) noexcept;
    static bool CbPlayVoice(void* host, u64 stream_id, f32 gain) noexcept;
    static bool CbSetReverb(void* host, u8 mode, u32 preset) noexcept;
    static bool CbSetVolume(void* host, f32 master, f32 music, f32 sfx, bool mono) noexcept;
    static bool CbSubmitPCM(void* host, const i16* stereo, usize frame_count, u32 sample_rate) noexcept;
    static bool CbSetVoiceParams(void* host, u64 voice_id, f32 gain, f32 pitch, f32 pan,
                                 const contract::Float3* position, bool spatial) noexcept;
    static bool CbAttachSynth(void* host, cstr name, contract::AudioSynthFn fn, void* user_data) noexcept;

    [[nodiscard]] static const io::Vfs* PackFiles(void* host, cstr path) noexcept;
    static bool CbStatFile(void* host, cstr path, contract::FileStat* out) noexcept;
    static bool CbReadFile(void* host, cstr path, u8* out, usize capacity, usize* out_size) noexcept;
    static bool CbReadFileRange(void* host, cstr path, u64 offset, u8* out, usize capacity, usize* out_size) noexcept;
    static bool CbReadSave(void* host, u32 slot, u8* out, usize size, bool* present) noexcept;
    static bool CbWriteSave(void* host, u32 slot, const u8* image, usize size) noexcept;
    static bool CbPrefetchFile(void* host, cstr path) noexcept;
    static bool CbGetContent(void* host, u64* out_schema, const void** out_data) noexcept;

    static bool CbShowScreen(void* host, cstr screen_id) noexcept;
    static bool CbHideScreen(void* host, cstr screen_id) noexcept;
    static bool CbSetUIValue(void* host, cstr key, const contract::UIValue* value) noexcept;
    static bool CbNotify(void* host, u8 severity, cstr title, cstr body, f32 ttl_sec) noexcept;
    static bool CbRumble(void* host, const contract::RumblePulse* pulse) noexcept;

    static u64 CbVideoOpen(void* host, contract::StrView path) noexcept;
    static bool CbVideoReadFrame(void* host, u64 stream_handle, contract::VideoFrame* out_frame) noexcept;
    static void CbVideoClose(void* host, u64 stream_handle) noexcept;

    void InitServiceTables() noexcept;
    void SyncActiveLocaleService() noexcept;
    void OnPodBoundaryEvent(const PodBoundaryEvent& ev);

    [[nodiscard]] bool OpenShadowModule(StrView resolved_source, cstr entry_symbol, u64 generation,
                                        ResolvedModule& out);
    [[nodiscard]] static bool OpenShadowLibrary(StrView shadow_path, StrView resolved_source, cstr entry_symbol,
                                                ResolvedModule& out, bool is_shadow = true);
    enum class Activation : u8 { Load, Reload, Rollback };
    [[nodiscard]] bool ReplaceDynamic(StrView new_path_or_stem, cstr entry_symbol, Activation activation);
    [[nodiscard]] bool ActivateLoadedModule(ResolvedModule&& mod, Activation activation, const HandoverState* handover,
                                            ResolvedModule* previous = nullptr);

    void ClearModuleBindings() noexcept;
    [[nodiscard]] bool SuspendModule(HandoverState* handover);
    void CleanupShadowFile() noexcept;

    SimRuntime& m_runtime;
    core::RNGHub* m_rng = nullptr;
    bool m_has_frame_override = false;
    u64 m_logical_frame_base = 0u;
    u64 m_arena_frame_base = 0u;
    contract::HostServiceTable m_services{};
    std::shared_ptr<const io::Vfs> m_pack_files;
    std::shared_ptr<ProfileSaves> m_profile_saves;
    contract::RenderServiceTable m_render_services{};
    contract::AudioServiceTable m_audio_services{};
    contract::VFSServiceTable m_vfs_services{};
    contract::UIServiceTable m_ui_services{};
    contract::VideoServiceTable m_video_services{};
    std::unique_ptr<void, decltype(&core::HeapFree)> m_instance{nullptr, &core::HeapFree};
    usize m_instance_size{};
    usize m_instance_alignment{};
    bool m_module_active{};

    platform::os::DynLib m_dynlib;
    Str m_shadow_dir;
    u64 m_shadow_sequence{};
    Str m_shadow_path;
    Str m_source_path;
    Str m_active_entry_symbol;
    i64 m_source_mtime{};
    bool m_has_source_mtime = false;
    u64 m_reload_generation = 0;
    const contract::GameModuleContract* m_game_module_api = nullptr;
    bool m_is_static = false;

    u64 m_next_pod_sub_handle = 1;
    std::vector<PodEventSub> m_pod_event_subs;
    ConnectionGroup m_host_internal_connections;

    std::vector<StrID> m_registered_systems;
    Str m_active_locale_cache{};
    usize m_extract_text_draw_count = 0u;
};

// --- Flat C ABI convenience helpers for GameModuleContract modules (zero C++ STL across DLL boundary) ---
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

} // namespace sim
