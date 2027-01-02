# Engine and game module contract

The host owns the clock, world, devices and module lifetime. A game supplies rules and systems. Store per-world state inside the game module instance and expose frames, audio, VFS, UI, and events across the flat C11 contract.

## ABI boundaries

[`GameHost`](../../engine/sim/module/game_host.cpp) loads dynamic and static game modules through the single versioned C11 contract in [`sdk/abi/game_api_abi.h`](../../sdk/abi/game_api_abi.h), exported via `engine_game_module_get_api` ([`sdk/abi/game_api.h`](../../sdk/abi/game_api.h)):

- **Shared-library isolation:** Never pass `sim::SimRuntime` or C++ standard library types across the shared-library boundary. Each module owns its internal simulation runtime and transfers state through versioned binary buffers (`serialize_state` / `deserialize_state`), and `GameHost::SaveModuleState` / `RestoreModuleState` drive Play-In-Editor rollback snapshots.
- **Standalone C++23 wrappers:** [`sdk/abi/game_module.hpp`](../../sdk/abi/game_module.hpp) (`namespace contract`, used by `engine/`) and [`sdk/abi/contract.hpp`](../../sdk/abi/contract.hpp) (`namespace sdk`, used by `sdk/` and `games/`) wrap the C ABI without `Engine*` prefixes in C++ code. Heap allocations route through `core::HeapAlloc`, `core::HeapFree`, and `core::PurgeHeapMemory`.
- **BOF3 implementation:** [`games/bof3/bridge/host/game_module.cpp`](../../games/bof3/bridge/host/game_module.cpp) and [`games/bof3/bridge/host/decomp_module_host.cpp`](../../games/bof3/bridge/host/decomp_module_host.cpp) implement the `GameModuleContract` contract.
- **Contract verification:** Verified by [`engine_contract_test.cpp`](../../engine/sim/tests/engine_contract_test.cpp) and [`module_hot_reload_test.cpp`](../../engine/sim/tests/module_hot_reload_test.cpp).

```text
+-------------------------------------------------------------------------+
| Host Process (host_desktop / host_headless)                        |
|  Owns: SimRuntime (EventBus + MemoryContext + RulePipelineRegistry),    |
|        AsyncVFS, AssetSystem, JobSystem, RNGHub,                        |
|        RHI Device, SoundWorld, GameHost                                 |
+------------------------------------+------------------------------------+
                                     |
   const EngineServices* (flat C11)  |  const GameModuleApi* (engine_game_module_get_api)
                  [ pure C ABI: abi_version + struct_size ]
                                     v
+-------------------------------------------------------------------------+
| Game Module (game.so / game.dll / game.dylib)                           |
|  Exports: engine_game_module_get_api                                    |
|  Rules:   zero global mutable state, zero SDL/RHI/importer linkage,     |
|           isolated runtime state and versioned binary state handover    |
+-------------------------------------------------------------------------+
```

### C11 module ABI (`ENGINE_CONTRACT_ABI_VERSION == 1`)

Implemented in [`sdk/abi/game_api_abi.h`](../../sdk/abi/game_api_abi.h) and wired by [`GameHost`](../../engine/sim/module/game_host.cpp), preserving the `abi_version` + `struct_size` prefix without version-suffixed struct names (enforced by [`rules/ast-grep/no-version-suffix-api.yml`](../../rules/ast-grep/no-version-suffix-api.yml)):

| Struct           | Implemented fields / callbacks                                                                                                                                                                         | Contract                                                                                                                                           |
| ---------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | -------------------------------------------------------------------------------------------------------------------------------------------------- |
| `EngineServices` | `abi_version`, `struct_size`, `capability_flags`, `host`, `heap_alloc`/`heap_free`, `frame_alloc`, `scene_alloc`/`scene_reset`, `tlsf_alloc`/`tlsf_free`, `memory_telemetry`                           | Routes cross-module allocations directly to `SimRuntime::Memory()` arenas or the engine heap.                                                      |
| `EngineServices` | `log_write`, `log_should_emit`, `emit_event`, `trigger_event`, `subscribe_event`, `unsubscribe_event`, `frame_index`, `rng_next_u64`                                                                   | Exposes structured logging, plain-data `EventBus` marshaling, frame index, and `RNGHub`.                                                           |
| `EngineServices` | `instance_storage`, `read_input`, `draw_2d`, `register_system`, `submit_hud`, `render`, `audio`, `vfs`, `ui`                                                                                           | Optional versioned sub-tables for per-activation storage, input, 2D/3D rendering, audio, VFS, UI, and system scheduling.                           |
| `GameModuleApi`  | `abi_version`, `struct_size`, `state_schema_version`, `flags`, `game_id`, `game_version`, `on_load`, `on_quiesce`, `on_unload`, `on_tick`, `on_render_extract`, `serialize_state`, `deserialize_state` | Owns internal simulation state; splits simulation tick from interpolated render extraction and transfers versioned binary state across hot reload. |

## Hot-reload lifecycle

`GameHost` ([`engine/sim/game_host.hpp`](../../engine/sim/game_host.hpp), [`engine/sim/module/game_host.cpp`](../../engine/sim/module/game_host.cpp)) performs live shared-library hot reload without dangling vtables, stale signal pointers, or leaked mappings.

```mermaid
sequenceDiagram
    participant Host as Host Loop
    participant GH as GameHost
    participant Old as Game Module (Gen N)
    participant World as SimRuntime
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
2. **Unload notification:** Calls `on_unload(&m_services, is_reload)`. For example, [`games/bof3/bridge/host/decomp_module_host.cpp`](../../games/bof3/bridge/host/decomp_module_host.cpp) shuts down the PSX kernel, detaches the disc, clears field scene and ordering-table hooks, resets the Luau host and localization bridge, and releases `VideoBridge` in `DecompGameHost::Shutdown`.
3. **Subscription and storage teardown:** Clears all plain-data event subscriptions (`m_pod_event_subs`) and frees per-activation `m_instance` storage so no module code pointers remain.
4. **System teardown:** All `StrID` entries in `m_registered_systems` are removed from `PhaseScheduler`.
5. **Unmap verification:** `DynLib::Close()` invokes `dlclose()` / `FreeLibrary()` and checks `!GameHost::IsLibraryMapped(old_shadow)`. Reload fails fast if a stray reference pins the old shared library in memory.
6. **Shadow load, restore, and rollback:** The new binary is copied into the process-private shadow directory, loaded, ABI-verified, initialized via `on_load(&m_services, true)`, and restored via `deserialize_state(&m_services, &view)`. If any step fails, `GameHost` rolls back to the preserved previous shadow file (including same-path overwrites).

**Verification:** [`engine/sim/tests/module_hot_reload_test.cpp`](../../engine/sim/tests/module_hot_reload_test.cpp) verifies `test_module_v1` to `test_module_v2` state handover across 64 entities, event teardown, bad-ABI and corrupt-file same-path rollback, recovery, and unmap verification.

## Cross-platform dynamic libraries (`.dll` / `.so` / `.dylib`)

Platform loader calls stay isolated inside [`engine/platform/dynlib.hpp`](../../engine/platform/dynlib.hpp), [`engine/platform/posix/dynlib.cpp`](../../engine/platform/posix/dynlib.cpp), [`engine/platform/linux/dynlib.cpp`](../../engine/platform/linux/dynlib.cpp), [`engine/platform/macos/dynlib.cpp`](../../engine/platform/macos/dynlib.cpp), and [`engine/platform/win32/dynlib.cpp`](../../engine/platform/win32/dynlib.cpp). Public headers never include `<dlfcn.h>`, `<link.h>`, or `<windows.h>`.

| Platform | Extension | Load / unload API                      | Private shadow copy                                    | Unmap verification                                                            | Link / compiler guard                                                         |
| -------- | --------- | -------------------------------------- | ------------------------------------------------------ | ----------------------------------------------------------------------------- | ----------------------------------------------------------------------------- |
| Linux    | `.so`     | `dlopen(path, RTLD_NOW \| RTLD_LOCAL)` | `mkdtemp("engine_hotreload_XXXXXX")` + `0700` perms    | `dl_iterate_phdr()` substring scan (`engine/platform/linux/dynlib.cpp`)       | `-fno-gnu-unique` via `cmake/Targets.cmake` and `games/bof3/*/CMakeLists.txt` |
| macOS    | `.dylib`  | `dlopen(path, RTLD_NOW \| RTLD_LOCAL)` | `mkdtemp("engine_hotreload_XXXXXX")` + `0700` perms    | Baseline returns `false`; target adds `_dyld_get_image_name`                  | `CMAKE_BUILD_RPATH_USE_ORIGIN=ON`, `RTLD_LOCAL`                               |
| Windows  | `.dll`    | `LoadLibraryW` (UTF-8 to UTF-16)       | Process-PID + atomic seq temp dir; frees source `.dll` | `GetModuleHandleW(wide_path) != nullptr` (`engine/platform/win32/dynlib.cpp`) | Explicit DLL export/import attributes                                         |

- **Why shadow copies are mandatory:** On Windows, `LoadLibraryW` locks the mapped `.dll` (and `.pdb`), blocking rebuilds while the game runs. On POSIX, overwriting an active `.so`/`.dylib` in place risks `SIGBUS` or `dlopen` returning the cached handle for an identical path. Copying to `<private_dir>/<stem>_shadow_g<gen>_<seq><ext>` guarantees a fresh inode/path every generation.
- **Why `-fno-gnu-unique` is mandatory on Linux:** GCC can emit `STB_GNU_UNIQUE` for template static variables inside shared libraries, which prevents `dlclose()` from ever unmapping the library. [`cmake/Targets.cmake`](../../cmake/Targets.cmake) and the game targets (`bof3_codecs`, `bof3_schema`, `bof3_importer`, `bof3_gameplay`, `bof3_systems`, `bof3_psx_runtime`, `bof3_psx_gpu`, `bof3_decomp_bridge`, `bof3_game`) pass `-fno-gnu-unique` so `dlclose()` reliably drops the reference count to zero.

### Module selection and state

Native hosts use `GameHost::LoadDynamic` with the requested module. The campaign uses `game`.
The direct authoring session uses `game_modern`. Both export `engine_game_module_get_api`. The
[WebAssembly host](../../hosts/web/main.cpp) binds the campaign with `GameHost::LoadStatic` at
link time. It uses the same service checks for optional callbacks. See the [module selection
examples](modern-4plane-and-pbr.md#select-the-game-module).

A campaign snapshot contains suspended native execution state. Loading it requires the same
compatible linked image. The [snapshot codec](../../games/bof3/bridge/state/snapshot_codec.cpp)
checks the image identity, relative callback positions, pointer width, state regions and image
count before loading payloads. The [address space adapter](../../games/bof3/runtime/compat/bus/address_space.cpp)
uses the ELF build ID, Mach-O UUID or PE timestamp and checksum when available, plus the mapped
extent and module-relative anchor. A path change or address randomization alone leaves these
values stable. Platforms without a native image rely on the structural checks. This is a
compatibility check. Treat snapshots as trusted local inputs.

Keep persistent progress in the user's memory card when changing campaign builds. Raw campaign
snapshots from the previous fingerprint format cannot resume in this build. The direct session
uses a separate versioned `OBM3` codec for simulation state. It restores field and battle
continuations, reuses the loaded catalog and prepares any new area assets before switching scenes.

## Memory arenas and cross-boundary ownership

General-purpose `malloc`/`new` is disallowed in steady-state simulation and render loops (verified by [`engine/client/tests/zero_frame_alloc_test.cpp`](../../engine/client/tests/zero_frame_alloc_test.cpp) and `host_headless --verify-zero-alloc`). Memory is organized by lifetime in [`engine/core/memory/arena.hpp`](../../engine/core/memory/arena.hpp) and [`engine/core/memory/context.hpp`](../../engine/core/memory/context.hpp):

| Type                                    | Lifetime / reset scope                  | Backing mechanism                                                           | Primary users                                        |
| --------------------------------------- | --------------------------------------- | --------------------------------------------------------------------------- | ---------------------------------------------------- |
| `Arena` (`VirtualArena`)                | Process or subsystem permanent / rewind | Virtual address reservation on native hosts, heap allocation on WebAssembly | `StringInterner`, permanent tables, `std::pmr`       |
| `ArenaTemp` (`AcquireScratch`)          | Function scope (RAII mark/rewind)       | Two thread-local scratch arenas                                             | Parsers, temporary path/string builds, query sorting |
| `FrameArena` (`SimRuntime::FrameArena`) | Single tick/frame (double-buffered)     | Two equally sized arenas                                                    | Per-frame render lists, transient commands           |
| `AreaArena` (`SimRuntime::SceneArena`)  | Area / map / scene load to unload reset | One arena with optional decommit on reset                                   | Field geometry, area scripts, encounter scratch      |
| `SlotMap<T>`                            | Explicit entity/resource lifecycle      | Contiguous slot array + freelist returning 64-bit generational handles      | RHI resources, handle-addressed game objects         |
| `core::HeapAlloc` / `core::HeapFree`    | Unbounded or long-lived dynamic storage | Aligned engine heap (`system` or `mimalloc` via `ENGINE_ALLOCATOR`)         | Cross-module buffers, growable containers            |

On 64-bit native builds, `-DENGINE_SIM_ARENA_SCALE=N` scales each simulation runtime's two 16 MiB frame buffers and one 32 MiB scene arena. The default of 2 reserves 128 MiB of address space per runtime. Values 1 through 4 reserve 64 through 256 MiB. Pages commit on demand. Requests exceeding the remaining space return null through the module services.

The multiplier stays at 1 on 32-bit native hosts (4 MiB per frame buffer and 8 MiB per scene) and WebAssembly (1 MiB per frame buffer and 4 MiB per scene). WebAssembly [allocates the entire reservation](../../engine/platform/emscripten/vm.cpp) in linear memory.

### Arena ownership and lifetime

- An `Arena` reserves address space once with [mmap](../../engine/platform/posix/vm.cpp) or [VirtualAlloc](../../engine/platform/win32/vm.cpp). Committing another page keeps earlier pointers valid.
- `ArenaTemp` rewinds the exact arena that issued its mark. Resetting or moving an arena invalidates its marks. Scratch leases must be acquired, used, and released on the same thread.
- ASan builds poison unused and rewound storage. Destroy objects that use an arena before resetting it. Typed arena helpers only accept trivially destructible types.
- For C++23 PMR containers, `ArenaResource` ([`arena_resource.hpp`](../../engine/core/memory/arena_resource.hpp)) binds an `Arena` to `std::pmr::memory_resource`.
- Objects allocated in one module and freed in another must use `services->heap_alloc` and `services->heap_free` to keep both sides on the same heap.

## Per-instance simulation state

Simulation state is isolated per runtime instance without global registries or shared mutable singletons:

1. **Generational handle storage:** Game domains use `core::memory::SlotMap` ([`engine/core/memory/slot_map.hpp`](../../engine/core/memory/slot_map.hpp)) with generational 64-bit `SlotHandle` IDs, contiguous storage, and per-instance `ModBag` extension storage.
2. **Single runtime instance, zero global registries:** `SimRuntime` ([`engine/sim/runtime.hpp`](../../engine/sim/runtime.hpp)) owns `EventBus`, `core::MemoryContext`, `ModSaveStore`, `RulePipelineRegistry`, `PhaseScheduler`, `HostBridge`, and optional `PhysicsWorld`. Multiple independent `SimRuntime` instances can coexist in the same process (parallel tests, headless servers).
3. **Explicit per-runtime contracts:** Runtime services and callbacks flow through `SimRuntime` and `EngineServices`, never process-wide globals. Verified by [`engine_contract_test.cpp`](../../engine/sim/tests/engine_contract_test.cpp).
4. **No mutable file-scope globals in game modules:** All module runtime state lives inside the per-activation `instance_storage` block allocated by `GameHost` and destroyed in `on_unload`.
5. **BOF3 module state:** The BOF3 module ([`games/bof3/bridge/host/game_module.cpp`](../../games/bof3/bridge/host/game_module.cpp), [`games/bof3/bridge/host/decomp_module_host.cpp`](../../games/bof3/bridge/host/decomp_module_host.cpp)) owns a single `sim::SimRuntime`, `LuauHost`, `LocalizationCatalog`, `VideoBridge`, and PSX compatibility runtime using scalar types from [`types.hpp`](../../games/bof3/assets/schema/types.hpp) and live telemetry from [`native_runtime.hpp`](../../games/bof3/bridge/state/native_runtime.hpp), serializing build-fingerprinted snapshots via [`snapshot.h`](../../games/bof3/runtime/compat/state/snapshot.h) across `GameHost::ReloadDynamic()`.
