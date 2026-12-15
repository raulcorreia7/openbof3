# Engine ↔ Game Module Contract

OpenBOF separates the host engine from game logic across a pure-C ABI boundary, following the idTech (`GetGameAPI`) and Valve Source (`CreateInterface`) model. The host executable owns memory, the simulation world, platform I/O, rendering, and audio. Each game (`bof3_game`, `sandbox_game`, or a community Total Conversion) compiles as a stateless shared library (`.so`, `.dll`, `.dylib`) or links statically (`ENGINE_STATIC_GAME=ON`) with zero source changes.

## ABI Boundary (`EngineApi` / `GameApi` → `EngineServices` / `GameModuleApi`)

Every cross-module call passes through two plain C structs guarded by `abi_version` and `struct_size`. No C++ STL containers, exceptions, or RTTI cross the ABI entry point.

- **Current baseline:** [`engine/sim/include/engine/sim/game_api_abi.h`](../../engine/sim/include/engine/sim/game_api_abi.h), [`sdk/include/openbof3/sdk/game_api.h`](../../sdk/include/openbof3/sdk/game_api.h), and [`engine/sim/include/engine/sim/host_bridge.hpp`](../../engine/sim/include/engine/sim/host_bridge.hpp).
- **Target contract:** Consolidate `EngineApi` and `HostBridge` into a single versioned `EngineServices` service table paired with `GameModuleApi`, adding direct C ABI pointers for structured logging, VFS/assets, audio triggers, prototype registry, and typed hook/trigger registration so games never reach through ad-hoc `registry().ctx()` structs for engine services.

```text
+-------------------------------------------------------------------------+
| Host Process (openbof3_client / openbof3_headless)                      |
|  Owns: SimWorld (entt::registry + entt::meta_ctx), Arenas, AsyncVfs,    |
|        AssetStore, JobSystem, RngHub, RHI Device, AudioEngine, GameHost |
+------------------------------------+------------------------------------+
                                     |
        const EngineApi* (baseline)  |  const GameApi* (baseline)
     const EngineServices* (target)  |  const GameModuleApi* (target)
                  [ pure C ABI: abi_version + struct_size ]
                                     v
+-------------------------------------------------------------------------+
| Game Module (libbof3_game.so / bof3_game.dll / libbof3_game.dylib)      |
|  Exports: extern "C" const GameApi* openbof3_game_get_api(void)         |
|  Rules:   zero global mutable state, zero SDL/RHI/legacy linkage,       |
|           trivially copyable POD components registered via ABI          |
+-------------------------------------------------------------------------+
```

### Baseline C ABI (`ENGINE_GAME_API_VERSION == 1`)

Implemented in [`engine/sim/include/engine/sim/game_api_abi.h`](../../engine/sim/include/engine/sim/game_api_abi.h) and wired by [`GameHost`](../../engine/sim/src/game_host.cpp):

| Struct      | Field / Callback                                                                 | Contract                                                                                   |
| ----------- | -------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------ |
| `EngineApi` | `abi_version`, `struct_size`                                                     | Checked before `on_load`; rejects mismatched ABI or truncated structs.                     |
| `EngineApi` | `host`, `world`, `registry`, `meta_ctx`                                          | Engine-owned `GameHost*`, `SimWorld*`, `entt::registry*`, and shared `entt::meta_ctx*`.    |
| `EngineApi` | `jobs`, `assets`, `interner`, `rng`                                              | Engine-owned `JobSystem*`, `AssetStore*`, `StringInterner*`, `RngHub*`.                    |
| `EngineApi` | `alloc_fn(size, align)`, `free_fn(ptr)`                                          | Routes cross-boundary heap traffic to `engine_alloc` / `engine_free` in `libengine_core`.  |
| `EngineApi` | `register_component(host, type_id, storage_id, schema, snapshot_fn, restore_fn)` | Registers POD `SchemaDesc` and reload snapshot/restore thunks before pool use.             |
| `EngineApi` | `register_system(host, phase, system_id, fn, user_data, priority)`               | Installs a system callback into `PhaseScheduler` and tracks it for unload cleanup.         |
| `EngineApi` | `track_connection(host, scoped_conn_ptr)`                                        | Transfers an `entt::scoped_connection` to `GameHost`'s `ConnectionGroup`.                  |
| `GameApi`   | `abi_version`, `struct_size`, `game_id`                                          | Module identity and ABI guard (`"bof3.base"`, `"sandbox.tc"`).                             |
| `GameApi`   | `on_load(api, is_reload)`                                                        | Binds `meta_ctx`, registers components/systems, and initializes or restores module state.  |
| `GameApi`   | `on_unload(api, is_reload)`                                                      | Suspends reloadable state (when `is_reload` is true) and erases module-owned `ctx` types.  |
| `GameApi`   | `on_tick(api, dt)`                                                               | Per-step module hook executed after `SimWorld::tick(dt)` finishes all `SimPhase` barriers. |

### Target Service Contract (`EngineServices` ↔ `GameModuleApi`)

Target expansion preserves the same C ABI prefix (`abi_version`, `struct_size`) and extends the boundary without version-suffixed struct names (enforced by [`rules/ast-grep/no-version-suffix-api.yml`](../../rules/ast-grep/no-version-suffix-api.yml)):

| Target Surface   | Additions Over Baseline                                                                                 | Rationale                                                                              |
| ---------------- | ------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------- |
| `EngineServices` | Adds `logger`, `vfs`, `frame_arena`, `area_arena`, `prototypes`, `hooks`, `triggers`, `input`, `render` | Removes implicit `HostBridge` coupling and unifies logging, arenas, and mod hooks.     |
| `GameModuleApi`  | Adds `on_quiesce(services)` and `on_render_extract(services, alpha)` alongside `on_load/unload/tick`    | Splits simulation step from interpolated render extraction (`alpha` in `[0, 1]`).      |
| Allocation ABI   | Explicit `alloc_frame`, `alloc_area`, `alloc_heap`, `free_heap` function pointers                       | Lets game modules allocate straight from engine arenas without linking allocator CRTs. |

## Hot-Reload Lifecycle

`GameHost` ([`engine/sim/include/engine/sim/game_host.hpp`](../../engine/sim/include/engine/sim/game_host.hpp), [`engine/sim/src/game_host.cpp`](../../engine/sim/src/game_host.cpp)) performs live shared-library hot reload without dangling vtables, stale signal pointers, or leaked mappings.

```mermaid
sequenceDiagram
    participant Host as Host Loop
    participant GH as GameHost
    participant Old as Game Module (Gen N)
    participant World as SimWorld (entt::registry)
    participant New as Game Module (Gen N+1)

    Host->>GH: reload_dynamic(path)
    GH->>Old: on_unload(api, is_reload=true)
    GH->>World: unregister all game systems (PhaseScheduler)
    GH->>World: disconnect ConnectionGroup observers
    loop Each registered game component
        GH->>Old: snapshot_fn(registry, SchemaBuffer)
        GH->>World: registry.reset(storage_id)
        GH->>World: reflection.unregister_type(type_id)
    end
    GH->>GH: bind_meta_ctx_locator(nullptr)
    GH->>GH: DynLib::close() + delete shadow copy
    GH->>GH: verify !is_library_mapped(old_shadow)
    GH->>New: copy to 0700 shadow dir + DynLib::open()
    GH->>New: openbof3_game_get_api() + ABI check
    GH->>GH: bind_meta_ctx_locator(&world.meta_ctx())
    GH->>New: on_load(api, is_reload=true)
    GH->>World: restore_and_migrate(SchemaBuffers)
    Host->>GH: tick(dt)
```

### Pre-Unload Quiesce Protocol

Every step runs in strict order before `DynLib::close()` unmaps the old code pages:

1. **Module notification:** `game_api_->on_unload(&api_, is_reload)` flushes any module-specific transient state (for example, [`games/bof3/src/game.cpp`](../../games/bof3/src/game.cpp) calls `Adventure::suspend()` and `ctx.erase<bof3::Adventure>()`).
2. **System teardown:** All `StrId` entries in `registered_systems_` are removed from `PhaseScheduler`.
3. **Observer teardown:** `game_connections_.disconnect_all()` drops every tracked `entt::scoped_connection`.
4. **Component snapshot and pool destruction:** For each registered game component, `snapshot_fn` copies live POD instances into an engine-owned `SchemaBuffer`. Immediately afterward, `world_.registry().reset(comp.storage_id)` destroys the game-instantiated `entt::storage<GameT>` so zero game-DSO vtable pointers survive inside `entt::registry`.
5. **Reflection cleanup:** `ReflectionCatalog::unregister_type()` clears `entt::meta` entries and `bind_meta_ctx_locator(nullptr)` detaches the locator.
6. **Unmap verification:** `DynLib::close()` invokes `dlclose()` / `FreeLibrary()`, deletes the old shadow file, and checks `!GameHost::is_library_mapped(old_shadow)`. Reload fails fast if a stray reference pins the old DSO in memory.
7. **Shadow load and schema migration:** The new binary is copied into the process-private shadow directory, loaded, ABI-verified, and initialized via `on_load(&api_, true)`. `restore_and_migrate()` then restores entities:
   - **Fast path:** Identical `SchemaDesc::layout_hash` and `size` → direct bulk copy via `restore_fn`.
   - **Schema migration path:** Changed layout → field-by-field copy matching `(name, kind, size)`; added fields zero-initialize, removed fields drop cleanly, and removed component types skip without error.

**Empirical verification:** [`engine/sim/tests/hot_reload_test.cpp`](../../engine/sim/tests/hot_reload_test.cpp) reloads `test_game_v1` → `test_game_v2` live across 500 entities with reordered and newly added fields, verifies `dl_iterate_phdr` reports the v1 shadow completely unmapped, confirms core `Transform` pools stay untouched, and enforces a `< 750 ms` wall-clock reload ceiling.

## Cross-Platform Dynamic Libraries (`.dll` / `.so` / `.dylib`)

Platform loader calls stay isolated inside [`engine/core/include/engine/core/dynlib.hpp`](../../engine/core/include/engine/core/dynlib.hpp), [`engine/core/src/dynlib_posix.cpp`](../../engine/core/src/dynlib_posix.cpp), and [`engine/core/src/dynlib_win32.cpp`](../../engine/core/src/dynlib_win32.cpp). Public headers never include `<dlfcn.h>`, `<link.h>`, or `<windows.h>`.

| Platform | Extension | Load / Unload API                      | Private Shadow Copy                                    | Unmap Verification                                            | Link / Compiler Guard                             |
| -------- | --------- | -------------------------------------- | ------------------------------------------------------ | ------------------------------------------------------------- | ------------------------------------------------- |
| Linux    | `.so`     | `dlopen(path, RTLD_NOW \| RTLD_LOCAL)` | `mkdtemp("engine_hotreload_XXXXXX")` + `0700` perms    | `dl_iterate_phdr()` substring scan (`dynlib_posix.cpp`)       | `-fno-gnu-unique` on `engine_sim` and game DSOs   |
| macOS    | `.dylib`  | `dlopen(path, RTLD_NOW \| RTLD_LOCAL)` | `mkdtemp("engine_hotreload_XXXXXX")` + `0700` perms    | Baseline returns `false`; target adds `_dyld_get_image_name`  | `CMAKE_BUILD_RPATH_USE_ORIGIN=ON`, `RTLD_LOCAL`   |
| Windows  | `.dll`    | `LoadLibraryW` (UTF-8 → UTF-16)        | Process-PID + atomic seq temp dir; frees source `.dll` | `GetModuleHandleW(wide_path) != nullptr` (`dynlib_win32.cpp`) | `ENTT_API_EXPORT` / `ENTT_API_IMPORT` DLL linkage |

- **Why shadow copies are mandatory:** On Windows, `LoadLibraryW` locks the mapped `.dll` (and `.pdb`), blocking rebuilds while the game runs. On POSIX, overwriting an active `.so`/`.dylib` in place risks `SIGBUS` or `dlopen` returning the cached handle for an identical path. Copying to `<private_dir>/<stem>_shadow_g<gen>_<seq><ext>` guarantees a fresh inode/path every generation.
- **Why `-fno-gnu-unique` is mandatory on Linux:** GCC can emit `STB_GNU_UNIQUE` for template static variables inside shared libraries, which prevents `dlclose()` from ever unmapping the DSO. [`engine/sim/CMakeLists.txt`](../../engine/sim/CMakeLists.txt) and [`games/bof3/CMakeLists.txt`](../../games/bof3/CMakeLists.txt) pass `-fno-gnu-unique` so `dlclose()` reliably drops refcount to zero.
- **Static parity (`ENGINE_STATIC_GAME=ON`):** `GameHost::load_static(&openbof3_game_get_api)` binds the identical `GameApi` table directly for consoles, single-binary builds, or static sanitizer runs.

## Arena Memory Tiers & Cross-Boundary Ownership

General-purpose `malloc`/`new` is banned from steady-state simulation and render loops (verified by [`engine/client/tests/zero_frame_alloc_test.cpp`](../../engine/client/tests/zero_frame_alloc_test.cpp) and `openbof3_headless --verify-zero-alloc`). Memory is partitioned into five arena tiers ([`engine/core/include/engine/core/arena.hpp`](../../engine/core/include/engine/core/arena.hpp)) plus an O(1) segregated pool ([`engine/core/include/engine/core/tlsf_pool.hpp`](../../engine/core/include/engine/core/tlsf_pool.hpp)):

| Tier | Type                                | Lifetime / Reset Scope                    | Backing Mechanism                                                              | Primary Users                                        |
| ---- | ----------------------------------- | ----------------------------------------- | ------------------------------------------------------------------------------ | ---------------------------------------------------- |
| 1    | `VirtualArena`                      | Process / subsystem permanent or rewind   | OS VM reserve (`256 MiB` 64-bit, `32 MiB` 32-bit), `64 KiB` on-demand commit   | `StringInterner`, permanent tables, `std::pmr`       |
| 2    | `ScratchGuard` (`acquire_scratch`)  | Function scope (RAII mark/rewind)         | Dual thread-local `VirtualArena`s; selects non-conflicting arena automatically | Parsers, temporary path/string builds, query sorting |
| 3    | `FrameArena` (`global_frame_arena`) | Single tick/frame (ping-pong A/B swap)    | Two `32 MiB` `VirtualArena` buffers; `current()` vs `previous()`               | Per-frame render lists, transient commands           |
| 4a   | `AreaArena`                         | Area / map / scene load → unload reset    | `64 MiB` `VirtualArena`; `reset(decommit_excess=true)` returns pages to OS     | Field geometry, area scripts, encounter scratch      |
| 4b   | `PoolArena<T>`                      | Explicit entity/resource lifecycle        | Contiguous slot array + freelist returning 64-bit generational `Handle<T>`     | RHI resources, stable handle-addressed objects       |
| 5    | `engine_alloc` / `engine_free`      | Unbounded / long-lived dynamic storage    | Aligned engine heap (`system` or `mimalloc` via `OPENBOF3_ALLOCATOR`)          | Cross-DSO buffers, growable containers               |
| Aux  | `TlsfPool`                          | Fixed-budget arbitrary alloc/free in O(1) | Two-Level Segregated Fit (`30` FL × `16` SL bitmaps, `32 B` min block)         | Streaming caches, GPU staging, audio sub-pools       |

**Key invariants:**

- **Zero pointer relocation:** `VirtualArena` reserves virtual address space up front (`mmap(PROT_NONE)` in [`arena_vm_posix.cpp`](../../engine/core/src/arena_vm_posix.cpp), `VirtualAlloc(MEM_RESERVE)` in [`arena_vm_win32.cpp`](../../engine/core/src/arena_vm_win32.cpp)) and commits `64 KiB` pages on demand (`mprotect` / `VirtualAlloc(MEM_COMMIT)`). Existing pointers stay valid as the arena grows.
- **ASan poison hygiene:** `LinearArena` and `VirtualArena` poison rewound or reset memory regions under AddressSanitizer (`__asan_poison_memory_region`) and unpoison on allocation, turning arena use-after-rewind bugs into immediate crashes.
- **Single-allocator DSO rule:** Any heap object allocated by a game module and freed by the host (or vice versa) must use `api->alloc_fn` / `api->free_fn`, preventing cross-CRT heap corruption on Windows and allocator mismatches under `mimalloc`.
- **STL bridge:** `ArenaMemoryResource` adapts any `LinearArena` or `VirtualArena` to C++23 `std::pmr` containers (`ArenaVec<T>`, `ArenaStr`).

## Zero-Global EnTT `v4.0.0` State Rules

EnTT relies on type indices and `entt::meta_ctx` internals that break across shared-library boundaries unless configured explicitly. OpenBOF enforces five rules:

1. **Stable 64-bit type IDs across DSOs:** [`engine/sim/CMakeLists.txt`](../../engine/sim/CMakeLists.txt) sets `ENTT_ID_TYPE=std::uint64_t` `PUBLIC`, `ENTT_API_EXPORT` `PRIVATE` on `engine_sim`, and `ENTT_API_IMPORT` `INTERFACE` on all consumers. Core engine pools (`Transform`, `PrevTransform`, `WorldTransform`, `Teleported`, `Name`, `Parent`, `Children`, `PrefabRef`) are instantiated once inside [`SimWorld::SimWorld()`](../../engine/sim/src/world.cpp) so their vtables reside permanently in `libengine_sim`.
2. **Single world instance, zero global registries:** `SimWorld` ([`engine/sim/include/engine/sim/world.hpp`](../../engine/sim/include/engine/sim/world.hpp)) owns `entt::registry`, `entt::meta_ctx`, `RelationStore`, `ReflectionCatalog`, `DynamicPodStorage`, `PrefabRegistry`, `EventQueue`, `RulePipelineRegistry`, `PhaseScheduler`, and `ModSaveStore`. Multiple independent `SimWorld` instances can coexist in the same process (parallel tests, world cloning via `clone_world()`, headless servers).
3. **Explicit `meta_ctx` binding:** Every game module calls `bind_game_meta_context(api)` as its first action in `on_load` ([`games/bof3/src/game.cpp`](../../games/bof3/src/game.cpp), [`games/sandbox/src/sandbox_game.cpp`](../../games/sandbox/src/sandbox_game.cpp)), pointing its local `entt::locator<entt::meta_ctx>` at the host's `meta_ctx` with a no-op deleter.
4. **Zero mutable file-scope globals in game modules:** All module runtime state lives either as trivially copyable POD components registered via `register_game_component<GameT>()` (validated by `static_assert(std::is_trivially_copyable_v<GameT>)`), or in `registry.ctx()` with explicit construction in `on_load` and erasure in `on_unload`.
5. **Known BOF3 migration item:** Today [`bof3::Session`](../../games/bof3/src/session.hpp) nests an inner `SimWorld` inside `bof3::Adventure` and serializes `HostBridge::reload_state` across reload. The ongoing native refactor ([`psx-free-refactor.md`](psx-free-refactor.md)) moves live BOF3 entities directly into the host-owned `SimWorld` so `GameHost` migrates them natively without a separate serialization pass.
