# Subsystem Architecture & Dependency Rules

OpenBOF is organized as a strict directed acyclic graph of game-agnostic engine libraries, a public C/C++23 SDK, thin host executables, and dynamically loaded game modules. Every layer boundary is enforced in CI by CMake target visibility, `all_verify_interface_header_sets`, [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake), and [`rules/ast-grep/`](../../rules/ast-grep/).

## Layer Dependency Graph

```mermaid
flowchart TD
    FBase["foundation::base"] --> FIO["foundation::io"]
    FIO --> FHost["foundation::host"]
    FBase --> Core["engine::core (SHARED)"]
    FIO --> Core
    Core --> Sim["engine::sim (SHARED)"]
    Core --> RHI["engine::rhi (null | sdl_gpu | bgfx)"]
    Core --> Slang["engine::slang"]
    RHI --> Client["engine::client (STATIC)"]
    Slang --> Client
    Sim --> Client
    Core --> Client

    Sim --> SdkApi["openbof3::sdk_api (INTERFACE)"]
    Core --> SdkApi
    FBase --> SdkApi
    SdkApi --> SdkPack["openbof3::sdk_pack"]
    FIO --> SdkPack
    SdkApi --> SdkModding["openbof3::sdk_modding"]
    SdkPack --> SdkModding
    SdkApi --> SdkClient["openbof3::sdk_client"]
    Client --> SdkClient

    Client --> HostClient["openbof3_client (bin/openbof)"]
    FHost --> HostClient
    Sim --> HostHeadless["openbof3_headless"]
    RHI --> HostHeadless
    FHost --> HostHeadless

    SdkApi --> Sandbox["libsandbox_game (.so/.dll/.dylib)"]
    SdkApi --> Bof3Slice["bof3::slice (STATIC)"]
    SdkPack --> Bof3Slice
    SdkModding --> Bof3Slice
    Bof3Compat["bof3::compat headers"] --> Bof3Legacy
    Bof3Slice --> Bof3Legacy
    SdkApi --> Bof3Game["game.so"]
    SdkModding --> Bof3Game
    Machine["private campaign provider"] --> Session["game_session.so"]
    HostClient -. "content adapter" .-> Session

    SdkContent["sdk/content (retail/loc/data)"] --> Bof3Legacy["game_legacy.{dll,so,dylib} (optional adapter)"]
    HostClient -. "dlopen (C ABI)" .-> Bof3Game
    HostClient -. "dlopen (optional)" .-> Bof3Legacy
    HostHeadless -. "dlopen (C ABI)" .-> Sandbox
    HostHeadless -. "dlopen (C ABI)" .-> Bof3Game
```

## Namespace & Swappable-Boundary Table

OpenBOF follows a strict 2-level namespace and link-time seam discipline (`engine::<subsys>`, `sdk::<subsys>`, `bof3::*` strictly inside `games/bof3/`). Single-active subsystems use a narrow caller-agnostic header contract with opaque handles/POD structs + a single swappable `.cpp` backend (all third-party headers strictly hidden in `.cpp`), including the link-time multi-backend RHI seam (`engine::rhi`: `null` | `sdl_gpu` | `bgfx`). The engine ↔ game DLL boundary is a pure-C ABI (`EngineApi` ↔ `GameApi` for shared-registry modules, and flat C `EngineServices` ↔ `GameModuleApi` for self-contained modules).

| Namespace         | Public Header Contract                                                                                                                                            | Isolated Backend (`.cpp` only)                                                                                                                            | CMake Seam / Toggle                                                                  |
| ----------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------ |
| `engine::core`    | `engine/core/{types,strings,arena,tlsf_pool,log,profile,jobs,clock,rng,dynlib,crash_report}.hpp`                                                                  | `spdlog` (logging), `mimalloc` (allocator), optional Tracy                                                                                                | `find_package(spdlog)`, `ENABLE_TRACY`                                               |
| `engine::vfs`     | `engine/core/vfs.hpp` (`AsyncVfs`, `IFileWatcher`, Zstd)                                                                                                          | `foundation::io::vfs` + `libzstd` (`engine/core/src/vfs.cpp`); ZIP/PK4 via `foundation::host` + `PhysFS`                                                  | `find_package(PhysFS)`, `libzstd`                                                    |
| `engine::rhi`     | `engine/rhi/rhi.hpp` (opaque handles, zero GPU/window headers)                                                                                                    | `rhi_null.cpp` or `rhi_bgfx.cpp` or `rhi_sdl_gpu.cpp` (SDL3 `SDL_GPU`)                                                                                    | `ENGINE_RHI_BACKEND=null\|sdl_gpu\|bgfx`                                             |
| `engine::audio`   | `engine/client/audio.hpp` (`AudioEngine`, `AudioClip`, C-ABI `AudioSynthNode`)                                                                                    | System `miniaudio` + `vorbisfile`/`opusfile` + `SDL_AudioStream`                                                                                          | `pkg-config miniaudio`, `sdl3`                                                       |
| `engine::media`   | `engine/core/format_adapters.hpp` (`IMovieSource`, `open_movie`, image/KTX2/glTF adapters)                                                                        | **Wuffs** (`wuffs-v0.4.c`) PNG/JPEG/BMP/GIF/TGA/WebP/QOI + guarded `stb_image` exotic fallback; vendored `cgltf`; built-in KTX2; `dav1d` + `libopus` WebM | `cmake/wuffs.cmake`, `cmake/stb.cmake`, `cmake/cgltf.cmake`, `pkg-config dav1d opus` |
| `engine::physics` | `engine/sim/physics.hpp` (`PhysicsWorld`, `Heightfield`, `CharacterBody`, `RigidBodyDesc`, `raycast`, `overlap_aabb`)                                             | Vendored **Box3D** (Erin Catto, C17 MIT) in `physics.cpp` with deterministic fallback                                                                     | `cmake/box3d.cmake`, `ENABLE_BOX3D=ON\|OFF`                                          |
| `engine::nav`     | `engine/sim/nav.hpp` (`NavMesh`, `NavMeshConfig`, `find_path`, `find_nearest_point`)                                                                              | System **Recast & Detour** (`recastnavigation`) in `nav.cpp` with fallback                                                                                | `cmake/recast.cmake`, `ENABLE_RECAST=ON\|OFF`                                        |
| `engine::anim`    | `engine/sim/anim.hpp` (`SkeletonDesc`, `AnimClip`, `PoseBuffer`, `sample_clip`, `blend_poses`, `compute_model_matrices`)                                          | Built-in deterministic TRS/SLERP sampler and hierarchy solver in `anim.cpp`                                                                               | Built-in                                                                             |
| `engine::sim`     | `engine/sim/{world,components,hierarchy,relations,reflection,prefab,scheduler,events,event_bus,game_api_abi,game_host,host_bridge,luau_host,snapshot,rewind}.hpp` | EnTT `v4.0.0`, Luau `0.750`, LZ4                                                                                                                          | `cmake/entt.cmake`, `cmake/luau.cmake`                                               |
| `engine::client`  | `engine/client/{frame_graph,interpolation,platform,ui,advanced_render,crash_share}.hpp`                                                                           | SDL3, HarfBuzz, FreeType                                                                                                                                  | `pkg-config sdl3 harfbuzz freetype2`                                                 |
| `sdk::*`          | `sdk/include/openbof3/sdk/*`, `sdk/pack/`, `sdk/modding/`, `sdk/content/`                                                                                         | Pure-C `GameApi` / `EngineServices` ABI + TOML/mod loaders                                                                                                | `openbof3::sdk`                                                                      |
| `bof3::*`         | Strictly inside `games/bof3/` (`game.so` + optional `game_legacy.{dll,so,dylib}`)                                                                                 | Dynamic game module loaded via `dlopen` (zero SDL3 linkage)                                                                                               | `ENGINE_STATIC_GAME=OFF\|ON`                                                         |

## Engine Subsystems

### `engine/foundation` & `engine/core`

Foundational types, virtual filesystems, memory arenas, threading, and format decoding. Zero SDL3, GPU, or windowing dependencies.

| Component                  | Files                                                                                                                                                                                                                                                      | Responsibility                                                                                                                                                                  |
| -------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Portable base & VFS mounts | `engine/foundation/include/foundation/{base,io,host}/`                                                                                                                                                                                                     | Fixed-width types, FNV-1a 64-bit hash, versioned pack graph, virtual mounts (memory, dir, ZIP/PK4).                                                                             |
| 5-tier arenas & TLSF       | [`arena.hpp`](../../engine/core/include/engine/core/arena.hpp), [`tlsf_pool.hpp`](../../engine/core/include/engine/core/tlsf_pool.hpp)                                                                                                                     | `VirtualArena`, `ScratchGuard`, `FrameArena`, `AreaArena`, `PoolArena<T>`, `engine_alloc`, `TlsfPool`                                                                           |
| 4-tier UTF-8 strings       | [`strings.hpp`](../../engine/core/include/engine/core/strings.hpp)                                                                                                                                                                                         | `StrId` (8 B FNV-1a), `StrView`/`ZStrView`, `SmallStr<N>`/`ArenaStr`/`Str`, `TextId`, `StringInterner`                                                                          |
| Jobs, clock, RNG, dynlib   | [`jobs.hpp`](../../engine/core/include/engine/core/jobs.hpp), [`clock.hpp`](../../engine/core/include/engine/core/clock.hpp), [`rng.hpp`](../../engine/core/include/engine/core/rng.hpp), [`dynlib.hpp`](../../engine/core/include/engine/core/dynlib.hpp) | Lock-free worker pool, monotonic clock, deterministic `RngHub`, cross-platform `DynLib`.                                                                                        |
| Format adapters            | [`format_adapters.hpp`](../../engine/core/include/engine/core/format_adapters.hpp)                                                                                                                                                                         | Standard decoders: PNG/JPEG/BMP/GIF/TGA/WebP/QOI (`wuffs` + guarded `stb_image` exotic fallback), KTX2, glTF 2.0 (`cgltf`), WebM AV1+Opus (`dav1d` + `libopus`), TOML/JSON/CSV. |

### `rhi` & Client Rendering (`engine/rhi`, `engine/slang`, `engine/client`)

- [The RHI](../../engine/rhi/include/engine/rhi/rhi.hpp) selects one backend at link time with `ENGINE_RHI_BACKEND`. Use `null` for headless tests, `sdl_gpu` for SDL3 or `bgfx` for the optional Vulkan path. Public handles carry an index and generation. Device pools own native resources. Window pointers stay opaque.
- Query `Device::capabilities()` before preparing a draw. All three support 16-bit and 32-bit indices, instancing, scissor rectangles and single-channel R8 masks. A buffer offset counts bytes, `first_index` counts indices and `vertex_offset` counts vertices. The [shared checks](../../engine/rhi/src/draw.hpp) validate buffer ranges. Callers must also ensure the index values address valid vertices. Use a nonnegative vertex offset for bgfx and one color attachment for portable draws.
- Each shader stage supports four uniform slots. Use up to 64 bytes per slot for portability. The [Vulkan readback tests](../../engine/rhi/tests/gpu_render_test.cpp) show the same transform and tint in two slots per stage. SDL_GPU binds separate uniform blocks. The bgfx shader packs each stage into one block at 64-byte intervals. Check the return values of binding and indexed draw commands before submitting more work.
- **Shader & PSO seam (`engine/slang/`):** Compiles/validates shaders and pairs with `Device::compute_pso_key` / `load_pso_cache` / `export_pso_cache`.
- **Client presentation (`engine/client/`):** [`frame_graph.hpp`](../../engine/client/include/engine/client/frame_graph.hpp) (pass scheduling & barrier derivation), [`interpolation.hpp`](../../engine/client/include/engine/client/interpolation.hpp) (60 Hz sim → 120+ Hz display interpolation), [`advanced_render.hpp`](../../engine/client/include/engine/client/advanced_render.hpp), [`ui.hpp`](../../engine/client/include/engine/client/ui.hpp) (Flexbox layout + 13-language HarfBuzz/FreeType text shaping), and [`platform.hpp`](../../engine/client/include/engine/client/platform.hpp) (SDL3 window + input).

### `audio` (`engine/client/include/engine/client/audio.hpp`)

- **Lock-free game ↔ RT boundary:** [`AudioEngine`](../../engine/client/include/engine/client/audio.hpp) accepts `play_clip`, `set_listener`, `attach_synth_node`, and `detach_synth_node` on the game thread and pushes `AudioCommand` structs into a power-of-two `SpscRingBuffer<AudioCommand, 1024>` (64-byte cache-line aligned acquire/release atomics, TSan-clean).
- **Real-time callback contract:** `render_audio_frames()` executes with **zero heap allocations, zero mutexes, and zero syscalls**.
- **Decoding, DSP & SIMD:** `decode_audio_memory()` decodes WAV/FLAC/OGG/MP3 via `miniaudio` into float32 PCM; `mix_add_stereo_simd()` uses Google Highway `HWY_DYNAMIC_DISPATCH` (AVX3/AVX2/NEON/Scalar); custom DSP plugins bind through the pure-C `AudioSynthNode` ABI (`ENGINE_AUDIO_SYNTH_ABI_VERSION == 1`). Output rides `SDL_AudioStream` (safe under `SDL_AUDIO_DRIVER=dummy`).

### `vfs` (`engine/foundation/io`, `engine/core/vfs.hpp`, `engine/core/asset_store.hpp`)

- **Layered mounts:** [`AsyncVfs`](../../engine/core/include/engine/core/vfs.hpp) wraps `foundation::io::vfs` so every `read_async()` and bounded-chunk `stream_async()` runs strictly on `JobSystem` worker threads.
- **Deterministic provenance:** `AsyncVfs::resolve_provenance(virtual_path)` returns the highest-priority `pack_id` that owns any path (loose dev folder > mods in topological order > DLC > base pack).
- **Compression & hot-reload:** Built-in Zstd helpers (`zstd_compress` / `zstd_decompress` with a `256 MiB` default zip-bomb safety cap), OS-agnostic `IFileWatcher`, and [`AssetStore`](../../engine/core/include/engine/core/asset_store.hpp) (uncapped deduplicating ref-counted residency cache with `invalidate(asset_id)` for live asset reload).

### `logging` & Diagnostics

- **Structured logging ([`engine/core/include/engine/core/log.hpp`](../../engine/core/include/engine/core/log.hpp)):** Per-channel, thread-safe logging (`LogChannel`, `LogLevel`, `LogRecord`, `apply_log_filter`, `log_emit`, `set_log_file`, `set_structured_log_sink`) with a lock-free fast path on filtered messages and zero heap allocations for lines `<= 512 B`. Exposed across the flat C module ABI via `EngineServices::log_write` and `EngineServices::log_should_emit`, and wired to Luau `log.*` (`LogChannel::Mods`).
- **CLI log controls ([`engine/hosts/client/main.cpp`](../../engine/hosts/client/main.cpp)):** `-v/--verbose`, `-q/--quiet`, `--log-level (error|warn|info|debug|trace or channel=level)`, and `--log-file PATH`.
- **Privacy-safe crash/diagnostic bundler ([`engine/core/include/engine/core/crash_report.hpp`](../../engine/core/include/engine/core/crash_report.hpp)):** `sanitize_crash_text()` scrubs user home paths and caller-supplied `private_roots`/`sensitive_tokens`; `create_crash_bundle()` emits `<bundle_id>.share.zip` + `<bundle_id>.ISSUE.md` with strict attachment allowlisting (never bundles saves or retail binaries) and last-5 retention pruning.

### `physics` (`engine::physics` — [`physics.hpp`](../../engine/sim/include/engine/sim/physics.hpp))

- **Caller-agnostic 3D physics seam:** Exposes `PhysicsWorld`, `Heightfield`, `Aabb`, `CharacterBody`, `RigidBodyDesc` (static/kinematic/dynamic spheres, capsules, boxes), `raycast()`, `overlap_aabb()`, and bit-exact `snapshot()` / `restore()`.
- **Box3D backend (`third_party/box3d`, MIT C17):** Erin Catto's Box3D handles 3D rigid bodies, heightfield collision shapes, BVH raycasts, and AABB overlap queries. `<box3d/box3d.h>` is isolated strictly inside [`engine/sim/src/physics.cpp`](../../engine/sim/src/physics.cpp) via Pimpl, configured by [`cmake/box3d.cmake`](../../cmake/box3d.cmake) (`ENABLE_BOX3D=ON` by default, with a built-in deterministic fallback when `ENABLE_BOX3D=OFF`).

### `events` & Scheduling (`engine/sim`)

Three-tier event model in [`engine/sim/include/engine/sim/events.hpp`](../../engine/sim/include/engine/sim/events.hpp) driven by [`PhaseScheduler`](../../engine/sim/include/engine/sim/scheduler.hpp):

1. **Tier 1 — Deferred `EventQueue` + `EventBus` (`entt::dispatcher`):** Double-buffered typed channels (`write_buf` / `read_buf`) paired with [`EventBus`](../../engine/sim/include/engine/sim/event_bus.hpp) wrapping `EventQueue::dispatcher()`. `EventQueue::flush()` swaps buffers first, so re-entrant enqueues always defer to the next phase barrier; `EventBus` also delivers immediate lifecycle notifications (`FrameBeginEvent`, `FrameEndEvent`, `RenderExtractEvent`, `SceneResetEvent`, `GameModuleLoadedEvent`, `GameModuleUnloadingEvent`, `ScriptReloadedEvent`, `PodBoundaryEvent`).
2. **Tier 2 — `RulePipeline<Ctx>` + `RulePipelineRegistry`:** Synchronous priority-ordered pipelines (`RuleStage::Before` → `Resolve` → `After`), sorted deterministically by `(stage, priority, StrId)`. Any `Before`/`Resolve` rule can mutate `Ctx` or set `cancelled = true` (skipping remaining `Before`/`Resolve` rules while still running `After` observers).
3. **Tier 3 — `ConnectionGroup`:** Owns `entt::scoped_connection` handles so subsystem or game-DSO unload disconnects every observer in one call.

**Fixed simulation phase order (`SimWorld::tick(dt)`):**

```text
PreSim -> [flush] -> Input -> [flush] -> Sim -> [flush] -> Rules -> [flush] -> Physics -> [flush] -> PostSim -> [flush] -> RenderPrep -> [flush]
```

Systems can be disabled, enabled, replaced, or wrapped by `StrId` (`PhaseScheduler::disable_system`, `replace_system`, `wrap_system`). Within parallelizable stages, `PhaseScheduler::execute_organizer_waves()` partitions an `entt::organizer` graph into topological waves on `JobSystem`.

### `scripting` (`engine/sim/include/engine/sim/luau_host.hpp`)

Sandboxed Luau `0.750` host (`LuauHost`) embedded in `libengine_sim`:

- **Quotas:** Custom allocator enforces `max_memory_bytes = 64 MiB`; interrupt callback aborts runaway scripts after `max_interrupt_ticks = 200,000`. `require` blocks absolute paths, `..`, and drive prefixes.
- **Bridges:** Zero-alloc ECS/reflection bridge (`ecs.*`, `data.*`, `events.*`, `rules.*`, `systems.*`, `saves.*`, `ui.*`), Factorio two-stage loader (`run_stage1_data`, `run_stage2_control`), `< 5 ms` live `reload_mod()`, and strict `.d.luau` generation (`emit_dts`, baseline checked into [`sdk/luau/openbof3.d.luau`](../../sdk/luau/openbof3.d.luau)).

## BOF3 Game Subsystems (`games/bof3/`)

[`games/bof3/CMakeLists.txt`](../../games/bof3/CMakeLists.txt) builds two `GameApi` module entries depending on configuration (see [`client.md`](client.md) and [`full-transparent-port.md`](../plans/full-transparent-port.md)):

- **Campaign module ([`games/bof3/src/game.cpp`](../../games/bof3/src/game.cpp), default when `BOF3_BUILD_CAMPAIGN` or `BOF3_SESSION_LIBRARY` is enabled):** Owns typed BOF3 domain resources (`InputRepeat`, `TitleSequence`, `MenuLabels`, `FieldControls`, `BattleParty`, `WhelpScene`, `CedarScene`, etc.) and `FieldParty` (`FieldActor` / `FieldMotion` POD components) inside `SimWorld::registry()`, loads validated data mods through [`sys/campaign_data.cpp`](../../games/bof3/src/sys/campaign_data.cpp) (`TwoStageModLoader` + `PrototypeRegistry`), and bridges ticks/PCM through `game_session.so`.
- **Native comparison module ([`games/bof3/src/native_game.cpp`](../../games/bof3/src/native_game.cpp), used by `make run-legacy` via `bof3_legacy` or by `bof3_game` when campaign build is `OFF`):** Calls `bof3::Runtime` from `bof3::slice` for the standalone 5-mode menu and Dauna Mine camera path.

| Subsystem         | Core Files                                                                                                                                                                                                                                                                                                                                                  | Responsibility                                                                                                                                                          |
| ----------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Campaign Entry    | [`game.cpp`](../../games/bof3/src/game.cpp), [`sys/campaign_data.hpp`](../../games/bof3/src/sys/campaign_data.hpp), [`sys/field_motion.hpp`](../../games/bof3/src/sys/field_motion.hpp), [`include/bof3/session.hpp`](../../games/bof3/include/bof3/session.hpp), [`include/bof3/session_controls.hpp`](../../games/bof3/include/bof3/session_controls.hpp) | C ABI campaign entry, 24 typed `registry.ctx()` domain resources + `InputRepeat`/`FieldParty`/`PlaybackStream`, `FieldActor`/`FieldMotion` components, data mod loader. |
| Comparison Entry  | [`native_game.cpp`](../../games/bof3/src/native_game.cpp), [`runtime.hpp`](../../games/bof3/src/runtime.hpp), [`runtime.cpp`](../../games/bof3/src/runtime.cpp)                                                                                                                                                                                             | C ABI comparison entry, zero-global `Runtime` 5-mode state machine in `registry.ctx()`, hot-reload handover.                                                            |
| `sys`             | [`sys/input.hpp`](../../games/bof3/src/sys/input.hpp), [`sys/flags.hpp`](../../games/bof3/src/sys/flags.hpp), [`sys/fade.hpp`](../../games/bof3/src/sys/fade.hpp)                                                                                                                                                                                           | Retail 12/3 `INPUT_GetRepeatedButtons`, uncapped `FlagStore`, `Game_Fade*` screen fades.                                                                                |
| `title` & `menu`  | [`title/title_screen.hpp`](../../games/bof3/src/title/title_screen.hpp), [`menu/start_screen.hpp`](../../games/bof3/src/menu/start_screen.hpp), [`menu/name_entry.hpp`](../../games/bof3/src/menu/name_entry.hpp), [`menu/config_window.hpp`](../../games/bof3/src/menu/config_window.hpp)                                                                  | Native comparison Title mural/logo, Start menu, 7×12 Name Entry, Config window; migrated domain logic in `include/bof3/`.                                               |
| `camera` & `area` | [`camera/camera.hpp`](../../games/bof3/src/camera/camera.hpp), [`area/area_renderer.hpp`](../../games/bof3/src/area/area_renderer.hpp), [`field_triggers.hpp`](../../games/bof3/include/bof3/field_triggers.hpp)                                                                                                                                            | PsyQ `RotMatrix` perspective camera, depth-buffered 3D terrain & `AreaModel` renderer, walk/trigger rules.                                                              |
| `ui`              | [`ui/canvas.hpp`](../../games/bof3/src/ui/canvas.hpp), [`ui_art.hpp`](../../games/bof3/include/bof3/ui_art.hpp)                                                                                                                                                                                                                                             | Retail `PsxCanvas` (`320×240`) 9-slice frames, tapestry backdrops, portraits, icons, gauges, and disc font.                                                             |
| Migrated Domains  | `games/bof3/include/bof3/*.hpp` (see [`full-transparent-port.md`](../plans/full-transparent-port.md))                                                                                                                                                                                                                                                       | Portable C++23 domain rules & state owned per world across input, menus, field, party, combat, saves, and world map.                                                    |
| Compat / Legacy   | `games/bof3/compat/`, `games/bof3/legacy/`                                                                                                                                                                                                                                                                                                                  | Verbatim C parity oracles (`bof3::compat`, test-only) and isolated disc importer DLL (`game_legacy.{dll,so,dylib}`).                                                    |

## Strict Dependency Rules (CI-Enforced)

Every rule below is checked automatically by `make lint` and `ctest -R openbof3_layer_hygiene`:

| Rule                                    | Enforced By                                                                                                                                       | Scope & Constraint                                                                                                                                                                             |
| --------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Zero game/retail leakage in engine      | [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake)                                                                            | `engine/` forbids BOF3/Capcom/PlayStation/PSX/PsyQ/retail/decomp/EMI tokens.                                                                                                                   |
| Zero lore in public SDK headers         | [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake)                                                                            | `sdk/include/` forbids BOF3 lore and character identifiers (`ryu`, `nina`, `zenny`, etc.).                                                                                                     |
| Strict SDL3 & GPU isolation             | [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake)                                                                            | SDL includes allowed ONLY in `engine/client/` and `engine/rhi/src/rhi_{sdl_gpu,bgfx}.cpp`; zero GPU/window headers in `engine/core/`, `engine/sim/`, `engine/hosts/headless/`.                 |
| No raw POSIX I/O in `engine/core`       | [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake)                                                                            | `<unistd.h>`, `<fcntl.h>`, `<dirent.h>`, `<sys/stat.h>` forbidden in `engine/core/` except `arena_vm_*.cpp`.                                                                                   |
| Retail codec quarantine                 | [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake)                                                                            | `content/retail/` includes allowed ONLY in `sdk/content/`, `games/bof3/legacy/`, and `sdk/cook/`.                                                                                              |
| Zero legacy/SDL in `game`               | [`games/bof3/CMakeLists.txt`](../../games/bof3/CMakeLists.txt)                                                                                    | `bof3_game` links `openbof3::sdk_api`, `foundation::host`, plus `openbof3::sdk_modding` (campaign) or `bof3::slice` (comparison); zero `bof3_legacy` (`game_legacy.{dll,so,dylib}`) or `SDL3`. |
| Zero hardcoded retail caps in C++       | [`rules/ast-grep/no-retail-caps-in-game-cpp.yml`](../../rules/ast-grep/no-retail-caps-in-game-cpp.yml)                                            | Classic caps (party 3, stats 999, level 99) live strictly in `games/bof3/packs/vanilla_caps/`.                                                                                                 |
| No `std::any` or node-based hot maps    | [`rules/ast-grep/no-std-any.yml`](../../rules/ast-grep/no-std-any.yml), [`hot-path-dense-maps.yml`](../../rules/ast-grep/hot-path-dense-maps.yml) | Use typed schemas / `ankerl::unordered_dense` on hot paths; never `std::any` or `std::unordered_map`.                                                                                          |
| Portable SIMD & header self-containment | [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake), [`CMakeLists.txt`](../../CMakeLists.txt)                                  | No `-march`/`-mtune`/`-mavx*` flags (Highway runtime dispatch); every public header compiles standalone via `all_verify_interface_header_sets`.                                                |
