# Subsystem architecture

The engine builds without a game. The C module SDK and the gameplay and video libraries also build independently. Choose the [C ABI](../../sdk/abi/README.md) for a module that owns its state. A module that directly uses the host's EnTT registry must link `openbof::sdk_api` and share the host's C++ layout.

## Layer dependency graph

Each arrow points from a CMake target to a first-party library it requires. Rounded nodes continue in another section. The diagrams omit a direct link when another visible path already reaches the same library. The command-line tool prints every direct link. A target with no outgoing edge in its own section has no first-party link dependency. The [configure check](../../cmake/CheckDependencyGraph.cmake) follows aliases, object libraries and both branches of conditional link expressions. It rejects unclassified production targets under `engine`, `sdk` and `games`, disallowed layer edges and cycles. The [include check](../../cmake/CheckLayerHygiene.cmake) separately protects portable headers and source files.

The diagrams show the `linux-game` configuration. They omit third-party libraries, tests, build ordering and runtime module loads. The graphical host opens `game.so` and `bof3_importer.so` dynamically.

Use `make graph` to refresh these diagrams. To inspect just the dependencies of one target, configure the desired preset and run the [graph tool](../../tools/dependencies.py).

```sh
cmake --preset linux-sdk
python3 tools/dependencies.py build/linux-sdk --target openbof_headless
```

### Module and folder boundaries

The tree follows a one-way dependency model: portable rules know nothing about the host, the simulation knows nothing about rendering clients, and game code reaches host services through narrow tables. This keeps a game rule reusable in a tool, a second game able to replace the campaign module, and a provider or renderer replaceable without rewriting gameplay.

| Folder / target                                                                                                                        | Responsibility                                                                                                                                                                                                                                                                                                                                                                                                                                                                                          | Dependency direction and ownership                                                                                                                                                                     |
| -------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `engine/base` (`engine_scalars`, `engine_paths`, `engine_primitives`, `engine_io`, `engine_archive`, `engine_platform`, `engine_base`) | Unified base layer: portable scalars (`core`), bounded byte/source helpers, virtual filesystem (`io`), archive readers, path conversions, host directory adapters (`platform`), 5-tier virtual arenas (`BasicArena<Storage>`, `SlotPool<T>`), `TLSFPool`, dynamic library shadow loading, clocks, jobs, logs, crash capture, `SHA256Hasher` (Wuffs), `IAchievementsHost`, `SaveArchive`, RNG, strings, and format decoders (`image`, `ktx2`, `gltf`, `webm`, `markdown` via `md4c`, `format_adapters`). | Lowest layer. No engine simulation, renderer, SDK, or game headers. Public headers remain the stable engine contract.                                                                                  |
| `engine/sim` (`sim`)                                                                                                                   | The authoritative world: `SimWorld` (segregated `ECSState`, `RuntimeServices`, `ExecutionState`), EnTT registry and context, snapshots, `ReplaySession` (`"OBRP"` v1), reflection, event bus/queue, phase scheduler, module lifecycle/hot reload, physics adapters, Luau hosts, and rule pipelines.                                                                                                                                                                                                     | Depends on `engine/base` and the SDK contract. Owns simulation state; never includes client, RHI, or game code.                                                                                        |
| `engine/rhi`, `engine/slang`                                                                                                           | Device-independent rendering interface and shader compilation. The `SDL_GPU` and `null` backends live behind the RHI contract in cohesive backend files/folders.                                                                                                                                                                                                                                                                                                                                        | Depends on `engine/base`. Backends own device resources and are selected by the client.                                                                                                                |
| `engine/client`                                                                                                                        | Window/input/audio platform seams, `SDL3/AVX2` runtime SIMD stereo mixing, `FrameGraph`, decoupled `60..240 Hz` interpolation, unified Hor+ `ViewportProjection`, `UITextureBank`, reactive TOML UI (`UIDocument`, `UIDataStore`, `UIViewState`), and HarfBuzz/FreeType shaping.                                                                                                                                                                                                                        | Depends on `engine/base`, `engine/sim`, RHI, and slang. Exposes UI/models to hosts without owning a game world.                                                                                        |
| `engine/hosts/client`, `engine/hosts/headless`                                                                                         | Composition roots. Graphical host (`Client` with segregated domain structs) owns SDL window, scheduling, media playback, `--dev-mode` (`DevInspector`, `DevConsole`, hot-reload), captures, and dynamic game loading. Headless owns pack hosting, standalone module runs, determinism checks, and CTest execution.                                                                                                                                                                                      | Depends on `engine/client`, `engine/sim`, `engine/base`, and product-agnostic SDK contracts.                                                                                                           |
| `sdk/abi`, `sdk/include`, `sdk/pack`, `sdk/modding`, `sdk/content`                                                                     | Versioned C ABI and public C++ headers, pack manifest resolution, staged package/mod loader, Luau bridge, prototype registry, and game-agnostic manifest/text contracts (`openbof::content`, `openbof::l10n`). `modding/src` mirrors its target split with `portable/data` (`sdk_modding_data`), `portable/package` (`sdk_modding_package`), `host` (`sdk_modding_host`), `registry` (hooks/triggers), `loader` (two-stage activation) and `runtime` (live options and Stage-1 bridges).                | Layers advance from contract -> pack/package -> host/runtime; portable package code cannot include host I/O, Luau or game headers. `sdk/content` has zero dependency on game-specific retail decoders. |
| `games/bof3/content/retail` (`bof3::retail`)                                                                                           | Game-specific retail PS1 format decoders grouped as `archive`, `audio`, `graphics`, `map`, `script`, `tables` and `video` around shared `wire` helpers, font sheet codec, mounted disc helpers, and the format `registry`.                                                                                                                                                                                                                                                                              | Isolated behind `games/bof3/content/retail/include/bof3/content/retail/`; consumed only by `games/bof3/importer/` and `sdk/ffi/src/`.                                                                  |
| `games/bof3/include/bof3` (`bof3::gameplay`)                                                                                           | Pure rules and value types: formulas, progression, movement, combat, dialogue AST/runner, inventory, party state, presentation-independent models.                                                                                                                                                                                                                                                                                                                                                      | Depends only on scalar aliases. No host, engine, RHI, provider or global mutable state. One policy owns one decision and accepts its context explicitly.                                               |
| `games/bof3/src`                                                                                                                       | Game runtime composition. `src/dialogue` owns dialogue playback; `src/save` owns save records; `src/battle`, `src/field`, `src/menu`, `src/area`, `src/title`, `src/ui`, `src/camera`, `src/story`, `src/fishing`, `src/fairy_village`, `src/audio`, and `src/scripting` own their domains; `src/world/` composes the per-world runtime.                                                                                                                                                                | Depends on `bof3::gameplay`, `bof3::story`, engine/sim table contracts, and `openbof::sdk_api`. `bof3_slice` composes all native subsystems and `bof3_game` exports the flat `GameModuleApi` module.   |
| `games/bof3/importer`                                                                                                                  | Optional retail disc, EMI, and memory-card importer (`bof3_importer`, `bof3::emi`).                                                                                                                                                                                                                                                                                                                                                                                                                     | Isolated from `engine/`, `sdk/`, and `bof3_game`; loaded dynamically by the interactive host.                                                                                                          |
| `games/bof3/packs`, `games/bof3/tools`, `tools`                                                                                        | Sample data packs and authoring/validation/replay/cook tools.                                                                                                                                                                                                                                                                                                                                                                                                                                           | Tools consume public SDK/gameplay contracts and published files. No tool becomes a runtime dependency of the engine or game module.                                                                    |

**Ownership rules.** A single component owns each mutable value. Per-world state belongs to the EnTT registry or its context; host services stay in the host; provider state stays behind the session adapter; mod state is published as a validated snapshot. Cross-boundary calls use explicit value types or narrow C/callback tables, not shared globals. A helper receives the state it mutates; a public umbrella keeps include paths stable while private implementation files stay small and named for their responsibility. Prefer extending an existing cohesive module over adding a pass-through wrapper; split only when a file/type has a distinct responsibility or an independently testable boundary. The [layer-hygiene check](../../cmake/CheckLayerHygiene.cmake), its [nested-folder fixtures](../../cmake/tests/layer_hygiene.cmake), and the [dependency-graph check](../../cmake/CheckDependencyGraph.cmake) enforce the direction. Every new module must name its owner and replacement seam in this table or its module guide.

Source trees follow the same domain ownership: `engine/base/src/{arena,memory,time,random,jobs,text,diagnostics,assets,io,archive,platform,dynlib,format,achievements}`, `engine/sim/src/{world,events,rules,module,script,snapshot,physics,anim}`, `engine/client/src/{platform,audio,render,ui,mod,diagnostics}`, `engine/rhi/src/{null,sdl_gpu,webgl2}`, `sdk/modding/src/{portable/data,portable/package,host,registry,loader,runtime}`, and `games/bof3/content/retail/src/{archive,audio,graphics,map,script,tables,video,wire}`. A new file belongs in the owning domain folder; keep portable headers in the module's `include/` tree and retail decoding code under `games/bof3/content/retail/` or `games/bof3/importer/`.

<!-- dependencies -->

### Engine and hosts

```mermaid
flowchart LR
    engine_archive --> engine_io
    engine_client --> engine_platform
    engine_client --> engine_platform_host
    engine_client --> engine_rhi
    engine_client --> engine_sim
    engine_client --> engine_slang
    engine_core --> engine_io
    engine_core --> engine_math
    engine_core --> engine_paths
    engine_io --> engine_primitives
    engine_math --> engine_scalars
    engine_modding --> engine_sim
    engine_paths
    engine_platform --> engine_archive
    engine_platform --> engine_paths
    engine_platform_host --> engine_core
    engine_primitives --> engine_scalars
    engine_rhi --> engine_core
    engine_rhi_null --> engine_rhi_null_objects
    engine_rhi_null_objects --> engine_core
    engine_scalars
    engine_sim --> engine_core
    engine_sim --> openbof_game_sdk
    engine_slang --> engine_core
    openbof_client --> engine_client
    openbof_client --> engine_modding
    openbof_editor_host --> engine_client
    openbof_headless --> engine_modding
    openbof_headless --> engine_platform
    openbof_headless --> engine_rhi_null
    openbof_game_sdk(["openbof_game_sdk"])
```

### SDK and packs

```mermaid
flowchart LR
    openbof_game_sdk
    openbof_sdk --> openbof_sdk_modding
    openbof_sdk_api --> engine_core
    openbof_sdk_api --> engine_primitives
    openbof_sdk_api --> engine_sim
    openbof_sdk_api --> openbof_game_sdk
    openbof_sdk_client --> engine_client
    openbof_sdk_client --> openbof_sdk_api
    openbof_sdk_modding --> openbof_sdk_api
    openbof_sdk_modding --> openbof_sdk_modding_host
    openbof_sdk_modding_data --> engine_primitives
    openbof_sdk_modding_host --> engine_paths
    openbof_sdk_modding_host --> engine_platform
    openbof_sdk_modding_host --> openbof_sdk_modding_package
    openbof_sdk_modding_package --> openbof_sdk_modding_data
    openbof_sdk_modding_package --> openbof_sdk_pack
    openbof_sdk_pack --> engine_io
    openbof_sdk_pack --> engine_primitives
    engine_client(["engine_client"])
    engine_core(["engine_core"])
    engine_io(["engine_io"])
    engine_paths(["engine_paths"])
    engine_platform(["engine_platform"])
    engine_primitives(["engine_primitives"])
    engine_sim(["engine_sim"])
```

### Game modules and standalone libraries

```mermaid
flowchart LR
    bof3_battle --> bof3_party
    bof3_battle --> bof3_ui
    bof3_codecs --> engine_io
    bof3_codecs --> engine_primitives
    bof3_core --> bof3_schema
    bof3_core --> engine_core
    bof3_core --> engine_sim
    bof3_dialogue --> bof3_ui
    bof3_field --> bof3_core
    bof3_field --> bof3_overlays_shared
    bof3_game --> bof3_shell
    bof3_gameplay --> engine_scalars
    bof3_media --> bof3_codecs
    bof3_media --> engine_core
    bof3_menu --> bof3_party
    bof3_menu --> bof3_ui
    bof3_minigames --> bof3_menu
    bof3_minigames --> bof3_overlays_shared
    bof3_minigames --> bof3_save
    bof3_modding --> bof3_core
    bof3_overlays_area --> bof3_overlays_shared
    bof3_overlays_bmagic --> bof3_overlays_shared
    bof3_overlays_boss --> bof3_overlays_shared
    bof3_overlays_plchar --> bof3_overlays_shared
    bof3_overlays_scenario --> bof3_overlays_shared
    bof3_overlays_shared --> bof3_gameplay
    bof3_overlays_shared --> engine_core
    bof3_overlays_shared --> engine_math
    bof3_overlays_shared --> openbof_sdk_api
    bof3_party --> bof3_modding
    bof3_save --> engine_core
    bof3_schema --> bof3_gameplay
    bof3_schema --> openbof_sdk_api
    bof3_script --> bof3_overlays_shared
    bof3_shell --> bof3_battle
    bof3_shell --> bof3_dialogue
    bof3_shell --> bof3_minigames
    bof3_shell --> bof3_overlays_area
    bof3_shell --> bof3_overlays_bmagic
    bof3_shell --> bof3_overlays_boss
    bof3_shell --> bof3_overlays_plchar
    bof3_shell --> bof3_overlays_scenario
    bof3_shell --> bof3_script
    bof3_shell --> bof3_title
    bof3_shell --> bof3_worldmap
    bof3_shell --> engine_platform
    bof3_title --> bof3_media
    bof3_title --> bof3_save
    bof3_title --> bof3_ui
    bof3_ui --> bof3_schema
    bof3_ui --> engine_core
    bof3_worldmap --> bof3_field
    engine_core(["engine_core"])
    engine_io(["engine_io"])
    engine_math(["engine_math"])
    engine_platform(["engine_platform"])
    engine_primitives(["engine_primitives"])
    engine_scalars(["engine_scalars"])
    engine_sim(["engine_sim"])
    openbof_sdk_api(["openbof_sdk_api"])
```

### Content and retail adapters

```mermaid
flowchart LR
    bof3_emi --> bof3_gameplay
    bof3_emi --> bof3_retail
    bof3_emi --> engine_io
    bof3_importer --> bof3_codecs
    bof3_importer --> bof3_emi
    bof3_importer --> bof3_schema
    bof3_importer --> engine_core
    bof3_importer --> engine_paths
    bof3_importer --> engine_platform
    bof3_retail --> content_localization
    bof3_retail_mounted --> bof3_retail
    bof3_retail_mounted --> engine_io
    content_data --> engine_scalars
    content_localization --> engine_scalars
    openbof_ffi --> bof3_retail
    bof3_codecs(["bof3_codecs"])
    bof3_gameplay(["bof3_gameplay"])
    bof3_schema(["bof3_schema"])
    engine_core(["engine_core"])
    engine_io(["engine_io"])
    engine_paths(["engine_paths"])
    engine_platform(["engine_platform"])
    engine_scalars(["engine_scalars"])
```

<!-- /dependencies -->

## Runtime ownership and execution order

The [client](../../hosts/client/main.cpp) owns the window, scheduling deadlines, devices and load order. Each [world](../../engine/sim/world.hpp) owns a registry, memory context, event storage, rules and scheduler. The [game host](../../engine/sim/module/game_host.cpp) borrows that world and chooses one module entry point. The module supplies decisions. The following trace covers a normal client tick with the campaign adapter. A standalone module skips the provider calls.

```mermaid
sequenceDiagram
    participant H as Client
    participant W as SimWorld
    participant G as Game
    participant P as Session provider
    participant A as Media
    participant D as Device
    H->>W: Set input and begin frame
    loop Seven fixed phases
        W->>W: Run systems and flush deferred events
    end
    H->>G: Tick with fixed dt
    opt Campaign
        G->>P: Tick with borrowed controls and input
        P-->>G: Telemetry and stereo sample span
    end
    G-->>H: Updated world and playback stream
    H->>A: Consume or record samples, then release span
    A--)D: Queue owned samples for the audio callback
    opt Display or capture requested
        H->>G: Extract with interpolation fraction
        G->>P: Present pending display into host buffer
    end
    H->>W: End frame
    opt Presentation
        H->>D: Submit draw commands and optional readback
    end
```

The opening movie can consume a display interval before a game tick. Pausing can repeat extraction without ticking. Catch-up and capture-only playback can tick many times before extraction. No simulation, script or random draw belongs in extraction. The renderer may retain its own frame, but the client must finish using a borrowed sample span before entering the game again.

### Choosing a boundary

| Decision                | Owner and replacement point                                                                                                                                         | Observable check                                                                                                                      |
| ----------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------- |
| Read data               | A byte source owns an open file or memory. Mounts index paths. The VFS chooses priority and lends a file reference. Host and archive adapters are independent.      | Replace a pack during a read. Existing readers finish on their original source. Both loose and packed inputs produce the same record. |
| Allocate temporary data | Use a world's memory context for frames and scenes. Workers use a scoped scratch loan. Keep prepared data alive through the last consumer.                          | Run two worlds, reset one, and measure allocations after warm-up. Exercise nested loans and overflow.                                 |
| Advance a decision      | Pass typed values to a small policy at the owning game system. Keep default policy math directly callable. Bind a replacement once per world.                       | Run a second policy against the same initial world, compare changed effects and check unrelated random streams.                       |
| Notify subscribers      | Use a typed event for an observation, an ordered rule pipeline for an answer and a scheduler phase for work. Event order and job completion order are different.    | Queue from a callback, drive a second flush, remove a subscriber and repeat across an unload.                                         |
| Integrate a device      | The render backend implements the device contract. The client owns the surface, handles and submission order. A format reader or simulation never chooses a device. | Compare null validation and offscreen rendering. Read the capability set before selecting a pass.                                     |
| Execute mod code        | Plan packs, apply all three data passes and validate references. Start controls only on a complete generation. The campaign currently accepts the data passes.      | Reject a failed candidate without changing the prior generation. Persist settings and opaque saves by pack ID.                        |
| Store game state        | Store stable entity and prototype IDs, schema versions and random state. Classic card fields and archive addresses belong in conversion code.                       | Save, load in an empty process and continue the same inputs. Report an unrepresentable classic export before replacing a file.        |

The last column describes acceptance criteria. The [delivery backlog](../plans/full-transparent-port.md#delivery-backlog) separates working paths from pending checks. Keep a plain value type for a single representation. A runtime interface earns its cost when the caller really selects a provider, as it does for a file source. A typed callback with explicit context suffices for one replaceable decision. The independent module boundary uses a sized C table so it can cross compilers and allocation domains.

### Threads, lifetimes and shutdown

- The simulation thread controls the registry, input, script VM and the order in which effects become visible. Give independent systems separate [random streams](../../engine/core/rng.hpp). Capture each stream with its owning state. Preserve the provider's original draw order while matching a migrated rule.
- The [job system](../../engine/core/jobs.hpp) can steal work. Workers may read immutable inputs and produce owned outputs. When order affects a tick, commit results in request order at the phase boundary. A completed job cannot use a retired module's function pointer.
- In the BOF3 module, audio synthesis and music cues run inside [SpuSynth](../../games/bof3/media/spu_synth.hpp) and push completed samples and commands across the flat `EngineAudio` sub-table. [Media](../../hosts/client/media.cpp) buffers these for the device. Keep register writes and snapshot capture on the simulation side. A second worker may prepare immutable samples. It must never borrow a live guest pointer.
- Quiesce work, stop callbacks and release their inputs before destroying an owner. Unload the game before destroying its world and release provider-owned content before closing its adapter. Campaign code replacement stays disabled while suspended provider code can resume. F6 data reload has a different lifetime from native module replacement.

### What informed these choices

| Reference                                                                                                                                            | Practice and local decision                                                                                                                                                                                                                                 |
| ---------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| [Factorio data lifecycle](https://lua-api.factorio.com/latest/auxiliary/data-lifecycle.html)                                                         | Factorio applies each prototype round across mods before proceeding. The SDK follows this ordering and validates the frozen result before control code runs. Use stable IDs to carry state between generations.                                             |
| [Defold application lifecycle](https://defold.com/manuals/application-lifecycle/)                                                                    | Defold names message dispatch points in its update loop. OpenBOF flushes after each simulation phase. Re-entrant queued work waits for a later flush so a handler cannot recursively run a whole phase.                                                     |
| [Solarus quest layout](https://docs.solarus-games.org/files-specs/) and [map definitions](https://docs.solarus-games.org/files-specs/map-data-file/) | Solarus uses a directory or an archive for a quest and describes initial map entities separately from dynamic spawns. Keep Studio's editable source separate from runtime snapshots. Preview and export should pass through the same mounted record reader. |
| [Godot server handles](https://docs.godotengine.org/en/stable/tutorials/performance/using_servers.html)                                              | A server resource ID alone does not keep its owning resource alive. Keep GPU handles out of saved game state and retain the resources through submission.                                                                                                   |
| [SDL audio callbacks](https://wiki.libsdl.org/SDL3/SDL_AudioStreamCallback) and [application paths](https://wiki.libsdl.org/SDL3/SDL_GetBasePath)    | An audio callback may run on another thread. Bound its work and send prepared data. Resolve bundled module defaults from the platform's application path in the client. Headless loading stays independent of SDL.                                          |

### Performance evidence

The [archive benchmark](../../benchmarks/archive.cpp) mounts a new archive per trial, then times opening and reading every file. For a reproducible 8 MiB data set, write 256 files of 32 KiB each. Use a single Python random generator seeded with 441, draw 4,096 bytes per file and repeat that block eight times. Run each worker count nine times on the same machine. The following local Linux medians exclude mount time. Checksums matched for all worker counts within each archive.

| Archive | One reader | Four readers | Eight readers |
| ------- | ---------: | -----------: | ------------: |
| Stored  |   1.028 ms |     0.279 ms |      0.351 ms |
| Deflate |   3.396 ms |     0.887 ms |      0.506 ms |

Extra workers helped the compressed case and cost time on the stored case beyond four readers. Keep worker counts configurable. Compare the same input, compiler settings and checksum before changing a default.

The `surface benchmark` runs with `make gameplay`. It reports two checksums for each of 15 workloads. The field and battle workloads use synthetic draw packets and include display conversion. Use campaign replay for whole-game comparisons.

| 320 × 240 workload      |  Previous | Packed scanout |
| ----------------------- | --------: | -------------: |
| Native RGB555           | 0.0943 ms |      0.0588 ms |
| RGB24                   | 0.1014 ms |      0.0365 ms |
| Fourfold texture detail | 2.3336 ms |      0.4102 ms |
| Synthetic field frame   | 0.3702 ms |      0.2699 ms |
| Synthetic battle frame  | 0.4785 ms |      0.3786 ms |

These are medians from 41 alternating runs of both versions on one Linux CPU with GCC 16.2 and `-O3`. The before and after runs used identical inputs and produced identical checksums. The renderer uses about 12 KiB of read-only color tables. Windows under Wine and WebAssembly under Node reproduced both checksums for every workload.

## Scalar types

`engine_scalars` is a header-only CMake target. Include
[`engine/base/scalars.hpp`](../../engine/core/scalars.hpp)
in independent C++ code. The engine exports the same types through `core`.
Game code includes [`bof3/rules/types.hpp`](../../games/bof3/rules/types.hpp) and can use
`i32`, `u64`, `f32`, `f64`, `usize` and `isize` in the `bof3` namespace. The installed
Gameplay package ships both headers. The C module interface keeps its C integer and size types.

Widths describe data representation. For example, a file reader decodes a little-endian `u16`
item ID into the model's wider type. It checks bounds before narrowing during export. A vector
index uses `usize`. Use `isize` for signed pointer differences. The AST rules check fixed-width
and size spellings across first-party C++ and require explicit numeric widths in BOF3 gameplay.

## Public contracts

The engine exposes subsystems under flat idTech-style namespaces (`core`, `io`, `platform`, `rhi`, `slang`, `audio`, `media`, `anim`, `physics`, `nav`, `sim`, `client`) and the SDK exports C++ contracts under `openbof` / `openbof::modding`. Game policies live under `bof3`. Use the narrowest target that provides the required contract. For example, an importer that produces interleaved samples uses [AudioClip](../../engine/core/audio_clip.hpp). Only a consumer that plays the samples needs [the mixer](../../engine/client/audio.hpp).

| Namespace         | Public Header Contract                                                                                                                               | Isolated Backend (`.cpp` only)                                                                                                                            | CMake Seam / Toggle                                                                  |
| ----------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------ |
| `core`            | `engine/base/{types,strings,arena,slot_pool,tlsf_pool,log,profile,jobs,clock,rng,dynlib,crash_report,sha256,achievements}.hpp`                       | `spdlog` (logging), `mimalloc` (allocator), Wuffs (SHA-256), optional Tracy                                                                               | `find_package(spdlog)`, `ENABLE_TRACY`                                               |
| `io` / `platform` | `engine/base/io/{vfs,async_vfs,save_archive}.hpp`, `engine/base/platform/*.hpp`                                                                      | `engine_io` + `libzstd` + ZIP/PK4 via `engine_archive` and `engine_platform`                                                                              | `find_package(ZLIB)`, `libzstd`                                                      |
| `engine::rhi`     | `engine/rhi/rhi.hpp` (opaque handles, zero GPU/window headers)                                                                                       | `null/*.cpp`, `sdl_gpu/*.cpp`, or `webgl2/*.cpp` (SDL3 `SDL_GPU`)                                                                                         | `ENGINE_RHI_BACKEND=null\|sdl_gpu`                                                   |
| `engine::audio`   | `engine/client/audio.hpp` (`AudioEngine`, `AudioClip`, C-ABI `AudioSynthNode`)                                                                       | System `miniaudio` + `vorbisfile`/`opusfile` + `SDL_AudioStream`                                                                                          | `pkg-config miniaudio`, `sdl3`                                                       |
| `engine::media`   | `engine/core/format_adapters.hpp` (`IMovieSource`, `OpenMovie`, image/KTX2/glTF adapters)                                                            | **Wuffs** (`wuffs-v0.4.c`) PNG/JPEG/BMP/GIF/TGA/WebP/QOI + guarded `stb_image` exotic fallback; vendored `cgltf`; built-in KTX2; `dav1d` + `libopus` WebM | `cmake/wuffs.cmake`, `cmake/stb.cmake`, `cmake/cgltf.cmake`, `pkg-config dav1d opus` |
| `engine::physics` | `engine/sim/physics.hpp` (`PhysicsWorld`, `Heightfield`, `CharacterBody`, `RigidBodyDesc`, `Raycast`, `OverlapAabb`)                                 | Vendored **Box3D** (Erin Catto, C17 MIT) in `physics.cpp` with deterministic fallback                                                                     | `cmake/box3d.cmake`, `ENABLE_BOX3D=ON\|OFF`                                          |
| `engine::nav`     | `engine/sim/nav.hpp` (`NavMesh`, `NavMeshConfig`, `FindPath`, `FindNearestPoint`)                                                                    | System **Recast & Detour** (`recastnavigation`) in `nav.cpp` with fallback                                                                                | `cmake/recast.cmake`, `ENABLE_RECAST=ON\|OFF`                                        |
| `engine::anim`    | `engine/sim/anim.hpp` (`SkeletonDesc`, `AnimClip`, `PoseBuffer`, `SampleClip`, `BlendPoses`, `ComputeModelMatrices`)                                 | Built-in deterministic TRS/SLERP sampler and hierarchy solver in `anim.cpp`                                                                               | Built-in                                                                             |
| `engine::sim`     | `engine/sim/{world,components,hierarchy,relations,reflection,prefab,scheduler,events,event_bus,game_host,host_bridge,luau_host,snapshot,rewind}.hpp` | EnTT `v4.0.0`, Luau `0.750`, LZ4                                                                                                                          | `cmake/entt.cmake`, `cmake/luau.cmake`                                               |
| `engine::client`  | `engine/client/{frame_graph,interpolation,platform,ui,advanced_render,crash_share}.hpp`                                                              | SDL3, HarfBuzz, FreeType                                                                                                                                  | `pkg-config sdl3 harfbuzz freetype2`                                                 |
| `sdk::*`          | `sdk/include/openbof/sdk/*`, `sdk/pack/`, `sdk/modding/`, `sdk/content/` (game-agnostic `openbof::content` / `openbof::l10n`)                        | Flat C11 `EngineServices` / `GameModuleApi` ABI + TOML/mod loaders                                                                                        | `openbof::sdk`                                                                       |
| `bof3::*`         | Strictly inside `games/bof3/` (`game.so` + optional `bof3_importer.{dll,so,dylib}`)                                                                  | Dynamic game module loaded via `dlopen` (zero SDL3 linkage)                                                                                               | Always dynamic                                                                       |

## Engine Subsystems

### `engine/base`

Portable types, virtual filesystems, memory arenas, threading, cryptography, achievements seam, save archives, and format decoding. Zero SDL3, GPU, or windowing dependencies.

| Component                | Files                                                                                                                                                                      | Responsibility                                                                                                                                                                                                    |
| ------------------------ | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Portable base and VFS    | `engine/base/include/engine/base/{io,archive,platform,paths}/`                                                                                                             | Fixed-width types, FNV-1a 64-bit hash, versioned pack graph, virtual mounts (memory, dir, ZIP/PK4), `io::SaveArchive` (`.mcr`/`.mcd`/`.srm` bridge).                                                              |
| 5-tier arenas and TLSF   | [`arena.hpp`](../../engine/core/memory/arena.hpp), [`slot_pool.hpp`](../../engine/core/memory/slot_pool.hpp), [`tlsf_pool.hpp`](../../engine/core/memory/tlsf_pool.hpp)    | `BasicArena<Storage>`, `VirtualArena`, `ScratchGuard`, `FrameArena`, `AreaArena`, `SlotPool<T>`, `engine_alloc`, `TLSFPool`.                                                                                      |
| 4-tier UTF-8 strings     | [`strings.hpp`](../../engine/core/strings.hpp)                                                                                                                             | `StrId` (8 B FNV-1a), `StrView`/`ZStrView`, `SmallStr<N>`/`ArenaStr`/`Str`, `TextID`, `StringInterner`.                                                                                                           |
| Jobs, clock, RNG, dynlib | [`jobs.hpp`](../../engine/core/jobs.hpp), [`clock.hpp`](../../engine/core/clock.hpp), [`rng.hpp`](../../engine/core/rng.hpp), [`dynlib.hpp`](../../engine/core/dynlib.hpp) | Lock-free worker pool, monotonic clock, deterministic `RNGHub`, cross-platform `DynLib`.                                                                                                                          |
| SHA-256 and achievements | [`sha256.hpp`](../../engine/core/sha256.hpp), [`achievements.hpp`](../../engine/core/achievements.hpp)                                                                     | Wuffs-backed `core::SHA256Hasher` (PIMPL hides Wuffs headers) and `core::IAchievementsHost` / `NullAchievementsHost` lifecycle FSM.                                                                               |
| Format adapters          | [`format_adapters.hpp`](../../engine/core/format_adapters.hpp)                                                                                                             | Standard decoders: PNG/JPEG/BMP/GIF/TGA/WebP/QOI (`wuffs` + guarded `stb_image` exotic fallback), KTX2, glTF 2.0 (`cgltf`), WebM AV1+Opus (`dav1d` + `libopus`), TOML/JSON/CSV, Markdown CommonMark/GFM (`md4c`). |

### `rhi` & Client Rendering (`engine/rhi`, `engine/slang`, `engine/client`)

- [The RHI](../../engine/rhi/rhi.hpp) selects one backend at link time with `ENGINE_RHI_BACKEND`. Use `null` for headless tests or `sdl_gpu` for SDL3. Public handles carry an index and generation. Device pools own native resources. Window pointers stay opaque.
- Query `Device::capabilities()` before preparing a draw. Both backends support 16-bit and 32-bit indices, instancing, scissor rectangles and single-channel R8 masks. A buffer offset counts bytes, `first_index` counts indices and `vertex_offset` counts vertices. The [shared checks](../../engine/rhi/draw.hpp) validate buffer ranges. Callers must also ensure the index values address valid vertices. Use one color attachment for portable draws.
- Each shader stage supports four uniform slots. Use up to 64 bytes per slot for portability. The [Vulkan readback tests](../../engine/rhi/tests/gpu_render_test.cpp) show the same transform and tint in two slots per stage. SDL_GPU binds separate uniform blocks. Check the return values of binding and indexed draw commands before submitting more work.
- **Shader & PSO seam (`engine/slang/`):** Compiles/validates shaders and pairs with `Device::ComputePsoKey` / `LoadPsoCache` / `ExportPsoCache`.
- **Client presentation (`engine/client/`):** [`frame_graph.hpp`](../../engine/client/frame_graph.hpp) (pass scheduling & barrier derivation), [`interpolation.hpp`](../../engine/client/interpolation.hpp) (60 Hz sim → 120+ Hz display interpolation), [`advanced_render.hpp`](../../engine/client/advanced_render.hpp), [`ui.hpp`](../../engine/client/ui.hpp) (Flexbox layout + 13-language HarfBuzz/FreeType text shaping), and [`platform.hpp`](../../engine/client/platform.hpp) (SDL3 window + input).

### `audio` (`engine/client/include/engine/client/audio.hpp`)

- **Lock-free game ↔ RT boundary:** [`AudioEngine`](../../engine/client/audio.hpp) accepts `PlayClip`, `SetListener`, `AttachSynthNode`, and `DetachSynthNode` on the game thread and pushes `AudioCommand` structs into a power-of-two `SpscRingBuffer<AudioCommand, 1024>` (64-byte cache-line aligned acquire/release atomics, TSan-clean).
- The real-time callback must avoid heap allocations, blocking locks and system calls. Apply the same rule to every registered synth.
- The client uses miniaudio to decode WAV, FLAC and MP3 to float32 PCM. Vorbis and Opus support depend on installed adapters. The [stereo mixer](../../engine/client/audio/audio_simd.cpp) uses a portable, compiler-vectorizable loop. `AudioSynthNode` supplies the versioned C callback. SDL owns the device stream.

### `vfs` (`engine/base/io`, `engine/base/include/engine/base/io/async_vfs.hpp`, `engine/base/include/engine/base/asset_store.hpp`)

- **Layered mounts:** [`AsyncVFS`](../../engine/core/io/async_vfs.hpp) wraps `io::vfs` so every `ReadAsync()` and bounded-chunk `StreamAsync()` runs strictly on `JobSystem` worker threads.
- **Deterministic provenance:** `AsyncVFS::ResolveProvenance(virtual_path)` returns the highest-priority `pack_id` that owns any path (loose dev folder > mods in topological order > DLC > base pack).
- **Compression and hot-reload:** Built-in Zstd helpers (`ZstdCompress` / `ZstdDecompress` with a `256 MiB` default zip-bomb safety cap), OS-agnostic `IFileWatcher`, and [`AssetStore`](../../engine/core/asset_store.hpp) (uncapped deduplicating ref-counted residency cache with `Invalidate(asset_id)` for live asset reload).

### `logging` and diagnostics

- **Structured logging ([`engine/base/include/engine/base/log.hpp`](../../engine/core/log.hpp)):** Per-channel, thread-safe logging (`LogChannel`, `LogLevel`, `LogRecord`, `ApplyLogFilter`, `LogEmit`, `SetLogFile`, `SetStructuredLogSink`) with a lock-free fast path on filtered messages and zero heap allocations for lines `<= 512 B`. Exposed across the flat C module ABI via `EngineServices::log_write` and `EngineServices::log_should_emit`, and wired to Luau `log.*` (`LogChannel::Mods`).
- **CLI log controls ([`engine/hosts/client/main.cpp`](../../hosts/client/main.cpp)):** `-v/--verbose`, `-q/--quiet`, `--log-level (error|warn|info|debug|trace or channel=level)`, and `--log-file PATH`.
- **Privacy-safe crash/diagnostic bundler ([`engine/base/include/engine/base/crash_report.hpp`](../../engine/core/crash_report.hpp)):** `SanitizeCrashText()` scrubs user home paths and caller-supplied `private_roots`/`sensitive_tokens`; `CreateCrashBundle()` emits `<bundle_id>.share.zip` + `<bundle_id>.ISSUE.md` with strict attachment allowlisting (never bundles saves or retail binaries) and last-5 retention pruning.

### `physics` (`engine::physics`: [`physics.hpp`](../../engine/sim/physics.hpp))

- **Caller-agnostic 3D physics seam:** Exposes `PhysicsWorld`, `Heightfield`, `Aabb`, `CharacterBody`, `RigidBodyDesc` (static/kinematic/dynamic spheres, capsules, boxes), `Raycast()`, `OverlapAabb()`, and bit-exact `Snapshot()` / `Restore()`.
- **Box3D backend (`third_party/box3d`, MIT C17):** Erin Catto's Box3D handles 3D rigid bodies, heightfield collision shapes, BVH raycasts, and AABB overlap queries. `<box3d/box3d.h>` is isolated strictly inside [`engine/sim/src/physics/physics.cpp`](../../engine/sim/physics/physics.cpp) via Pimpl, configured by [`cmake/box3d.cmake`](../../cmake/box3d.cmake) (`ENABLE_BOX3D=ON` by default, with a built-in deterministic fallback when `ENABLE_BOX3D=OFF`).

### `events` & Scheduling (`engine/sim`)

A world owns one [event bus](../../engine/sim/event_bus.hpp). Both `world.events()` and `world.event_bus()` use its [queue](../../engine/sim/event_queue.hpp). Publish on the simulation thread. A job returns data to its owner, who can publish it at a phase boundary. The audio callback never enters the bus.

| Call                                              | Delivery                         | Lifetime                                                            |
| ------------------------------------------------- | -------------------------------- | ------------------------------------------------------------------- |
| `emit<E>` or `enqueue`                            | FIFO per type at the next flush  | The queue owns the value.                                           |
| `trigger<E>`                                      | Immediate, in subscription order | The event is borrowed for this call.                                |
| `connect<E, Method>` or `subscribe<E>` on the bus | Both paths                       | Keep the returned `EventSubscription` until the subscriber is done. |
| `subscribe<E>` on the queue                       | Both paths                       | Retain its ID for explicit `unsubscribe`.                           |

A flush swaps all channels before calling any handlers. An event emitted by a handler waits for the next barrier, including the first event of a newly seen type. A handler can unsubscribe itself or another listener. A new subscription starts with the next delivery. A throwing handler consumes its event and leaves later events queued. Nested flush, clear and reserve calls fail during dispatch. Reserve channel capacity before the first tick for allocation-free steady delivery of fixed-size values.

[ConnectionGroup](../../engine/sim/connection_group.hpp) owns bus subscriptions and EnTT registry signal connections. Keep registry signal lifetimes within the registry owner. Disconnect a module’s callbacks before unloading its code. C++ consumers of the former raw dispatcher use `world.event_bus()` and retain their subscriptions. The flat C ABI continues to use POD events.

[PhaseScheduler](../../engine/sim/scheduler.hpp) flushes after every phase in this order.

```text
PreSim → Input → Sim → Rules → Physics → PostSim → RenderPrep
```

A system has one base callback. Named override layers can independently change the callback and the enabled flag. The last applicable layer in ascending `(order, owner)` order wins for each field. Removing a layer restores the previous behavior. Removing a base leaves overrides dormant until it returns. Each change resolves the effective function once. Tick invokes that function without scanning overrides. The scheduler rejects structural changes during dispatch and defers destruction of retiring callbacks. Within a phase, `ExecuteOrganizerWaves()` partitions an EnTT organizer graph into dependency waves on `JobSystem`.

A [rule pipeline](../../engine/sim/rule_pipeline.hpp) is a synchronous decision. Its context type is fixed on first registration. Rules run in ascending `(stage, priority, owner, id)` order. Cancellation skips subsequent Before and Resolve rules. All After rules observe cancellation and cannot undo it.

### `scripting` (`engine/sim/include/engine/sim/luau_host.hpp`)

Sandboxed Luau `0.750` host (`LuauHost`) embedded in `libengine_sim`:

- **Quotas:** Custom allocator enforces `max_memory_bytes = 64 MiB`; interrupt callback aborts runaway scripts after `max_interrupt_ticks = 200,000`. `require` blocks absolute paths, `..`, and drive prefixes.
- Scripts use `ecs.*`, `data.*`, `events.*`, `rules.*`, `systems.*`, `saves.*` and `ui.*`. Creating script tables, registering callbacks and serializing saves can allocate. Keep frequent numerical work in the native policy. The [generated declarations](../../sdk/luau/openbof.d.luau) describe the script interface.

## BOF3 Game Subsystems (`games/bof3/`)

[`games/bof3/CMakeLists.txt`](../../games/bof3/CMakeLists.txt) builds a single flat `GameModuleApi` shared library (`game.so`, see [`client.md`](client.md) and [`full-transparent-port.md`](../plans/full-transparent-port.md)):

- **BOF3 module ([`games/bof3/shell/game_module.cpp`](../../games/bof3/shell/game_module.cpp), [`games/bof3/shell/scene_host.cpp`](../../games/bof3/shell/scene_host.cpp)):** Owns a single `SimWorld` with domain state, all native `GameMode` subsystems (opening flow, field simulation, 3D battle, dragon system, 17 masters, spell timelines, menus, camp, world map, fishing, fairy village, story chapters `SCENA00` to `SCENA19`, save system, and audio), and optional external mod/DLC scripting via [`RulePipelines`](../../games/bof3/modding/rule_pipelines.hpp).

| Subsystem           | Core Files                                                                                                                                                                                                                                                             | Responsibility                                                                                                                     |
| ------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------- |
| Module Entry        | [`game_module.cpp`](../../games/bof3/shell/game_module.cpp), [`scene_host.cpp`](../../games/bof3/shell/scene_host.cpp), [`shell_content.cpp`](../../games/bof3/shell/shell_content.cpp), [`shell_render.cpp`](../../games/bof3/shell/shell_render.cpp)                 | Flat `GameModuleContract` entry point, single-world `SceneHost`, decomposed mode step/render, and hot-reload serialization.        |
| `modding`           | [`rule_pipelines.hpp`](../../games/bof3/modding/rule_pipelines.hpp), [`rule_pipelines.cpp`](../../games/bof3/modding/rule_pipelines.cpp)                                                                                                                               | Optional external mod/DLC Stage 1/2 VFS Luau runtime, 16 live zero-alloc formula pipelines, and event bridge.                      |
| `core` & `dialogue` | [`flag_bank.hpp`](../../games/bof3/core/flag_bank.hpp), [`dialogue_box.hpp`](../../games/bof3/dialogue/dialogue_box.hpp)                                                                                                                                               | Uncapped `FlagBank` and retail dialogue box playback.                                                                              |
| `title` & `menu`    | [`title_overlay.hpp`](../../games/bof3/overlays/title/title_overlay.hpp), [`camp_menu.hpp`](../../games/bof3/menu/camp_menu.hpp), [`inn_controller.hpp`](../../games/bof3/menu/inn_controller.hpp), [`shop_controller.hpp`](../../games/bof3/menu/shop_controller.hpp) | Title mural/logo, Start menu, Name Entry, Config window, and full camp/inn/shop menus.                                             |
| `field`             | [`area_presenter.hpp`](../../games/bof3/field/area_presenter.hpp), [`field_controller.hpp`](../../games/bof3/field/field_controller.hpp)                                                                                                                               | 1:1 retail `FieldCamera` long-lens orbital camera with Hor+ widescreen, walkmesh, triggers, and party trails.                      |
| `ui`                | [`retail_ui_presenter.hpp`](../../games/bof3/ui/retail_ui_presenter.hpp), [`window_chrome.hpp`](../../games/bof3/ui/window_chrome.hpp), [`view_model_snapshot.hpp`](../../games/bof3/ui/view_model_snapshot.hpp), [`ui_art.hpp`](../../games/bof3/schema/ui_art.hpp)   | Retail 320x240 9-slice frames, tapestry backdrops, portraits, icons, and view-model snapshots.                                     |
| Gameplay Domains    | `games/bof3/{battle,core,dialogue,field,media,menu,minigames,modding,overlays,party,rules,save,script,shell,ui,worldmap}/`                                                                                                                                             | Portable C++23 gameplay modules covering `SCENA00` to `SCENA19`, round-based 3D battle, Dragon genes, Masters, Fishing, and Fairy. |
| Importer            | `games/bof3/importer/`                                                                                                                                                                                                                                                 | Isolated retail disc, EMI, and memory-card importer library (`bof3_importer`).                                                     |

## Build and review checks

Run `make hygiene` for paths and includes. Run `cmake -DSELF_TEST=1 -P cmake/Lint.cmake` to exercise the [syntax rules](../../rules/ast-grep) and the [paths where they apply](../../tools/tests/test_architecture.py). Each negative fixture must report the expected rule ID at the expected file. The positive fixtures include legal platform adapters. The [CMake fixtures](../../cmake/tests/layer_hygiene.cmake) also check generated source templates and build target names.

| Boundary           | Contract                                                                                                                                                                                                                                                     |
| ------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Engine             | Keep `bof3` and `openbof3` out of engine paths, source, public symbols and CMake definitions. The root build owns product names, output filenames and compatibility aliases.                                                                                 |
| SDK                | Keep the public `openbof` namespace and ABI spellings (`openbof::sdk_*`, `openbof_ffi`). Use game-neutral interfaces. The content corpus test reads the existing `BOF3_DISC_DIR` environment variable.                                                       |
| `engine/base`      | Base targets have no dependencies on higher layers. I/O consumes base types. Archive parsing reads byte sources. Platform implementations own OS access.                                                                                                     |
| Simulation         | Inject inputs, elapsed time and RNG streams. Keep filesystem access, processes, render devices and client namespaces outside the simulation. The async saver measures compression separately from simulation state.                                          |
| Graphics and sound | Only client implementations, client tests and the `sdl_gpu` backend files may reference SDL symbols. Keep public headers independent. Prepare buffers before device callbacks.                                                                               |
| Game               | Put game-specific names and rules under `games/bof3`. Keep classic gameplay ceilings in the opt-in pack and fixed storage widths in compatibility adapters. Check shared objects for forbidden dependencies.                                                 |
| Retail formats     | Keep retail headers in `games/bof3/content/retail` and `games/bof3/legacy` (included only from there and `sdk/ffi/src`). The current retail codec registry uses type erasure. Runtime engine, SDK modding, `sdk/content`, and game state use concrete types. |
| Tests              | Keep tests and test-only generators under the owning component's `tests/` directory. Shared filesystem fixtures use fresh private directories so parallel presets cannot clean up one another's files.                                                       |

`make lint` adds strict Luau, Python, documentation and clang-tidy checks. The active preset determines the translation units in the compile database. Build `all_verify_interface_header_sets` for header self-containment and run each relevant preset for behavior. The [dependency graph](../../cmake/CheckDependencyGraph.cmake) checks link direction separately. Source scans catch direct syntax and selected include patterns. They cannot establish runtime allocation behavior, ownership or arbitrary indirect calls. Keep the allocation tests, sanitizer builds and shared-library checks.
