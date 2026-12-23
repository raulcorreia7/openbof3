# Engine and game module contract

The host owns the clock, world, devices and module lifetime. A game supplies rules and systems. Store per-world state inside the game module instance and expose frames, audio, VFS, UI, and events across the flat C11 contract.

## ABI boundaries

[`GameHost`](../../engine/sim/src/module/game_host.cpp) loads dynamic and static game modules through the single flat versioned C11 contract in [`sdk/abi/include/engine/sim/game_api_abi.h`](../../sdk/abi/include/engine/sim/game_api_abi.h), exported via `engine_game_module_get_api` ([`sdk/abi/include/openbof/sdk/game_api.h`](../../sdk/abi/include/openbof/sdk/game_api.h)):

- **Strict DSO isolation:** Never cross the DSO boundary with `entt::registry`, `entt::dispatcher`, `entt::meta_ctx`, or C++ STL types. Each module owns its internal ECS and hands over state via versioned binary buffers (`serialize_state` / `deserialize_state`), and `GameHost::SaveModuleState` / `RestoreModuleState` drive Play-In-Editor rollback snapshots.
- **Zero-dependency C++23 wrappers:** [`sdk/abi/include/contract/game_module.hpp`](../../sdk/abi/include/contract/game_module.hpp) (`namespace contract`, used by `engine/`) and [`sdk/abi/include/openbof/contract.hpp`](../../sdk/abi/include/openbof/contract.hpp) (`namespace openbof`, used by `sdk/` and `games/`) eliminate `Engine*` prefixes from C++ code. Heap allocations route through `core::HeapAlloc`, `core::HeapFree`, and `core::PurgeHeapMemory`.
- **BOF3 implementation:** [`games/bof3/src/game_module.cpp`](../../games/bof3/src/game_module.cpp) and [`games/bof3/src/world/world_lifecycle.cpp`](../../games/bof3/src/world/world_lifecycle.cpp) implement the flat `GameModuleContract` contract.
- **Contract verification:** Verified by [`engine_contract_test.cpp`](../../engine/sim/tests/engine_contract_test.cpp) and [`module_hot_reload_test.cpp`](../../engine/sim/tests/module_hot_reload_test.cpp).

```text
+-------------------------------------------------------------------------+
| Host Process (openbof_client / openbof_headless)                        |
|  Owns: SimWorld (entt::registry + entt::meta_ctx + EventBus +           |
|        MemoryContext), AsyncVFS, AssetSystem, JobSystem, RNGHub,        |
|        RHI Device, AudioEngine, GameHost                                |
+------------------------------------+------------------------------------+
                                     |
   const EngineServices* (flat C11)  |  const GameModuleApi* (engine_game_module_get_api)
                  [ pure C ABI: abi_version + struct_size ]
                                     v
+-------------------------------------------------------------------------+
| Game Module (game.so / game.dll / game.dylib)                           |
|  Exports: engine_game_module_get_api                                    |
|  Rules:   zero global mutable state, zero SDL/RHI/importer linkage,     |
|           isolated ECS and versioned binary state handover              |
+-------------------------------------------------------------------------+
```

### Flat C11 module ABI (`ENGINE_CONTRACT_ABI_VERSION == 1`)

Implemented in [`sdk/abi/include/engine/sim/game_api_abi.h`](../../sdk/abi/include/engine/sim/game_api_abi.h) and wired by [`GameHost`](../../engine/sim/src/module/game_host.cpp), preserving the `abi_version` + `struct_size` prefix without version-suffixed struct names (enforced by [`rules/ast-grep/no-version-suffix-api.yml`](../../rules/ast-grep/no-version-suffix-api.yml)):

| Struct           | Implemented Fields / Callbacks                                                                                                                                                                         | Contract                                                                                                                               |
| ---------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | -------------------------------------------------------------------------------------------------------------------------------------- |
| `EngineServices` | `abi_version`, `struct_size`, `capability_flags`, `host`, `heap_alloc`/`heap_free`, `frame_alloc`, `scene_alloc`/`scene_reset`, `tlsf_alloc`/`tlsf_free`, `memory_telemetry`                           | Routes cross-DSO allocations directly to `SimWorld::Memory()` arenas, TLSF, or engine heap.                                            |
| `EngineServices` | `log_write`, `log_should_emit`, `emit_event`, `trigger_event`, `subscribe_event`, `unsubscribe_event`, `frame_index`, `rng_next_u64`                                                                   | Exposes structured logging, flat POD `EventBus` marshaling, frame index, and `RNGHub`.                                                 |
| `EngineServices` | `instance_storage`, `read_input`, `draw_2d`, `register_system`, `submit_hud`, `render`, `audio`, `vfs`, `ui`                                                                                           | Optional versioned sub-tables for per-activation storage, input, 2D/3D rendering, audio, VFS, UI, and system scheduling.               |
| `GameModuleApi`  | `abi_version`, `struct_size`, `state_schema_version`, `flags`, `game_id`, `game_version`, `on_load`, `on_quiesce`, `on_unload`, `on_tick`, `on_render_extract`, `serialize_state`, `deserialize_state` | Owns internal ECS; splits simulation tick from interpolated render extraction and hands over versioned binary state across hot-reload. |

## Hot-reload lifecycle

`GameHost` ([`engine/sim/include/engine/sim/game_host.hpp`](../../engine/sim/include/engine/sim/game_host.hpp), [`engine/sim/src/module/game_host.cpp`](../../engine/sim/src/module/game_host.cpp)) performs live shared-library hot reload without dangling vtables, stale signal pointers, or leaked mappings.

```mermaid
sequenceDiagram
    participant Host as Host Loop
    participant GH as GameHost
    participant Old as Game Module (Gen N)
    participant World as SimWorld
    participant New as Game Module (Gen N+1)

    Host->>GH: ReloadDynamic(path)
    GH->>Old: on_quiesce(services, is_reload=true)
    GH->>Old: serialize_state(services, writer)
    GH->>Old: on_unload(services, is_reload=true)
    GH->>World: clear POD event subs + unregister module systems
    GH->>GH: DynLib::Close()
    GH->>GH: verify !IsLibraryMapped(old_shadow)
    GH->>New: copy to 0700 shadow dir + DynLib::Open()
    GH->>New: engine_game_module_get_api() + ABI check
    GH->>New: on_load(services, is_reload=true)
    GH->>New: deserialize_state(services, view)
    Host->>GH: Tick(dt)
```

### Pre-unload quiesce protocol

Every step runs in strict order before `DynLib::Close()` unmaps the old code pages:

1. **Module quiesce and state handover:** `GameHost` fires `GameModuleUnloadingEvent`, calls `on_quiesce(&m_services, is_reload)`, and captures `serialize_state()` when `is_reload` is true.
2. **Unload notification:** Calls `on_unload(&m_services, is_reload)`. For example, [`games/bof3/src/world/world_lifecycle.cpp`](../../games/bof3/src/world/world_lifecycle.cpp) tears down its Luau runtime, presenter cache, uploaded UI texture stamps, and scoped event subscriptions in `Game::Unload`.
3. **Subscription and storage teardown:** Clears all flat POD event subscriptions (`m_pod_event_subs`) and frees per-activation `m_instance` storage so zero module code pointers remain.
4. **System teardown:** All `StrID` entries in `m_registered_systems` are removed from `PhaseScheduler`.
5. **Unmap verification:** `DynLib::Close()` invokes `dlclose()` / `FreeLibrary()` and checks `!GameHost::IsLibraryMapped(old_shadow)`. Reload fails fast if a stray reference pins the old DSO in memory.
6. **Shadow load, restore, and rollback:** The new binary is copied into the process-private shadow directory, loaded, ABI-verified, initialized via `on_load(&m_services, true)`, and restored via `deserialize_state(&m_services, &view)`. If any step fails, `GameHost` rolls back to the preserved previous shadow file (including same-path overwrites).

**Empirical verification:** [`engine/sim/tests/module_hot_reload_test.cpp`](../../engine/sim/tests/module_hot_reload_test.cpp) verifies `test_module_v1` to `test_module_v2` state handover across 64 entities, POD event teardown, bad-ABI and corrupt-file same-path rollback, recovery, and unmap verification.

## Cross-platform dynamic libraries (`.dll` / `.so` / `.dylib`)

Platform loader calls stay isolated inside [`engine/base/include/engine/base/dynlib.hpp`](../../engine/base/include/engine/base/dynlib.hpp), [`engine/base/src/dynlib/dynlib_posix.cpp`](../../engine/base/src/dynlib/dynlib_posix.cpp), and [`engine/base/src/dynlib/dynlib_win32.cpp`](../../engine/base/src/dynlib/dynlib_win32.cpp). Public headers never include `<dlfcn.h>`, `<link.h>`, or `<windows.h>`.

| Platform | Extension | Load / Unload API                      | Private Shadow Copy                                    | Unmap Verification                                            | Link / Compiler Guard                                                         |
| -------- | --------- | -------------------------------------- | ------------------------------------------------------ | ------------------------------------------------------------- | ----------------------------------------------------------------------------- |
| Linux    | `.so`     | `dlopen(path, RTLD_NOW \| RTLD_LOCAL)` | `mkdtemp("engine_hotreload_XXXXXX")` + `0700` perms    | `dl_iterate_phdr()` substring scan (`dynlib_posix.cpp`)       | `-fno-gnu-unique` on `engine_sim`, `bof3_slice`, `bof3_game`, `bof3_importer` |
| macOS    | `.dylib`  | `dlopen(path, RTLD_NOW \| RTLD_LOCAL)` | `mkdtemp("engine_hotreload_XXXXXX")` + `0700` perms    | Baseline returns `false`; target adds `_dyld_get_image_name`  | `CMAKE_BUILD_RPATH_USE_ORIGIN=ON`, `RTLD_LOCAL`                               |
| Windows  | `.dll`    | `LoadLibraryW` (UTF-8 to UTF-16)       | Process-PID + atomic seq temp dir; frees source `.dll` | `GetModuleHandleW(wide_path) != nullptr` (`dynlib_win32.cpp`) | `ENTT_API_EXPORT` / `ENTT_API_IMPORT` DLL linkage                             |

- **Why shadow copies are mandatory:** On Windows, `LoadLibraryW` locks the mapped `.dll` (and `.pdb`), blocking rebuilds while the game runs. On POSIX, overwriting an active `.so`/`.dylib` in place risks `SIGBUS` or `dlopen` returning the cached handle for an identical path. Copying to `<private_dir>/<stem>_shadow_g<gen>_<seq><ext>` guarantees a fresh inode/path every generation.
- **Why `-fno-gnu-unique` is mandatory on Linux:** GCC can emit `STB_GNU_UNIQUE` for template static variables inside shared libraries, which prevents `dlclose()` from ever unmapping the DSO. [`engine/sim/CMakeLists.txt`](../../engine/sim/CMakeLists.txt) and [`games/bof3/CMakeLists.txt`](../../games/bof3/CMakeLists.txt) pass `-fno-gnu-unique` so `dlclose()` reliably drops refcount to zero.
- **Always dynamic engine and game boundary:** Production builds always load `game.so`/`game.dylib`/`game.dll` dynamically via `GameHost::LoadDynamic`. `GameHost::LoadStatic` remains solely as an in-process binding helper for contract unit tests.

## Arena memory tiers and cross-boundary ownership

General-purpose `malloc`/`new` is banned from steady-state simulation and render loops (verified by [`engine/client/tests/zero_frame_alloc_test.cpp`](../../engine/client/tests/zero_frame_alloc_test.cpp) and `openbof_headless --verify-zero-alloc`). Memory is partitioned into five arena tiers ([`engine/base/include/engine/base/arena.hpp`](../../engine/base/include/engine/base/arena.hpp), `BasicArena<Storage>`, `SlotPool<T>`) plus an O(1) segregated pool ([`engine/base/include/engine/base/tlsf_pool.hpp`](../../engine/base/include/engine/base/tlsf_pool.hpp)):

| Tier | Type                                  | Lifetime / Reset Scope                    | Backing Mechanism                                                                                              | Primary Users                                        |
| ---- | ------------------------------------- | ----------------------------------------- | -------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------- |
| 1    | `VirtualArena`                        | Process / subsystem permanent or rewind   | OS VM reserve (`256 MiB` 64-bit, `32 MiB` 32-bit), `64 KiB` on-demand commit                                   | `StringInterner`, permanent tables, `std::pmr`       |
| 2    | `ScratchGuard` (`AcquireScratch`)     | Function scope (RAII mark/rewind)         | Two thread-local arenas plus stable overflow slots for deeper nesting                                          | Parsers, temporary path/string builds, query sorting |
| 3    | `FrameArena` (`SimWorld::FrameArena`) | Single tick/frame (ping-pong A/B swap)    | Two `VirtualArena` buffers (`32 MiB` standalone default; `8 MiB` in `MemoryContextConfig`)                     | Per-frame render lists, transient commands           |
| 4a   | `AreaArena` (`SimWorld::SceneArena`)  | Area / map / scene load to unload reset   | `VirtualArena` (`64 MiB` standalone default; `16 MiB` in `MemoryContextConfig`); `Reset(decommit_excess=true)` | Field geometry, area scripts, encounter scratch      |
| 4b   | `PoolArena<T>`                        | Explicit entity/resource lifecycle        | Contiguous slot array + freelist returning 64-bit generational `Handle<T>`                                     | RHI resources, stable handle-addressed objects       |
| 5    | `core::HeapAlloc` / `core::HeapFree`  | Unbounded / long-lived dynamic storage    | Aligned engine heap (`system` or `mimalloc` via `OPENBOF3_ALLOCATOR`)                                          | Cross-DSO buffers, growable containers               |
| Aux  | `TlsfPool`                            | Fixed-budget arbitrary alloc/free in O(1) | Two-Level Segregated Fit (`30` FL × `16` SL bitmaps, `32 B` min block)                                         | Streaming caches, GPU staging, audio sub-pools       |

### Arena ownership and lifetime

- A `VirtualArena` reserves address space once with [mmap](../../engine/base/src/arena/arena_vm_posix.cpp) or [VirtualAlloc](../../engine/base/src/arena/arena_vm_win32.cpp). Committing another page keeps earlier pointers valid.
- `IArena` checks the allocation, mark, rewind and range operations at compile time. `ArenaScope` rewinds the exact arena that issued its mark. Resetting or moving an arena invalidates its marks. Scratch leases must be acquired, used and released on the same thread.
- ASan builds poison unused and rewound storage. Destroy the objects that use an arena before resetting it. The compiler only permits the typed arena helpers for trivially destructible types.
- For C++23 PMR containers, `ArenaMemoryResource resource{arena}` binds the concrete allocator directly. Pass a named `ArenaRef` when a caller selects the allocation policy at runtime. Both forms borrow their arguments. The overflow resource receives its allocations back with the original size and alignment.
- Objects allocated in one module and freed in another must use `services->heap_alloc` and `services->heap_free` to keep both sides on the same heap.

## Zero-global EnTT `v4.0.0` state rules

EnTT relies on type indices and `entt::meta_ctx` internals that break across shared-library boundaries unless configured explicitly. OpenBOF enforces five rules:

1. **Stable 64-bit atomic type IDs across all targets:** [`cmake/entt.cmake`](../../cmake/entt.cmake) defines `ENTT_ID_TYPE=std::uint64_t` and `ENTT_USE_ATOMIC` `INTERFACE` on `EnTT::EnTT` so every target (including flat-C-ABI modules that do not link `engine_sim`) shares identical EnTT layout and thread-safe type-index counters, while [`engine/sim/CMakeLists.txt`](../../engine/sim/CMakeLists.txt) sets `ENTT_API_EXPORT` `PRIVATE` on `engine_sim` and `ENTT_API_IMPORT` `INTERFACE` on its consumers. Core engine pools (`Transform`, `PrevTransform`, `WorldTransform`, `Teleported`, `Name`, `Parent`, `Children`, `PrefabRef`) are instantiated once inside [`SimWorld::SimWorld()`](../../engine/sim/src/world/world.cpp) so their vtables reside permanently in `libengine_sim`.
2. **Single world instance, zero global registries:** `SimWorld` ([`engine/sim/include/engine/sim/world.hpp`](../../engine/sim/include/engine/sim/world.hpp)) groups owned state into segregated nested domain structs (`ECSState`, `RuntimeServices`, `ExecutionState`) holding `entt::registry`, `entt::meta_ctx`, `RelationStore`, `ReflectionCatalog`, `DynamicPodStorage`, `PrefabRegistry`, `EventBus` (with its own `EventQueue`), `core::MemoryContext`, `ModSaveStore`, `RulePipelineRegistry`, and `PhaseScheduler`. `ConnectionGroup m_internal_connections` sits last so internal observers unwind first. Multiple independent `SimWorld` instances can coexist in the same process (parallel tests, world cloning via `CloneWorld()`, headless servers).
3. **Explicit per-world `meta_ctx`:** Every `entt::meta_factory`, `entt::meta_reset`, and `entt::resolve` call passes `world.MetaCtx()` explicitly (zero `entt::locator<entt::meta_ctx>` globals). Verified by [`entt_modern_test.cpp`](../../engine/sim/tests/entt_modern_test.cpp).
4. **Zero mutable file-scope globals in game modules:** All module runtime state lives inside the per-activation `instance_storage` block allocated by `GameHost` and destroyed cleanly in `on_unload`.
5. **BOF3 module state:** The BOF3 module ([`games/bof3/src/game_module.cpp`](../../games/bof3/src/game_module.cpp), [`games/bof3/src/world/world_lifecycle.cpp`](../../games/bof3/src/world/world_lifecycle.cpp)) owns a single `sim::SimWorld` with `GameContext` stored in `registry.ctx()`, typed domain components from [`components.hpp`](../../games/bof3/include/bof3/components.hpp), and events from [`events.hpp`](../../games/bof3/include/bof3/events.hpp), serializing compact state across `GameHost::ReloadDynamic()` without nested global registries or mutable globals.
