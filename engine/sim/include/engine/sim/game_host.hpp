#pragma once

// Zero-UB dynamic hot-reload and static game-module host for libengine_sim.

#include <engine/core/arena.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/dynlib.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/game_api_abi.h>
#include <engine/sim/world.hpp>

#include <cstring>
#include <entt/locator/locator.hpp>
#include <entt/meta/factory.hpp>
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

    // Dynamic mode (ENGINE_STATIC_GAME=OFF): shadow-copies `so_path` and loads with RTLD_NOW | RTLD_LOCAL.
    [[nodiscard]] bool load_dynamic(StrView so_path, cstr entry_symbol = "engine_game_get_api");

    // Executes the full Pre-Unload Quiesce Protocol, dlclose() + dl_iterate_phdr unmap check,
    // dlopen() of new shadow copy, on_load(is_reload=true), and bulk or field-by-field schema migration.
    [[nodiscard]] bool reload_dynamic(StrView new_so_path, cstr entry_symbol = "engine_game_get_api");

    // Static mode (ENGINE_STATIC_GAME=ON): binds a statically linked entry point with zero source changes in game code.
    [[nodiscard]] bool load_static(EngineGameGetApiFn get_api_fn);

    void unload();
    void tick(f64 dt);

    [[nodiscard]] bool is_loaded() const noexcept { return game_api_ != nullptr; }
    [[nodiscard]] bool is_static() const noexcept { return is_static_; }
    [[nodiscard]] u64 reload_generation() const noexcept { return reload_generation_; }
    [[nodiscard]] const Str& shadow_path() const noexcept { return shadow_path_; }
    [[nodiscard]] const Str& shadow_dir() const noexcept { return shadow_dir_; }
    [[nodiscard]] const EngineApi& engine_api() const noexcept { return api_; }
    [[nodiscard]] const GameApi* game_api() const noexcept { return game_api_; }

    // Linux dl_iterate_phdr verification that a shared library path is no longer mapped in this process.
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

    static bool cb_register_component(void* host_ptr, u64 type_id_raw, u64 storage_id_raw, const void* schema_ptr,
                                      EngineGameSnapshotFn snapshot_fn, EngineGameRestoreFn restore_fn);
    static bool cb_register_system(void* host, u8 phase, u64 system_id, EngineGameSystemFn fn, void* user_data,
                                   i32 priority);
    static void cb_track_connection(void* host, void* scoped_conn_ptr);

    std::vector<SchemaBuffer> quiesce_and_snapshot(bool is_reload);
    bool restore_and_migrate(const std::vector<SchemaBuffer>& buffers);
    void cleanup_shadow_file() noexcept;

    SimWorld& world_;
    EngineApi api_{};

    core::DynLib dynlib_;
    Str shadow_dir_;
    Str shadow_path_;
    u64 reload_generation_ = 0;
    const GameApi* game_api_ = nullptr;
    bool is_static_ = false;

    std::vector<StrId> registered_systems_;
    ConnectionGroup game_connections_;
    std::vector<RegisteredComponent> registered_components_;
};

// --- Typed C++23 helpers for game modules ---

void bind_meta_ctx_locator(entt::meta_ctx* ctx) noexcept;

inline void bind_game_meta_context(const EngineApi* api) noexcept {
    if (api != nullptr && api->meta_ctx != nullptr) {
        bind_meta_ctx_locator(static_cast<entt::meta_ctx*>(api->meta_ctx));
    }
}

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
