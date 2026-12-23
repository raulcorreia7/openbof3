# Engine ↔ Game Module Contract

The host owns the world, devices and module lifetime. A game supplies rules and systems. Store per-world state in the registry and per-entity state in components.

## ABI boundaries

Both entry points validate `abi_version` and `struct_size`. The shared-registry interface depends on compatible C++ builds of EnTT and the bridge types. Use the flat interface for an independent implementation. BOF3 implements the flat `GameModuleApi` contract via [game_module.cpp](../../games/bof3/src/game_module.cpp) and [world.hpp](../../games/bof3/include/bof3/world.hpp).

[`GameHost`](../../engine/sim/src/module/game_host.cpp) implements two versioned C ABI contracts in [`sdk/abi/include/engine/sim/game_api_abi.h`](../../sdk/abi/include/engine/sim/game_api_abi.h) and auto-negotiates `engine_game_module_get_api` (`GameModuleApi`) first, falling back to `engine_game_get_api` (`GameApi`):

- **Shared-registry ABI (`EngineApi` <-> `GameApi`, `ENGINE_GAME_API_VERSION == 1`):** Re-exported by [`sdk/abi/include/openbof/sdk/game_api.h`](../../sdk/abi/include/openbof/sdk/game_api.h) and paired with [`engine/sim/include/engine/sim/host_bridge.hpp`](../../engine/sim/include/engine/sim/host_bridge.hpp). Retained for shared-registry contract tests; production BOF3 ([`game_module.cpp`](../../games/bof3/src/game_module.cpp) and [`world_lifecycle.cpp`](../../games/bof3/src/world/world_lifecycle.cpp)) uses the flat `GameModuleContract` contract below.
- **Flat C module ABI (`HostServiceTable` <-> `GameModuleContract`, `contract::kContractABIVersion == 1`):** Strictly flat C11 ABI in [`sdk/abi/include/engine/sim/game_api_abi.h`](../../sdk/abi/include/engine/sim/game_api_abi.h); never crosses the DSO boundary with `entt::registry`, `entt::dispatcher`, `entt::meta_ctx`, or C++ STL types. Zero-dependency C++23 wrappers live in [`sdk/abi/include/contract/game_module.hpp`](../../sdk/abi/include/contract/game_module.hpp) (`namespace contract`, used by `engine/`) and [`sdk/abi/include/openbof/contract.hpp`](../../sdk/abi/include/openbof/contract.hpp) (`namespace openbof`, used by `sdk/` and `games/`), eliminating `Engine*` prefixes from C++ code. Heap allocations route through `core::HeapAlloc`, `core::HeapFree`, and `core::PurgeHeapMemory`. Each module owns its internal ECS and hands over state via versioned binary buffers (`serialize_state` / `deserialize_state`), and `GameHost::SaveModuleState` / `RestoreModuleState` drive Play-In-Editor rollback snapshots. Verified by [`engine_contract_test.cpp`](../../engine/sim/tests/engine_contract_test.cpp) and [`module_hot_reload_test.cpp`](../../engine/sim/tests/module_hot_reload_test.cpp).

```text
+-------------------------------------------------------------------------+
| Host Process (openbof_client / openbof_headless)                      |
|  Owns: SimWorld (entt::registry + entt::meta_ctx + EventBus +           |
|        MemoryContext), AsyncVfs, AssetStore, JobSystem, RngHub,         |
|        RHI Device, AudioEngine, GameHost                                |
+------------------------------------+------------------------------------+
                                     |
       const EngineApi* (shared ECS) |  const GameApi* (engine_game_get_api)
   const EngineServices* (flat C)    |  const GameModuleApi* (engine_game_module_get_api)
                  [ pure C ABI: abi_version + struct_size ]
                                     v
+-------------------------------------------------------------------------+
| Game Module (game.so / game.dll / game.dylib)                           |
|  Exports: engine_game_module_get_api (flat C) or engine_game_get_api    |
|           (+ openbof3_game_get_api alias per sdk/game_api.h)            |
|  Rules:   zero global mutable state, zero SDL/RHI/legacy linkage,       |
|           trivially copyable POD components registered via ABI          |
+-------------------------------------------------------------------------+
```

### Shared-Registry C ABI (`ENGINE_GAME_API_VERSION == 1`)

Implemented in [`sdk/abi/include/engine/sim/game_api_abi.h`](../../sdk/abi/include/engine/sim/game_api_abi.h) and wired by [`GameHost`](../../engine/sim/src/module/game_host.cpp):

| Struct      | Field / Callback                                                                 | Contract                                                                                   |
| ----------- | -------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------ |
| `EngineApi` | `abi_version`, `struct_size`                                                     | Checked before `on_load`; rejects mismatched ABI or truncated structs.                     |
| `EngineApi` | `host`, `world`, `registry`, `meta_ctx`                                          | Engine-owned `GameHost*`, `SimWorld*`, `entt::registry*`, and shared `entt::meta_ctx*`.    |
| `EngineApi` | `jobs`, `assets`, `interner`, `rng`                                              | Engine-owned `JobSystem*`, `AssetStore*`, `StringInterner*`, `RngHub*`.                    |
| `EngineApi` | `alloc_fn(size, align)`, `free_fn(ptr)`                                          | Routes cross-boundary heap traffic to `engine_alloc` / `engine_free` in `libengine_core`.  |
| `EngineApi` | `register_component(host, type_id, storage_id, schema, snapshot_fn, restore_fn)` | Registers POD `SchemaDesc` and reload snapshot/restore thunks before pool use.             |
| `EngineApi` | `register_system(host, phase, system_id, fn, user_data, priority)`               | Installs a system callback into `PhaseScheduler` and tracks it for unload cleanup.         |
| `EngineApi` | `track_connection(host, scoped_conn_ptr)`                                        | Transfers an `entt::scoped_connection` to `GameHost`'s `ConnectionGroup`.                  |
| `GameApi`   | `abi_version`, `struct_size`, `game_id`                                          | Module identity and ABI guard (`"bof3.base"`).                                             |
| `GameApi`   | `on_load(api, is_reload)`                                                        | Binds `meta_ctx`, registers components/systems, and initializes or restores module state.  |
| `GameApi`   | `on_unload(api, is_reload)`                                                      | Suspends reloadable state (when `is_reload` is true) and erases module-owned `ctx` types.  |
| `GameApi`   | `on_tick(api, dt)`                                                               | Per-step module hook executed after `SimWorld::tick(dt)` finishes all `SimPhase` barriers. |

### Flat C Module ABI (`ENGINE_CONTRACT_ABI_VERSION == 1`)

Implemented in [`sdk/abi/include/engine/sim/game_api_abi.h`](../../sdk/abi/include/engine/sim/game_api_abi.h) and wired by [`GameHost`](../../engine/sim/src/module/game_host.cpp), preserving the `abi_version` + `struct_size` prefix without version-suffixed struct names (enforced by [`rules/ast-grep/no-version-suffix-api.yml`](../../rules/ast-grep/no-version-suffix-api.yml)):

| Struct           | Implemented Fields / Callbacks                                                                                                                                                                         | Contract                                                                                                                               |
| ---------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | -------------------------------------------------------------------------------------------------------------------------------------- |
| `EngineServices` | `abi_version`, `struct_size`, `capability_flags`, `host`, `heap_alloc`/`heap_free`, `frame_alloc`, `scene_alloc`/`scene_reset`, `tlsf_alloc`/`tlsf_free`, `memory_telemetry`                           | Routes cross-DSO allocations directly to `SimWorld::memory()` arenas, TLSF, or engine heap.                                            |
| `EngineServices` | `log_write`, `log_should_emit`, `emit_event`, `trigger_event`, `subscribe_event`, `unsubscribe_event`, `frame_index`, `rng_next_u64`                                                                   | Exposes structured logging, flat POD `EventBus` marshaling, frame index, and `RngHub`.                                                 |
| `GameModuleApi`  | `abi_version`, `struct_size`, `state_schema_version`, `flags`, `game_id`, `game_version`, `on_load`, `on_quiesce`, `on_unload`, `on_tick`, `on_render_extract`, `serialize_state`, `deserialize_state` | Owns internal ECS; splits simulation tick from interpolated render extraction and hands over versioned binary state across hot-reload. |

## Hot-Reload Lifecycle

`GameHost` ([`engine/sim/include/engine/sim/game_host.hpp`](../../engine/sim/include/engine/sim/game_host.hpp), [`engine/sim/src/module/game_host.cpp`](../../engine/sim/src/module/game_host.cpp)) performs live shared-library hot reload without dangling vtables, stale signal pointers, or leaked mappings.

```mermaid
sequenceDiagram
    participant Host as Host Loop
    participant GH as GameHost
    participant Old as Game Module (Gen N)
    participant World as SimWorld (entt::registry)
    participant New as Game Module (Gen N+1)

    Host->>GH: ReloadDynamic(path)
    GH->>Old: on_unload(api, is_reload=true)
    GH->>World: unregister all game systems (PhaseScheduler)
    GH->>World: disconnect ConnectionGroup observers
    loop Each registered game component
        GH->>Old: snapshot_fn(registry, SchemaBuffer)
        GH->>World: registry.reset(storage_id)
        GH->>World: reflection.unregister_type(type_id)
    end
    GH->>GH: DynLib::close() + delete shadow copy
    GH->>GH: verify !is_library_mapped(old_shadow)
    GH->>New: copy to 0700 shadow dir + DynLib::open()
    GH->>New: openbof3_game_get_api() + ABI check
    GH->>New: on_load(api, is_reload=true)
    GH->>World: restore_and_migrate(SchemaBuffers)
    Host->>GH: tick(dt)
```

### Pre-Unload Quiesce Protocol

Every step runs in strict order before `DynLib::close()` unmaps the old code pages:

1. **Module quiesce, handover, and unload notification:** For `GameModuleApi`, `GameHost` fires `GameModuleUnloadingEvent`, calls `on_quiesce(&services_, is_reload)`, captures `serialize_state()` when `is_reload` is true, calls `on_unload(&services_, is_reload)`, and clears flat POD event subscriptions. For example, [`games/bof3/src/world/world_lifecycle.cpp`](../../games/bof3/src/world/world_lifecycle.cpp) tears down its Luau runtime, presenter cache, uploaded UI texture stamps, and scoped event subscriptions in `Game::Unload`.
2. **System teardown:** All `StrId` entries in `registered_systems_` are removed from `PhaseScheduler`.
3. **Observer teardown:** `game_connections_.disconnect_all()` drops every tracked `entt::scoped_connection`.
4. **Component snapshot and pool destruction:** For each registered game component, `snapshot_fn` copies live POD instances into an engine-owned `SchemaBuffer`. Immediately afterward, `world_.registry().reset(comp.storage_id)` destroys the game-instantiated `entt::storage<GameT>` so zero game-DSO vtable pointers survive inside `entt::registry`.
5. **Reflection cleanup:** `ReflectionCatalog::unregister_type()` clears per-world `entt::meta` entries via explicit `world_.meta_ctx()` without mutating any process-wide locator.
6. **Unmap verification:** `DynLib::close()` invokes `dlclose()` / `FreeLibrary()`, deletes the old shadow file, and checks `!GameHost::is_library_mapped(old_shadow)`. Reload fails fast if a stray reference pins the old DSO in memory.
7. **Shadow load and schema migration:** The new binary is copied into the process-private shadow directory, loaded, ABI-verified, and initialized via `on_load(&api_, true)`. `restore_and_migrate()` then restores entities:
   - **Fast path:** Identical `SchemaDesc::layout_hash` and `size` → direct bulk copy via `restore_fn`.
   - **Schema migration path:** Changed layout → field-by-field copy matching `(name, kind, size)`; added fields zero-initialize, removed fields drop cleanly, and removed component types skip without error.

**Empirical verification:** [`engine/sim/tests/hot_reload_test.cpp`](../../engine/sim/tests/hot_reload_test.cpp) reloads `test_game_v1` → `test_game_v2` (`GameApi`) live across 500 entities with reordered and newly added fields, verifies `dl_iterate_phdr` reports the v1 shadow completely unmapped, confirms core `Transform` pools stay untouched, and enforces a `< 750 ms` wall-clock reload ceiling. [`engine/sim/tests/module_hot_reload_test.cpp`](../../engine/sim/tests/module_hot_reload_test.cpp) verifies `test_module_v1` → `test_module_v2` (`GameModuleApi`) state handover, POD event teardown, and bad-ABI rollback.

## Cross-Platform Dynamic Libraries (`.dll` / `.so` / `.dylib`)

Platform loader calls stay isolated inside [`engine/base/include/engine/base/dynlib.hpp`](../../engine/base/include/engine/base/dynlib.hpp), [`engine/base/src/dynlib/dynlib_posix.cpp`](../../engine/base/src/dynlib/dynlib_posix.cpp), and [`engine/base/src/dynlib/dynlib_win32.cpp`](../../engine/base/src/dynlib/dynlib_win32.cpp). Public headers never include `<dlfcn.h>`, `<link.h>`, or `<windows.h>`.

| Platform | Extension | Load / Unload API                      | Private Shadow Copy                                    | Unmap Verification                                            | Link / Compiler Guard                                                       |
| -------- | --------- | -------------------------------------- | ------------------------------------------------------ | ------------------------------------------------------------- | --------------------------------------------------------------------------- |
| Linux    | `.so`     | `dlopen(path, RTLD_NOW \| RTLD_LOCAL)` | `mkdtemp("engine_hotreload_XXXXXX")` + `0700` perms    | `dl_iterate_phdr()` substring scan (`dynlib_posix.cpp`)       | `-fno-gnu-unique` on `engine_sim`, `bof3_slice`, `bof3_game`, `bof3_legacy` |
| macOS    | `.dylib`  | `dlopen(path, RTLD_NOW \| RTLD_LOCAL)` | `mkdtemp("engine_hotreload_XXXXXX")` + `0700` perms    | Baseline returns `false`; target adds `_dyld_get_image_name`  | `CMAKE_BUILD_RPATH_USE_ORIGIN=ON`, `RTLD_LOCAL`                             |
| Windows  | `.dll`    | `LoadLibraryW` (UTF-8 → UTF-16)        | Process-PID + atomic seq temp dir; frees source `.dll` | `GetModuleHandleW(wide_path) != nullptr` (`dynlib_win32.cpp`) | `ENTT_API_EXPORT` / `ENTT_API_IMPORT` DLL linkage                           |

- **Why shadow copies are mandatory:** On Windows, `LoadLibraryW` locks the mapped `.dll` (and `.pdb`), blocking rebuilds while the game runs. On POSIX, overwriting an active `.so`/`.dylib` in place risks `SIGBUS` or `dlopen` returning the cached handle for an identical path. Copying to `<private_dir>/<stem>_shadow_g<gen>_<seq><ext>` guarantees a fresh inode/path every generation.
- **Why `-fno-gnu-unique` is mandatory on Linux:** GCC can emit `STB_GNU_UNIQUE` for template static variables inside shared libraries, which prevents `dlclose()` from ever unmapping the DSO. [`engine/sim/CMakeLists.txt`](../../engine/sim/CMakeLists.txt) and [`games/bof3/CMakeLists.txt`](../../games/bof3/CMakeLists.txt) pass `-fno-gnu-unique` so `dlclose()` reliably drops refcount to zero.
- **Always dynamic engine and game boundary:** Production builds always load `game.so`/`game.dylib`/`game.dll` dynamically via `GameHost::LoadDynamic`. `GameHost::LoadStatic` remains solely as an in-process binding helper for contract unit tests.

## Arena Memory Tiers & Cross-Boundary Ownership

General-purpose `malloc`/`new` is banned from steady-state simulation and render loops (verified by [`engine/client/tests/zero_frame_alloc_test.cpp`](../../engine/client/tests/zero_frame_alloc_test.cpp) and `openbof_headless --verify-zero-alloc`). Memory is partitioned into five arena tiers ([`engine/base/include/engine/base/arena.hpp`](../../engine/base/include/engine/base/arena.hpp), `BasicArena<Storage>`, `SlotPool<T>`) plus an O(1) segregated pool ([`engine/base/include/engine/base/tlsf_pool.hpp`](../../engine/base/include/engine/base/tlsf_pool.hpp)):

| Tier | Type                                   | Lifetime / Reset Scope                    | Backing Mechanism                                                                                              | Primary Users                                        |
| ---- | -------------------------------------- | ----------------------------------------- | -------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------- |
| 1    | `VirtualArena`                         | Process / subsystem permanent or rewind   | OS VM reserve (`256 MiB` 64-bit, `32 MiB` 32-bit), `64 KiB` on-demand commit                                   | `StringInterner`, permanent tables, `std::pmr`       |
| 2    | `ScratchGuard` (`acquire_scratch`)     | Function scope (RAII mark/rewind)         | Two thread-local arenas plus stable overflow slots for deeper nesting                                          | Parsers, temporary path/string builds, query sorting |
| 3    | `FrameArena` (`SimWorld::frame_arena`) | Single tick/frame (ping-pong A/B swap)    | Two `VirtualArena` buffers (`32 MiB` standalone default; `8 MiB` in `MemoryContextConfig`)                     | Per-frame render lists, transient commands           |
| 4a   | `AreaArena` (`SimWorld::scene_arena`)  | Area / map / scene load → unload reset    | `VirtualArena` (`64 MiB` standalone default; `16 MiB` in `MemoryContextConfig`); `reset(decommit_excess=true)` | Field geometry, area scripts, encounter scratch      |
| 4b   | `PoolArena<T>`                         | Explicit entity/resource lifecycle        | Contiguous slot array + freelist returning 64-bit generational `Handle<T>`                                     | RHI resources, stable handle-addressed objects       |
| 5    | `engine_alloc` / `engine_free`         | Unbounded / long-lived dynamic storage    | Aligned engine heap (`system` or `mimalloc` via `OPENBOF3_ALLOCATOR`)                                          | Cross-DSO buffers, growable containers               |
| Aux  | `TlsfPool`                             | Fixed-budget arbitrary alloc/free in O(1) | Two-Level Segregated Fit (`30` FL × `16` SL bitmaps, `32 B` min block)                                         | Streaming caches, GPU staging, audio sub-pools       |

### Arena ownership and lifetime

- A `VirtualArena` reserves address space once with [mmap](../../engine/base/src/arena/arena_vm_posix.cpp) or [VirtualAlloc](../../engine/base/src/arena/arena_vm_win32.cpp). Committing another page keeps earlier pointers valid.
- `IArena` checks the allocation, mark, rewind and range operations at compile time. `ArenaScope` rewinds the exact arena that issued its mark. Resetting or moving an arena invalidates its marks. Scratch leases must be acquired, used and released on the same thread.
- ASan builds poison unused and rewound storage. Destroy the objects that use an arena before resetting it. The compiler only permits the typed arena helpers for trivially destructible types.
- For C++23 PMR containers, `ArenaMemoryResource resource{arena}` binds the concrete allocator directly. Pass a named `ArenaRef` when a caller selects the allocation policy at runtime. Both forms borrow their arguments. The overflow resource receives its allocations back with the original size and alignment.
- Objects allocated in one module and freed in another must use `api->alloc_fn` and `api->free_fn` to keep both sides on the same heap.

## Zero-Global EnTT `v4.0.0` State Rules

EnTT relies on type indices and `entt::meta_ctx` internals that break across shared-library boundaries unless configured explicitly. OpenBOF enforces five rules:

1. **Stable 64-bit atomic type IDs across all targets:** [`cmake/entt.cmake`](../../cmake/entt.cmake) defines `ENTT_ID_TYPE=std::uint64_t` and `ENTT_USE_ATOMIC` `INTERFACE` on `EnTT::EnTT` so every target (including flat-C-ABI modules that do not link `engine_sim`) shares identical EnTT layout and thread-safe type-index counters, while [`engine/sim/CMakeLists.txt`](../../engine/sim/CMakeLists.txt) sets `ENTT_API_EXPORT` `PRIVATE` on `engine_sim` and `ENTT_API_IMPORT` `INTERFACE` on its consumers. Core engine pools (`Transform`, `PrevTransform`, `WorldTransform`, `Teleported`, `Name`, `Parent`, `Children`, `PrefabRef`) are instantiated once inside [`SimWorld::SimWorld()`](../../engine/sim/src/world/world.cpp) so their vtables reside permanently in `libengine_sim`.
2. **Single world instance, zero global registries:** `SimWorld` ([`engine/sim/include/engine/sim/world.hpp`](../../engine/sim/include/engine/sim/world.hpp)) groups owned state into segregated nested domain structs (`ECSState`, `RuntimeServices`, `ExecutionState`) holding `entt::registry`, `entt::meta_ctx`, `RelationStore`, `ReflectionCatalog`, `DynamicPodStorage`, `PrefabRegistry`, `EventBus` (with its own `EventQueue`), `core::MemoryContext`, `ModSaveStore`, `RulePipelineRegistry`, and `PhaseScheduler`. `ConnectionGroup internal_connections_` sits last so internal observers unwind first. Multiple independent `SimWorld` instances can coexist in the same process (parallel tests, world cloning via `clone_world()`, headless servers).
3. **Explicit per-world `meta_ctx`:** Every `entt::meta_factory`, `entt::meta_reset`, and `entt::resolve` call passes `world.meta_ctx()` explicitly (zero `entt::locator<entt::meta_ctx>` globals). `bind_game_meta_context(api)` is kept as a no-op compatibility helper for legacy `GameApi` modules.
4. **Zero mutable file-scope globals in game modules:** All module runtime state lives either as trivially copyable POD components registered via `register_game_component<GameT>()` (validated by `static_assert(std::is_trivially_copyable_v<GameT>)`), or in `registry.ctx()` with explicit construction in `on_load` and erasure in `on_unload`. (Because EnTT `v4.0.0`'s `registry_context` stores type-erased `basic_any<0u>` values whose vtable lives in the emplacing DSO, every module-emplaced `ctx` entry must be erased before `dlclose()`.)
5. **BOF3 module state:** The BOF3 module ([`games/bof3/src/game_module.cpp`](../../games/bof3/src/game_module.cpp), [`games/bof3/src/world/world_lifecycle.cpp`](../../games/bof3/src/world/world_lifecycle.cpp)) owns a single `sim::SimWorld` with `GameContext` stored in `registry.ctx()`, typed domain components from [`components.hpp`](../../games/bof3/include/bof3/components.hpp), and events from [`events.hpp`](../../games/bof3/include/bof3/events.hpp), serializing compact state across `GameHost::ReloadDynamic()` without nested global registries or mutable globals.
