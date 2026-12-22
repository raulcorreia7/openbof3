#pragma once

// Zero-UB dynamic hot-reload and static game-module host for libengine_sim.
// Supports:
//   1. Strictly flat C ABI EngineServices <-> GameModuleApi (zero EnTT/STL across DLL boundary,
//      versioned serialized state handover, flat POD event bridge, 5-tier arena/TLSF, structured logging).
//   2. Backward-compatible EngineApi <-> GameApi for existing modules.

#include <engine/core/arena.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/dynlib.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/log.hpp>
#include <engine/core/memory_context.hpp>
#include <engine/core/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/game_api_abi.h>
#include <engine/sim/world.hpp>

#include <cstring>
#include <entt/meta/factory.hpp>
#include <memory>
#include <type_traits>
#include <vector>

namespace engine::sim {

class GameHost {
public:
    explicit GameHost(SimWorld& world, core::JobSystem* jobs = nullptr, core::AssetStore* assets = nullptr,
                      core::StringInterner* interner = nullptr, core::RngHub* rng = nullptr);
    ~GameHost();

    GameHost(const GameHost&) = delete;
    GameHost& operator=(const GameHost&) = delete;

    // Dynamic mode (ENGINE_STATIC_GAME=OFF): resolves cross-platform game.dll/.so/.dylib naming,
    // shadow-copies into a private 0700 temp directory, and loads with RTLD_NOW | RTLD_LOCAL.
    // When `entry_symbol` is null, auto-negotiates GameModuleApi first, then legacy GameApi.
    [[nodiscard]] bool load_dynamic(StrView path_or_stem, cstr entry_symbol = nullptr);

    // Executes the full Pre-Unload Quiesce Protocol, versioned state handover capture,
    // dlclose() + dl_iterate_phdr unmap check, shadow-copy load, ABI validation, on_load(is_reload=true),
    // component schema migration / state restore. Rolls back to the previous module's preserved shadow on
    // failure, including when the source path was overwritten in place.
    [[nodiscard]] bool reload_dynamic(StrView new_path_or_stem, cstr entry_symbol = nullptr);

    // Polls the loaded source shared library mtime and triggers reload_dynamic() if modified on disk.
    [[nodiscard]] bool poll_hot_reload();

    // Static mode (ENGINE_STATIC_GAME=ON): binds a statically linked entry point with zero source changes in game code.
    [[nodiscard]] bool load_static(EngineGameModuleGetApiFn get_module_fn);
    [[nodiscard]] bool load_static(EngineGameGetApiFn get_api_fn);

    // Lifecycle changes require an idle world. The host must outlive dispatch.
    void unload();
    void tick(f64 dt);
    // Invokes interpolated render extraction (alpha in [0, 1]) for decoupled presentation.
    void render_extract(f64 alpha);

    // Engine-side typed helpers for sending/receiving flat C POD boundary events with GameModuleApi modules.
    template <class PodT>
        requires std::is_trivially_copyable_v<PodT>
    bool emit_pod_event(u64 event_type_id, const PodT& value) {
        return cb_emit_event(this, event_type_id, &value, sizeof(PodT));
    }

    template <class PodT>
        requires std::is_trivially_copyable_v<PodT>
    bool trigger_pod_event(u64 event_type_id, const PodT& value) {
        return cb_trigger_event(this, event_type_id, &value, sizeof(PodT));
    }

    [[nodiscard]] bool is_loaded() const noexcept { return game_module_api_ != nullptr || game_api_ != nullptr; }
    [[nodiscard]] bool is_module_contract() const noexcept { return game_module_api_ != nullptr; }
    [[nodiscard]] bool is_static() const noexcept { return is_static_; }
    [[nodiscard]] u64 reload_generation() const noexcept { return reload_generation_; }
    [[nodiscard]] StrView active_game_id() const noexcept;
    [[nodiscard]] const Str& source_path() const noexcept { return source_path_; }
    [[nodiscard]] const Str& shadow_path() const noexcept { return shadow_path_; }
    [[nodiscard]] const Str& shadow_dir() const noexcept { return shadow_dir_; }
    [[nodiscard]] const EngineServices& engine_services() const noexcept { return services_; }
    [[nodiscard]] const GameModuleApi* game_module_api() const noexcept { return game_module_api_; }
    [[nodiscard]] const EngineApi& engine_api() const noexcept { return api_; }
    [[nodiscard]] const GameApi* game_api() const noexcept { return game_api_; }

    // Linux dl_iterate_phdr / Win32 GetModuleHandleW verification that a shared library is no longer mapped.
    [[nodiscard]] static bool is_library_mapped(StrView path_substring) noexcept;

private:
    struct RegisteredComponent {
        StrId type_id{};
        entt::id_type storage_id = 0;
        SchemaDesc schema;
        EngineGameSnapshotFn snapshot_fn = nullptr;
        EngineGameRestoreFn restore_fn = nullptr;
    };

    struct SchemaBuffer {
        StrId type_id{};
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
        EngineEventSubHandle handle = 0;
        u64 type_id = 0;
        EnginePodEventFn fn = nullptr;
        void* user_data = nullptr;
    };

    struct ResolvedModule {
        core::DynLib lib;
        Str shadow;
        Str resolved_source;
        Str entry_symbol;
        const GameModuleApi* module_api = nullptr;
        const GameApi* legacy_api = nullptr;
    };

    static bool cb_register_component(void* host_ptr, u64 type_id_raw, u64 storage_id_raw, const void* schema_ptr,
                                      EngineGameSnapshotFn snapshot_fn, EngineGameRestoreFn restore_fn);
    static bool cb_register_system(void* host, u8 phase, u64 system_id, EngineGameSystemFn fn, void* user_data,
                                   i32 priority);
    static void cb_track_connection(void* host, void* scoped_conn_ptr);

    static void* cb_frame_alloc(void* host_ptr, usize size, usize align);
    static void* cb_scene_alloc(void* host_ptr, usize size, usize align);
    static void cb_scene_reset(void* host_ptr, cstr scene_name, bool decommit_excess);
    static void* cb_tlsf_alloc(void* host_ptr, usize size, usize align);
    static void cb_tlsf_free(void* host_ptr, void* ptr);
    static bool cb_memory_telemetry(void* host_ptr, EngineMemoryTelemetry* out_telemetry);
    static void cb_log_write(u8 channel, u8 level, cstr file, u32 line, cstr message);
    static bool cb_log_should_emit(u8 channel, u8 level);
    static bool cb_emit_event(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size);
    static bool cb_trigger_event(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size);
    static EngineEventSubHandle cb_subscribe_event(void* host_ptr, u64 event_type_id, EnginePodEventFn fn,
                                                   void* user_data);
    static void cb_unsubscribe_event(void* host_ptr, EngineEventSubHandle handle);
    static u64 cb_frame_index(void* host_ptr);
    static u64 cb_rng_next_u64(void* host_ptr, u64 stream_id);
    static void* cb_instance_storage(void* host, usize size, usize alignment) noexcept;
    static bool cb_read_input(void* host, EngineGameInput* out) noexcept;
    static bool cb_draw_2d(void* host, const EngineDrawList* frame) noexcept;
    static bool cb_register_module_system(void* host_ptr, u8 phase_raw, cstr system_id, EngineSimSystemFn fn,
                                          void* user_data, i32 priority);
    static bool cb_submit_hud(void* host, const EngineFrameHud* hud) noexcept;

    void on_pod_boundary_event(const PodBoundaryEvent& ev);

    [[nodiscard]] bool open_shadow_module(StrView resolved_source, cstr entry_symbol, u64 generation,
                                          ResolvedModule& out);
    [[nodiscard]] static bool open_shadow_library(StrView shadow_path, StrView resolved_source, cstr entry_symbol,
                                                  ResolvedModule& out);
    enum class Activation : u8 { Load, Reload, Rollback };
    [[nodiscard]] bool activate_loaded_module(ResolvedModule&& mod, Activation activation,
                                              const std::vector<SchemaBuffer>* buffers, const HandoverState* handover);

    std::vector<SchemaBuffer> quiesce_and_snapshot(bool is_reload, HandoverState* out_handover = nullptr);
    void restore_and_migrate(const std::vector<SchemaBuffer>& buffers);
    void cleanup_shadow_file() noexcept;

    SimWorld& world_;
    core::RngHub* rng_ = nullptr;
    EngineApi api_{};
    EngineServices services_{};
    std::unique_ptr<void, decltype(&core::engine_free)> instance_{nullptr, &core::engine_free};
    usize instance_size_{};
    usize instance_alignment_{};
    bool module_active_{};

    core::DynLib dynlib_;
    Str shadow_dir_;
    u64 shadow_sequence_{};
    Str shadow_path_;
    Str source_path_;
    Str active_entry_symbol_;
    i64 source_mtime_{};
    bool has_source_mtime_ = false;
    u64 reload_generation_ = 0;
    const GameModuleApi* game_module_api_ = nullptr;
    const GameApi* game_api_ = nullptr;
    bool is_static_ = false;

    u64 next_pod_sub_handle_ = 1;
    std::vector<PodEventSub> pod_event_subs_;
    ConnectionGroup host_internal_connections_;

    std::vector<StrId> registered_systems_;
    ConnectionGroup game_connections_;
    std::vector<RegisteredComponent> registered_components_;
};

// --- Flat C ABI convenience helpers for GameModuleApi modules (zero EnTT/STL across DLL boundary) ---

inline void service_log(const EngineServices* services, core::LogChannel channel, core::LogLevel level, StrView message,
                        cstr file = nullptr, u32 line = 0) noexcept {
    if (services == nullptr || services->log_write == nullptr) return;
    const u8 ch = static_cast<u8>(channel);
    const u8 lvl = static_cast<u8>(level);
    if (services->log_should_emit != nullptr && !services->log_should_emit(ch, lvl)) return;
    core::SmallStr<512> buf{};
    if (buf.assign(message)) {
        services->log_write(ch, lvl, file, line, buf.c_str());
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
[[nodiscard]] inline bool service_emit_pod(const EngineServices* services, u64 event_type_id,
                                           const PodT& payload) noexcept {
    if (services == nullptr || services->emit_event == nullptr) return false;
    return services->emit_event(services->host, event_type_id, &payload, sizeof(PodT));
}

template <class PodT>
    requires std::is_trivially_copyable_v<PodT>
[[nodiscard]] inline bool service_trigger_pod(const EngineServices* services, u64 event_type_id,
                                              const PodT& payload) noexcept {
    if (services == nullptr || services->trigger_event == nullptr) return false;
    return services->trigger_event(services->host, event_type_id, &payload, sizeof(PodT));
}

// --- Legacy EngineApi helpers (retained unchanged for existing EngineApi/GameApi modules) ---

// EnTT meta operations pass world.meta_ctx() explicitly; retained as a no-op for legacy GameApi modules.
inline void bind_game_meta_context(const EngineApi*) noexcept {}

template <class GameT>
[[nodiscard]] inline bool register_game_component(const EngineApi* api, StrId type_id, cstr name, SchemaDesc schema) {
    static_assert(std::is_trivially_copyable_v<GameT>,
                  "Game-owned hot-reloadable components must be trivially copyable PODs");
    if (api == nullptr || api->register_component == nullptr || api->meta_ctx == nullptr) return false;

    schema.type_id = type_id;
    if (schema.name.empty() && name != nullptr) schema.name = name;
    schema.size = sizeof(GameT);
    schema.align = alignof(GameT);
    for (FieldDesc& f : schema.fields) {
        if (f.id.empty()) f.id = StrId{f.name};
    }
    schema.layout_hash = compute_schema_hash(schema);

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

[[nodiscard]] inline bool register_game_system(const EngineApi* api, SimPhase phase, StrId system_id,
                                               EngineGameSystemFn fn, void* user_data = nullptr,
                                               i32 priority = 0) noexcept {
    if (api == nullptr || api->register_system == nullptr || fn == nullptr) return false;
    return api->register_system(api->host, static_cast<u8>(phase), system_id.hash, fn, user_data, priority);
}

inline void track_game_connection(const EngineApi* api, entt::scoped_connection conn) noexcept {
    if (api != nullptr && api->track_connection != nullptr) {
        api->track_connection(api->host, &conn);
    }
}

} // namespace engine::sim
