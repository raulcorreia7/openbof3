#include <engine/sim/game_host.hpp>

#include <dlfcn.h>
#include <link.h>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <string>

namespace engine::sim {

namespace {

std::atomic<u64> g_shadow_counter{0};

[[nodiscard]] Str make_shadow_copy(StrView original_so_path, u64 generation) {
    std::error_code ec;
    const std::filesystem::path src{Str(original_so_path)};
    if (!std::filesystem::exists(src, ec)) {
        return {};
    }

    const u64 unique_seq = g_shadow_counter.fetch_add(1, std::memory_order_relaxed) + 1u;
    const std::filesystem::path tmp_dir = std::filesystem::temp_directory_path(ec);
    if (ec) return {};

    const Str stem = src.stem().string();
    const Str ext = src.extension().string();
    const Str filename = stem + "_shadow_g" + std::to_string(generation) + "_" + std::to_string(unique_seq) + ext;
    const std::filesystem::path dst = tmp_dir / filename;

    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) return {};
    return dst.string();
}

} // namespace

void bind_meta_ctx_locator(entt::meta_ctx* ctx) noexcept {
    if (ctx != nullptr) {
        entt::locator<entt::meta_ctx>::reset(ctx, +[](entt::meta_ctx*) noexcept {});
    } else {
        entt::locator<entt::meta_ctx>::reset();
    }
}

GameHost::GameHost(SimWorld& world, core::JobSystem* jobs, core::AssetStore* assets, core::IStringInterner* interner,
                   core::RngHub* rng)
    : world_(world) {
    api_.abi_version = ENGINE_GAME_API_VERSION;
    api_.struct_size = static_cast<u32>(sizeof(EngineApiV1));
    api_.host = this;
    api_.world = &world_;
    api_.registry = &world_.registry();
    api_.meta_ctx = &world_.meta_ctx();
    api_.jobs = jobs;
    api_.assets = assets;
    api_.interner = interner != nullptr ? interner : &core::global_interner();
    api_.rng = rng;
    api_.alloc_fn = &core::engine_alloc;
    api_.free_fn = &core::engine_free;
    api_.register_component = &GameHost::cb_register_component;
    api_.register_system = &GameHost::cb_register_system;
    api_.track_connection = &GameHost::cb_track_connection;
}

GameHost::~GameHost() {
    unload();
}

bool GameHost::cb_register_component(void* host_ptr, u64 type_id_raw, u64 storage_id_raw, const void* schema_ptr,
                                     EngineGameSnapshotFn snapshot_fn, EngineGameRestoreFn restore_fn) {
    if (host_ptr == nullptr || schema_ptr == nullptr || snapshot_fn == nullptr || restore_fn == nullptr) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const auto& schema = *static_cast<const SchemaDesc*>(schema_ptr);
    const StrId type_id{type_id_raw};

    self.world_.reflection().register_schema(schema);

    for (RegisteredComponent& existing : self.registered_components_) {
        if (existing.type_id == type_id) {
            existing.storage_id = static_cast<entt::id_type>(storage_id_raw);
            existing.schema = schema;
            existing.snapshot_fn = snapshot_fn;
            existing.restore_fn = restore_fn;
            return true;
        }
    }

    self.registered_components_.push_back(RegisteredComponent{
        type_id,
        static_cast<entt::id_type>(storage_id_raw),
        schema,
        snapshot_fn,
        restore_fn,
    });
    return true;
}

bool GameHost::cb_register_system(void* host_ptr, u8 phase_raw, u64 system_id_raw, EngineGameSystemFn fn,
                                  void* user_data, i32 priority) {
    if (host_ptr == nullptr || fn == nullptr || phase_raw >= static_cast<u8>(SimPhase::Count)) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const StrId sys_id{system_id_raw};
    const auto phase = static_cast<SimPhase>(phase_raw);

    self.world_.scheduler().register_system(
        phase, sys_id, [fn, user_data](entt::registry& reg, f64 dt) { fn(&reg, dt, user_data); }, priority);

    self.registered_systems_.push_back(sys_id);
    return true;
}

void GameHost::cb_track_connection(void* host_ptr, void* scoped_conn_ptr) {
    if (host_ptr == nullptr || scoped_conn_ptr == nullptr) return;
    auto& self = *static_cast<GameHost*>(host_ptr);
    auto& conn = *static_cast<entt::scoped_connection*>(scoped_conn_ptr);
    self.game_connections_.add(std::move(conn));
}

bool GameHost::is_library_mapped(StrView path_substring) noexcept {
    if (path_substring.empty()) return false;
    struct Probe {
        StrView needle;
        bool found = false;
    } probe{path_substring, false};

    ::dl_iterate_phdr(
        [](struct dl_phdr_info* info, size_t, void* data) -> int {
            auto* p = static_cast<Probe*>(data);
            if (info->dlpi_name != nullptr && StrView{info->dlpi_name}.find(p->needle) != StrView::npos) {
                p->found = true;
                return 1;
            }
            return 0;
        },
        &probe);
    return probe.found;
}

void GameHost::cleanup_shadow_file() noexcept {
    if (!shadow_path_.empty()) {
        std::error_code ec;
        std::filesystem::remove(shadow_path_, ec);
        shadow_path_.clear();
    }
}

std::vector<GameHost::SchemaBuffer> GameHost::quiesce_and_snapshot(bool is_reload) {
    std::vector<SchemaBuffer> buffers;
    if (game_api_ == nullptr) return buffers;

    // 1. Notify game module of unload.
    if (game_api_->on_unload != nullptr) {
        game_api_->on_unload(&api_, is_reload);
    }

    // 2. Unregister all game-owned systems from PhaseScheduler.
    for (const StrId sys_id : registered_systems_) {
        (void)world_.scheduler().unregister_system(sys_id);
    }
    registered_systems_.clear();

    // 3. Disconnect all game-owned observers/signals.
    game_connections_.disconnect_all();

    // 4. Snapshot every game-owned entt::storage<GameT> into engine-owned SchemaBuffer
    //    and erase those storage pools from entt::registry so zero game.so vtables remain.
    buffers.reserve(registered_components_.size());
    for (const RegisteredComponent& comp : registered_components_) {
        if (is_reload && comp.snapshot_fn != nullptr) {
            SchemaBuffer sb{};
            sb.type_id = comp.type_id;
            sb.old_schema = comp.schema;

            auto emit = +[](void* ctx, u64 entity_bits, const void* data, usize size) {
                auto* out = static_cast<SchemaBuffer*>(ctx);
                out->entities.push_back(static_cast<entt::entity>(entity_bits));
                const usize old_size = out->raw_bytes.size();
                out->raw_bytes.resize(old_size + size);
                if (size > 0 && data != nullptr) {
                    std::memcpy(out->raw_bytes.data() + old_size, data, size);
                }
            };

            comp.snapshot_fn(&world_.registry(), &sb, emit);
            buffers.push_back(std::move(sb));
        }

        // Destroy & erase the game.so-instantiated storage pool from registry BEFORE dlclose!
        (void)world_.registry().reset(comp.storage_id);

        // 5. Reset entt::meta type in shared meta_ctx & ReflectionCatalog.
        world_.reflection().unregister_type(comp.type_id);
    }
    registered_components_.clear();

    bind_meta_ctx_locator(nullptr);
    game_api_ = nullptr;
    return buffers;
}

bool GameHost::restore_and_migrate(const std::vector<SchemaBuffer>& buffers) {
    for (const SchemaBuffer& sb : buffers) {
        const RegisteredComponent* target = nullptr;
        for (const RegisteredComponent& comp : registered_components_) {
            if (comp.type_id == sb.type_id) {
                target = &comp;
                break;
            }
        }
        if (target == nullptr || target->restore_fn == nullptr) {
            // Component type was removed in new game.so; drop cleanly.
            continue;
        }

        const usize entity_count = sb.entities.size();
        if (entity_count == 0) continue;

        const SchemaDesc& old_schema = sb.old_schema;
        const SchemaDesc& new_schema = target->schema;

        if (old_schema.layout_hash == new_schema.layout_hash && old_schema.size == new_schema.size) {
            // Fast path: identical POD layout -> direct bulk restore.
            for (usize i = 0; i < entity_count; ++i) {
                const byte* src_ptr = sb.raw_bytes.data() + i * old_schema.size;
                target->restore_fn(&world_.registry(), static_cast<u64>(entt::to_integral(sb.entities[i])), src_ptr,
                                   new_schema.size);
            }
        } else {
            // Field-by-field migration by field name (zero-init added fields, preserve unchanged, drop removed).
            struct CopySpan {
                usize old_off;
                usize new_off;
                usize len;
            };
            std::vector<CopySpan> copies;
            for (const FieldDesc& nf : new_schema.fields) {
                for (const FieldDesc& of : old_schema.fields) {
                    if (of.name == nf.name && of.kind == nf.kind && of.size == nf.size &&
                        of.offset + of.size <= old_schema.size && nf.offset + nf.size <= new_schema.size) {
                        copies.push_back(CopySpan{of.offset, nf.offset, nf.size});
                        break;
                    }
                }
            }

            std::vector<byte> migrated(new_schema.size);
            for (usize i = 0; i < entity_count; ++i) {
                std::memset(migrated.data(), 0, new_schema.size);
                const byte* src_rec = sb.raw_bytes.data() + i * old_schema.size;
                for (const CopySpan& cp : copies) {
                    std::memcpy(migrated.data() + cp.new_off, src_rec + cp.old_off, cp.len);
                }
                target->restore_fn(&world_.registry(), static_cast<u64>(entt::to_integral(sb.entities[i])),
                                   migrated.data(), new_schema.size);
            }
        }
    }
    return true;
}

bool GameHost::load_dynamic(StrView so_path, cstr entry_symbol) {
    if (is_loaded()) unload();
    if (entry_symbol == nullptr) return false;

    const u64 next_gen = reload_generation_ + 1u;
    const Str shadow = make_shadow_copy(so_path, next_gen);
    if (shadow.empty()) return false;

    void* handle = ::dlopen(shadow.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr) {
        std::error_code ec;
        std::filesystem::remove(shadow, ec);
        return false;
    }

    auto* get_api = reinterpret_cast<EngineGameGetApiFn>(::dlsym(handle, entry_symbol));
    if (get_api == nullptr) {
        ::dlclose(handle);
        std::error_code ec;
        std::filesystem::remove(shadow, ec);
        return false;
    }

    const GameApiV1* gapi = get_api();
    if (gapi == nullptr || gapi->abi_version != ENGINE_GAME_API_VERSION || gapi->struct_size < sizeof(GameApiV1)) {
        ::dlclose(handle);
        std::error_code ec;
        std::filesystem::remove(shadow, ec);
        return false;
    }

    dl_handle_ = handle;
    shadow_path_ = shadow;
    game_api_ = gapi;
    is_static_ = false;
    reload_generation_ = next_gen;

    bind_meta_ctx_locator(&world_.meta_ctx());
    if (game_api_->on_load != nullptr && !game_api_->on_load(&api_, false)) {
        unload();
        return false;
    }
    return true;
}

bool GameHost::reload_dynamic(StrView new_so_path, cstr entry_symbol) {
    if (is_static_ || !is_loaded() || entry_symbol == nullptr) return false;

    const Str old_shadow = shadow_path_;
    const std::vector<SchemaBuffer> buffers = quiesce_and_snapshot(true);

    // 6. Close old shared object and verify complete unmapping via dl_iterate_phdr.
    if (dl_handle_ != nullptr) {
        ::dlclose(dl_handle_);
        dl_handle_ = nullptr;
    }
    cleanup_shadow_file();

    if (is_library_mapped(old_shadow)) {
        return false;
    }

    // Load new shadow copy.
    const u64 next_gen = reload_generation_ + 1u;
    const Str shadow = make_shadow_copy(new_so_path, next_gen);
    if (shadow.empty()) return false;

    void* handle = ::dlopen(shadow.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr) {
        std::error_code ec;
        std::filesystem::remove(shadow, ec);
        return false;
    }

    auto* get_api = reinterpret_cast<EngineGameGetApiFn>(::dlsym(handle, entry_symbol));
    if (get_api == nullptr) {
        ::dlclose(handle);
        std::error_code ec;
        std::filesystem::remove(shadow, ec);
        return false;
    }

    const GameApiV1* gapi = get_api();
    if (gapi == nullptr || gapi->abi_version != ENGINE_GAME_API_VERSION || gapi->struct_size < sizeof(GameApiV1)) {
        ::dlclose(handle);
        std::error_code ec;
        std::filesystem::remove(shadow, ec);
        return false;
    }

    dl_handle_ = handle;
    shadow_path_ = shadow;
    game_api_ = gapi;
    reload_generation_ = next_gen;

    bind_meta_ctx_locator(&world_.meta_ctx());
    if (game_api_->on_load != nullptr && !game_api_->on_load(&api_, true)) {
        unload();
        return false;
    }

    return restore_and_migrate(buffers);
}

bool GameHost::load_static(EngineGameGetApiFn get_api_fn) {
    if (is_loaded()) unload();
    if (get_api_fn == nullptr) return false;

    const GameApiV1* gapi = get_api_fn();
    if (gapi == nullptr || gapi->abi_version != ENGINE_GAME_API_VERSION || gapi->struct_size < sizeof(GameApiV1)) {
        return false;
    }

    dl_handle_ = nullptr;
    shadow_path_.clear();
    game_api_ = gapi;
    is_static_ = true;
    ++reload_generation_;

    bind_meta_ctx_locator(&world_.meta_ctx());
    if (game_api_->on_load != nullptr && !game_api_->on_load(&api_, false)) {
        unload();
        return false;
    }
    return true;
}

void GameHost::unload() {
    if (!is_loaded() && dl_handle_ == nullptr) return;

    (void)quiesce_and_snapshot(false);

    if (dl_handle_ != nullptr) {
        ::dlclose(dl_handle_);
        dl_handle_ = nullptr;
    }
    cleanup_shadow_file();
    is_static_ = false;
}

void GameHost::tick(f64 dt) {
    world_.tick(dt);
    if (game_api_ != nullptr && game_api_->on_tick != nullptr) {
        game_api_->on_tick(&api_, dt);
    }
}

} // namespace engine::sim
