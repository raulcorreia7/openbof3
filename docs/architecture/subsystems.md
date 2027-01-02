# Subsystem architecture

The engine builds without a game. The C module SDK and the gameplay and video libraries also build independently. Choose the [C ABI](../../sdk/abi/README.md) for a module that owns its state. A module that directly uses `sim::SimRuntime` and `core::memory::SlotMap` must link `engine::sdk_api` and share the host's C++ layout.

## Layer dependency graph

Each arrow points from a CMake target to a first-party library it requires. Rounded nodes continue in another section. The diagrams omit a direct link when another visible path already reaches the same library. The command-line tool prints every direct link. A target with no outgoing edge in its own section has no first-party link dependency. The [configure check](../../cmake/CheckDependencyGraph.cmake) follows aliases, object libraries and both branches of conditional link expressions. It rejects unclassified production targets under `engine`, `sdk` and `games`, disallowed layer edges and cycles. The [include check](../../cmake/CheckLayerHygiene.cmake) separately protects portable headers and source files.

The diagrams show the `linux-release` configuration. They omit third-party libraries, tests, build ordering and runtime module loads. The graphical host opens `game.so` and `bof3_importer.so` dynamically.

Use `make graph` to refresh these diagrams. To inspect just the dependencies of one target, configure the desired preset and run the [graph tool](../../tools/dependencies.py).

```sh
cmake --preset linux-release
python3 tools/dependencies.py build/linux-release --target host_headless
```

### Module and folder boundaries

The repository follows a one-way dependency model: portable rules know nothing about the host, the simulation knows nothing about rendering clients, and game code reaches host services through explicit C function tables. This keeps a game rule reusable in a tool, lets another game replace the campaign module, and allows replacing a provider or renderer without rewriting gameplay.

| Folder / target                                                                                                                                                         | Responsibility                                                                                                                                                                                                                                                                                                                                                                            | Dependency direction and ownership                                                                                                                                                                         |
| ----------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `engine/core` (`engine_scalars`, `engine_raii`, `engine_math`, `engine_paths`, `engine_primitives`, `engine_text_codecs`, `engine_io`, `engine_archive`, `engine_core`) | Portable core layer: scalars (`core`), scope guards (`core::raii`), `core::memory` (`Arena`, `ArenaTemp`, thread-local `Scratch()`, `FrameArena`, `MemoryContext`, `HeapBox`), VFS (`core::vfs`), save archives and `io::VFSSaveStore`, ZIP/Zstd/JSON/TOML/image/glTF/WebM/Markdown codecs (`core::format`), clocks, jobs, logs, crash capture, and RNG. No OS headers.                   | Lowest portable layer. Uses `engine_platform_os` for headless OS primitives; no host FS, simulation, renderer, SDK, or game headers.                                                                       |
| `engine/platform` (`engine_platform_os`, `engine_platform`, `engine_platform_host`)                                                                                     | OS-specific adapters in per-OS folders (`linux/`, `macos/`, `android/`, `posix/`, `win32/`, `emscripten/`, `stub/`): headless OS primitives (`platform::os`, `platform::memory`, `DynLib`, `UdpSocket`), host filesystem/ISO/ZIP mounts (`platform`), and SDL3 window/audio/file-watcher/paths/fonts (`platform::{sdl,watch}`).                                                           | `engine_platform_os` sits below `engine_core`; `engine_platform` isolates host FS/ISO/ZIP mounts to hosts/client/sdk/importers; `engine_platform_host` isolates SDL3 and file watching in `layer_devices`. |
| `engine/rhi` (`engine_rhi`, `engine_rhi_null`, `engine_rhi_null_objects`, `engine_slang`)                                                                               | Portable rendering interface and shader compiler (`engine_slang`). `sdl_gpu`, `webgl2`, and `null` backends live behind the RHI contract in dedicated backend folders.                                                                                                                                                                                                                    | Depends on `engine/core`. Backends own device resources and are selected by the host build preset.                                                                                                         |
| `engine/sim` (`engine_sim`, `engine_scaling`, `engine_scaling_toml`)                                                                                                    | Data-oriented simulation runtime: `SimRuntime`, `core::memory::SlotMap` handles, `RewindBuffer` (Zstd), event bus/queue, phase scheduler, module lifecycle and hot reload, physics, Luau sandbox, scaling rules, and rule pipelines.                                                                                                                                                      | Depends on `engine/core` and the SDK contract. Never includes client, RHI, or game code.                                                                                                                   |
| `engine/modding` (`engine_pack`, `engine_modding`)                                                                                                                      | Pack manifest resolution, staged package/mod loader, Luau bridge, prototype store, settings/control stages, hooks, and triggers.                                                                                                                                                                                                                                                          | Pack parsing (`engine_pack`) sits below `engine_modding`; portable package code never includes host I/O, Luau, or game headers.                                                                            |
| `engine/client` (`engine_client`)                                                                                                                                       | Client runtime subsystems: `render/` (`FrameGraph`, `VisualFxSystem`, `WeatherParticlePool`, decoupled `60..360 Hz` interpolation, horizontal-expanding widescreen `ViewportProjection`), `audio/` (`SoundWorld`, SIMD stereo mixing), `ui/` (`UIDocument`, `PageRegistry`, HarfBuzz/FreeType shaping), `settings/` (`SettingsRegistry`), `updater/`, and `editor/` (input and platform). | Depends on `engine/core`, `engine/platform`, `engine/sim`, and `engine/rhi`. Exposes rendering, audio, and UI services to hosts.                                                                           |
| `hosts/{client,headless,launcher,web,android}` (`host_desktop`, `host_headless`, `host_launcher`, `host_web`, `host_android`)                                           | Application entry points. `hosts/client` builds the playable `openbof` executable with SDL3 windowing, audio/video playback, dev overlays, captures, and dynamic game loading; `hosts/headless` runs deterministic simulation and tests; `hosts/web` targets WebAssembly/WebGL2; `hosts/launcher` manages saved launch profiles.                                                          | Depends on `engine/*` and game-independent SDK contracts.                                                                                                                                                  |
| `sdk/{abi,cpp,content,ffi}` (`engine_game_sdk`, `engine_sdk`, `engine_sdk_api`, `engine_sdk_client`, `content_{data,localization}`, `openbof_ffi`, `engine_editor_ffi`) | Versioned C11 ABI and C++23 contract headers, game-independent manifest/localization contracts, and C11 FFI libraries for external tools.                                                                                                                                                                                                                                                 | Portable contracts; `sdk/abi` and `sdk/content` have no dependency on game-specific disc decoders.                                                                                                         |
| `games/bof3/assets` (`bof3_codecs`, `bof3_schema`, `bof3_formats`, `bof3_emi`, `bof3_importer`)                                                                         | Layer 1 (`assets`): asset schemas, bitstream codecs (`adpcm`, `xa`, `mdec`, `str`), isolated PS1 binary format parsers (`formats/`), and disc/folder/native (`JSON`/`TOML`/`PNG`/`WAV`) importers and exporters (`import/`).                                                                                                                                                              | Bottom game layer. Never includes `systems/`, `story/`, or `render/`. `bof3_importer` loads dynamically in the interactive host.                                                                           |
| `games/bof3/systems` (`bof3_gameplay`, `bof3_systems`)                                                                                                                  | Layer 2 (`systems`): story-independent, GPU-free, platform-free C++23 mechanics and formula policies covering `core/` (`RulePipelines`), `party/`, `field/`, `battle/`, and `world/`.                                                                                                                                                                                                     | Depends on `engine_scalars` (standalone `bof3_gameplay`) or `engine_core`/`engine_sim` (`bof3_systems`). Never includes `runtime/` or `bridge/`.                                                           |
| `games/bof3/runtime` (`psyq_compat`, `bof3_psx_runtime`, `bof3_psx_gpu`)                                                                                                | Layer 3 (`runtime`): fixed-width PsyQ compatibility headers, PSX memory/bus/CD-ROM/XA/MDEC/SPU/memory-card/snapshot runtime (`compat/`), and GP0/scene primitive interface (`gpu/`).                                                                                                                                                                                                      | Depends on `engine_core` and vendored `minicoro`/`sha1`/`psyz`. Isolated strictly inside `games/bof3/`.                                                                                                    |
| `games/bof3/bridge` (`bof3_code`, `bof3_decomp_bridge`, `bof3_game`)                                                                                                    | Layer 4 (`bridge`): builds native `bof3-decomp` gameplay (`native_game_widescreen`), `DecompGameHost`, `VideoBridge`, `SceneTransitionController`, `EmiLoader`, `ModHookBridge`, `TextI18nBridge`, `UiRmlBridge`, and `DevBridge`, exported as `game.so`.                                                                                                                                 | Top game layer (`systems` + `runtime` -> `bridge`). Exports only `engine_game_module_get_api` behind the `GameModuleApi` contract.                                                                         |
| `games/bof3/packs`, `games/bof3/tools`, `tools`                                                                                                                         | Sample data packs and authoring, validation, replay, and cooking tools.                                                                                                                                                                                                                                                                                                                   | Tools consume public SDK/gameplay contracts and published files; never a runtime dependency of the engine or game module.                                                                                  |

**Ownership rules.** A single component owns each mutable value. Per-instance runtime state belongs to `sim::SimRuntime` and domain `core::memory::SlotMap` tables; host services stay in the host; provider state stays behind the session adapter; mod state is published as a validated snapshot. Cross-boundary calls use explicit value types or C function tables, not shared globals. A helper receives the state it mutates; a public umbrella keeps include paths stable while private implementation files stay small and named for their responsibility. Prefer extending an existing cohesive module over adding a pass-through wrapper; split only when a file or type has a distinct responsibility or an independently testable boundary. The [layer-hygiene check](../../cmake/CheckLayerHygiene.cmake), its [nested-folder fixtures](../../cmake/tests/layer_hygiene.cmake), and the [dependency-graph check](../../cmake/CheckDependencyGraph.cmake) enforce the direction. Every new module must name its owner and replacement seam in this table or its module guide.

Source trees follow the same domain ownership: `engine/core/{format,image,jobs,json,log,math,memory,raii,random,rules,save,toml,vfs,video,zip,zstd}`, `engine/platform/{linux,macos,android,posix,win32,emscripten,stub,fs,iso,zip,sdl,watch}`, `engine/rhi/{common,null,sdl_gpu,webgl2}`, `engine/sim/{module,physics,scaling,script}`, `engine/modding/pack`, `engine/client/{audio,editor,render,settings,shaders,ui,updater}`, and `games/bof3/{assets,systems,runtime,bridge}`. A new file belongs in the owning domain folder; PS1 binary decoding stays isolated under `games/bof3/assets/formats/` and `games/bof3/assets/import/`.

<!-- dependencies -->

### Engine and hosts

```mermaid
flowchart LR
    engine_archive --> engine_io
    engine_client --> engine_platform
    engine_client --> engine_rhi
    engine_client --> engine_sim
    engine_client --> engine_slang
    engine_core --> engine_io
    engine_core --> engine_math
    engine_core --> engine_platform_os
    engine_core --> engine_text_codecs
    engine_io --> engine_primitives
    engine_math --> engine_scalars
    engine_modding --> engine_core
    engine_modding --> engine_game_sdk
    engine_modding --> engine_pack
    engine_net --> engine_core
    engine_paths
    engine_platform --> engine_archive
    engine_platform --> engine_platform_os
    engine_platform_host --> engine_core
    engine_platform_os --> engine_paths
    engine_platform_os --> engine_primitives
    engine_primitives --> engine_raii
    engine_primitives --> engine_scalars
    engine_raii
    engine_rhi --> engine_core
    engine_rhi_null --> engine_rhi_null_objects
    engine_rhi_null_objects --> engine_core
    engine_scalars
    engine_scaling --> engine_scalars
    engine_scaling_toml --> engine_scaling
    engine_scaling_toml --> engine_text_codecs
    engine_sim --> engine_core
    engine_sim --> engine_game_sdk
    engine_slang --> engine_platform_host
    engine_text_codecs --> engine_primitives
    host_android_bridge --> engine_core
    host_desktop --> engine_client
    host_desktop --> engine_modding
    host_headless --> engine_modding
    host_headless --> engine_platform
    host_headless --> engine_rhi_null
    host_headless --> engine_sim
    host_launcher --> engine_client
    engine_game_sdk(["engine_game_sdk"])
    engine_pack(["engine_pack"])
```

### SDK and packs

```mermaid
flowchart LR
    bof3_codecs_abi --> bof3_sdk_modern_abi
    bof3_codecs_abi --> engine_archive
    bof3_codecs_abi --> engine_core
    bof3_codecs_abi --> engine_io
    bof3_codecs_abi --> engine_text_codecs
    bof3_sdk_modern_abi
    engine_editor_ffi --> engine_client
    engine_editor_ffi --> engine_core
    engine_editor_ffi --> engine_game_sdk
    engine_editor_ffi --> engine_io
    engine_editor_ffi --> engine_modding
    engine_editor_ffi --> engine_platform
    engine_editor_ffi --> engine_primitives
    engine_editor_ffi --> engine_sim
    engine_game_sdk
    engine_pack --> engine_io
    engine_pack --> engine_primitives
    engine_pack --> engine_text_codecs
    engine_sdk --> engine_pack
    engine_sdk --> engine_sdk_api
    engine_sdk_api --> engine_core
    engine_sdk_api --> engine_game_sdk
    engine_sdk_api --> engine_primitives
    engine_sdk_api --> engine_sim
    engine_sdk_client --> engine_client
    engine_sdk_client --> engine_sdk_api
    engine_sdk_client --> engine_slang
    engine_archive(["engine_archive"])
    engine_client(["engine_client"])
    engine_core(["engine_core"])
    engine_io(["engine_io"])
    engine_modding(["engine_modding"])
    engine_platform(["engine_platform"])
    engine_primitives(["engine_primitives"])
    engine_sim(["engine_sim"])
    engine_slang(["engine_slang"])
    engine_text_codecs(["engine_text_codecs"])
```

### Game modules and standalone libraries

```mermaid
flowchart LR
    bof3_code
    bof3_codecs --> engine_core
    bof3_codecs --> engine_io
    bof3_codecs --> engine_primitives
    bof3_data --> bof3_formats
    bof3_data --> content_localization
    bof3_data --> engine_core
    bof3_data --> engine_sim
    bof3_decomp_bridge --> bof3_code
    bof3_decomp_bridge --> bof3_psx_gpu
    bof3_decomp_bridge --> bof3_view
    bof3_decomp_bridge --> psyq_compat
    bof3_field_assets --> bof3_formats
    bof3_field_assets --> bof3_schema
    bof3_game --> bof3_decomp_bridge
    bof3_gameplay --> engine_scalars
    bof3_modern_game --> bof3_view
    bof3_psx_gpu --> bof3_psx_runtime
    bof3_psx_runtime --> engine_core
    bof3_schema --> bof3_gameplay
    bof3_schema --> engine_sdk_api
    bof3_sim_battle --> bof3_data
    bof3_sim_battle --> bof3_sim_rules
    bof3_sim_field --> bof3_gameplay
    bof3_sim_field --> bof3_sim_party
    bof3_sim_field --> bof3_sim_world
    bof3_sim_minigames --> bof3_data
    bof3_sim_minigames --> bof3_sim_rules
    bof3_sim_party --> bof3_data
    bof3_sim_party --> bof3_sim_rules
    bof3_sim_rules --> bof3_systems
    bof3_sim_world --> bof3_data
    bof3_sim_world --> bof3_sim_rules
    bof3_systems --> engine_core
    bof3_systems --> engine_sim
    bof3_view --> bof3_field_assets
    bof3_view --> bof3_sim_battle
    bof3_view --> bof3_sim_field
    bof3_view --> bof3_sim_minigames
    bof3_view --> engine_modding
    psyq_compat
    bof3_formats(["bof3_formats"])
    content_localization(["content_localization"])
    engine_core(["engine_core"])
    engine_io(["engine_io"])
    engine_modding(["engine_modding"])
    engine_primitives(["engine_primitives"])
    engine_scalars(["engine_scalars"])
    engine_sdk_api(["engine_sdk_api"])
    engine_sim(["engine_sim"])
```

### Content and retail adapters

```mermaid
flowchart LR
    bof3_codecs_psx --> bof3_codecs
    bof3_codecs_psx --> bof3_formats
    bof3_codecs_psx --> bof3_sdk_legacy_psx_abi
    bof3_codecs_psx --> engine_core
    bof3_codecs_psx --> engine_io
    bof3_codecs_psx --> engine_platform
    bof3_emi --> bof3_formats
    bof3_emi --> bof3_gameplay
    bof3_emi --> engine_io
    bof3_formats --> content_localization
    bof3_formats --> engine_primitives
    bof3_importer --> bof3_codecs
    bof3_importer --> bof3_emi
    bof3_importer --> bof3_field_assets
    bof3_importer --> bof3_schema
    bof3_importer --> engine_core
    bof3_importer --> engine_game_sdk
    bof3_importer --> engine_pack
    bof3_importer --> engine_paths
    bof3_importer --> engine_platform
    bof3_sdk_legacy_psx_abi
    content_data --> engine_scalars
    content_data --> engine_text_codecs
    content_localization --> engine_scalars
    openbof_ffi --> bof3_formats
    bof3_codecs(["bof3_codecs"])
    bof3_field_assets(["bof3_field_assets"])
    bof3_gameplay(["bof3_gameplay"])
    bof3_schema(["bof3_schema"])
    engine_core(["engine_core"])
    engine_game_sdk(["engine_game_sdk"])
    engine_io(["engine_io"])
    engine_pack(["engine_pack"])
    engine_paths(["engine_paths"])
    engine_platform(["engine_platform"])
    engine_primitives(["engine_primitives"])
    engine_scalars(["engine_scalars"])
    engine_text_codecs(["engine_text_codecs"])
```

<!-- /dependencies -->

## Runtime ownership and execution order

The [client](../../hosts/client/main.cpp) owns the window, scheduling deadlines, devices and load order. Each [runtime](../../engine/sim/runtime.hpp) owns a memory context, event storage, rules, host bridge, and scheduler. The [game host](../../engine/sim/module/game_host.cpp) borrows that runtime and chooses one module entry point. The module supplies decisions. The following trace covers a normal client tick with the campaign adapter. A standalone module skips the provider calls.

```mermaid
sequenceDiagram
    participant H as Client
    participant W as SimRuntime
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

The last column describes acceptance criteria. Keep a plain value type for a single representation. A runtime interface earns its cost when the caller really selects a provider, as it does for a file source. A typed callback with explicit context suffices for one replaceable decision. The independent module boundary uses a sized C table so it can cross compilers and allocation domains.

### Threads, lifetimes and shutdown

- The simulation thread controls the registry, input, script VM and the order in which effects become visible. Give independent systems separate [random streams](../../engine/core/random/rng.hpp). Capture each stream with its owning state. Preserve the provider's original draw order while matching a migrated rule.
- The [job system](../../engine/core/jobs/jobs.hpp) can steal work. Workers may read immutable inputs and produce owned outputs. When order affects a tick, commit results in request order at the phase boundary. A completed job cannot use a retired module's function pointer.
- In the BOF3 module, hardware SPU voice mixing, reverb, and CD-XA streams run inside [SPU](../../games/bof3/runtime/compat/spu/spu.h) and push stereo PCM spans across the flat `EngineAudio` sub-table from [DecompGameHost](../../games/bof3/bridge/host/decomp_module_host.cpp). [Media](../../hosts/client/media_playback.cpp) buffers these for the device. Keep register writes and snapshot capture on the simulation side. A second worker may prepare immutable samples. It must never borrow a live guest pointer.
- Quiesce work, stop callbacks and release their inputs before destroying an owner. Unload the game before destroying its world and release provider-owned content before closing its adapter. A campaign module can hand over control only at a resumable state. Ctrl+F6 reloads mutable content. Ctrl+F7 replaces the game module from a shadow copy.

### What informed these choices

| Reference                                                                                                                                            | Practice and local decision                                                                                                                                                                                                                                    |
| ---------------------------------------------------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| [Factorio data lifecycle](https://lua-api.factorio.com/latest/auxiliary/data-lifecycle.html)                                                         | Factorio applies each prototype round across mods before proceeding. The SDK follows this ordering and validates the frozen result before control code runs. Use stable IDs to carry state between generations.                                                |
| [Defold application lifecycle](https://defold.com/manuals/application-lifecycle/)                                                                    | Defold names message dispatch points in its update loop. OpenBOF flushes after each simulation phase. Re-entrant queued work waits for a later flush so a handler cannot recursively run a whole phase.                                                        |
| [Solarus quest layout](https://docs.solarus-games.org/files-specs/) and [map definitions](https://docs.solarus-games.org/files-specs/map-data-file/) | Solarus uses a directory or an archive for a quest and describes initial map entities separately from dynamic spawns. Keep editable field pack sources separate from runtime snapshots. Preview and export should pass through the same mounted record reader. |
| [Godot server handles](https://docs.godotengine.org/en/stable/tutorials/performance/using_servers.html)                                              | A server resource ID alone does not keep its owning resource alive. Keep GPU handles out of saved game state and retain the resources through submission.                                                                                                      |
| [SDL audio callbacks](https://wiki.libsdl.org/SDL3/SDL_AudioStreamCallback) and [application paths](https://wiki.libsdl.org/SDL3/SDL_GetBasePath)    | An audio callback may run on another thread. Bound its work and send prepared data. Resolve bundled module defaults from the platform's application path in the client. Headless loading stays independent of SDL.                                             |

### Performance evidence

The [release benchmark suite](../../benchmarks/bench_main.cpp) measures hot paths across arenas, SIMD math, `SlotMap`, SPU audio, MDEC decoding, and scaling (`make bench`). Historical archive scaling medians on an 8 MiB synthetic dataset (256 files of 32 KiB each, excluding mount time, matching checksums across worker counts):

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
[`engine/core/scalars.hpp`](../../engine/core/scalars.hpp)
in independent C++ code. The engine exports the same types through `core`.
Game code includes [`bof3/rules/types.hpp`](../../games/bof3/assets/schema/types.hpp) and can use
`i32`, `u64`, `f32`, `f64`, `usize` and `isize` in the `bof3` namespace. The installed
Gameplay package ships both headers. The C module interface keeps its C integer and size types.

Widths describe data representation. For example, a file reader decodes a little-endian `u16`
item ID into the model's wider type. It checks bounds before narrowing during export. A vector
index uses `usize`. Use `isize` for signed pointer differences. The AST rules check fixed-width
and size spellings across first-party C++ and require explicit numeric widths in BOF3 gameplay.

## Public contracts

The engine exposes subsystems under flat namespaces (`core`, `io`, `platform`, `rhi`, `slang`, `audio`, `media`, `anim`, `physics`, `sim`, `client`) and the SDK exports C++ contracts under `openbof` / `sdk::modding`. Game policies live under `bof3`. Use the narrowest target that provides the required contract. For example, an importer that produces interleaved samples uses [AudioClip](../../engine/core/audio_clip.hpp). Only a consumer that plays the samples needs [the mixer](../../engine/client/audio/audio.hpp).

| Namespace         | Public header contract                                                                                                                                           | Isolated backend (`.cpp` only)                                                                                                                                              | CMake seam / toggle                                    |
| ----------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------ |
| `core`            | `engine/core/{types,strings,clock,crash_report,sha256,achievements}.hpp`, `engine/core/{raii,memory,jobs,log,random,format}/`                                    | Portable C++23 core, `mimalloc` (allocator), Wuffs (SHA-256), optional Tracy                                                                                                | `cmake/Vendors.cmake`, `ENABLE_TRACY`                  |
| `io` / `platform` | `engine/core/{vfs,save,zip}/*.hpp`, `engine/platform/{constants,os,vm,dynlib,udp_socket,paths,system_fonts}.hpp`, `engine/platform/{fs,iso,zip,sdl,watch}/*.hpp` | Per-OS folders (`linux/`, `macos/`, `android/`, `posix/`, `win32/`, `emscripten/`, `stub/`) via `engine_platform_os`, `engine_platform`, `engine_platform_host`             | `ENGINE_BUILD_PLATFORM`, `ENGINE_BUILD_CLIENT`, `ZLIB` |
| `engine::rhi`     | `engine/rhi/rhi.hpp` (opaque handles, no GPU or window headers)                                                                                                  | `null/*.cpp`, `sdl_gpu/*.cpp`, or `webgl2/*.cpp` (SDL3 `SDL_GPU`)                                                                                                           | `ENGINE_RHI_BACKEND=null\|sdl_gpu`                     |
| `engine::audio`   | `engine/client/audio/audio.hpp` (`SoundWorld`, `AudioClip`, C-ABI `AudioSynthNode`)                                                                              | System `miniaudio` + `vorbisfile`/`opusfile` + `SDL_AudioStream`                                                                                                            | `pkg-config miniaudio`, `sdl3`                         |
| `engine::media`   | `engine/core/format/format.hpp`, `engine/core/format_adapters.hpp` (`core::format::*`, `IMovieSource`, `OpenMovie`)                                              | **Wuffs** (`wuffs-v0.4.c`) PNG/JPEG/BMP/GIF/TGA/WebP/QOI + guarded `stb_image` fallback; vendored `cgltf`; built-in KTX2; `dav1d` + `libopus` WebM                          | `cmake/Vendors.cmake`, `pkg-config dav1d opus`         |
| `engine::physics` | `engine/sim/physics.hpp` (`PhysicsWorld`, `Heightfield`, `CharacterBody`, `RigidBodyDesc`, `Raycast`, `OverlapAabb`)                                             | Vendored **Box3D** (Erin Catto, C17 MIT) in `physics.cpp` with deterministic fallback                                                                                       | `cmake/Vendors.cmake`, `ENABLE_BOX3D=ON\|OFF`          |
| `engine::anim`    | `engine/sim/anim.hpp` (`SkeletonDesc`, `AnimClip`, `PoseBuffer`, `SampleClip`, `BlendPoses`, `ComputeModelMatrices`)                                             | Built-in deterministic TRS/SLERP sampler and hierarchy solver in `anim.cpp`                                                                                                 | Built-in                                               |
| `engine::sim`     | `engine/sim/{runtime,scheduler,event_bus,event_queue,game_host,host_bridge,luau_host,rule_pipeline,rewind,physics,anim,spatial_hash}.hpp`                        | `SimRuntime`, `core::memory::SlotMap`, Luau `0.751`, Zstd                                                                                                                   | `cmake/Vendors.cmake`                                  |
| `engine::client`  | `engine/client/{render,audio,ui,settings,updater,editor}/*.hpp` (`IOverlayHost` / `OverlayHost`)                                                                 | SDL3, encapsulated RmlUi 6.3 (`overlay_host_rml.cpp`, `overlay_rml_*.cpp`), HarfBuzz, FreeType, `SettingsRegistry`, `PageRegistry`, `VisualFxSystem`, `WeatherParticlePool` | `pkg-config sdl3 harfbuzz freetype2`                   |
| `sdk::*`          | `sdk/{abi,cpp,content,ffi}/` (game-independent `sdk::content` / `sdk::l10n`)                                                                                     | C11 `EngineServices` / `GameModuleApi` ABI + TOML/mod loaders                                                                                                               | `engine_sdk`                                           |
| `bof3::*`         | Strictly inside `games/bof3/` (`game.so` + optional `bof3_importer.{dll,so,dylib}`)                                                                              | Dynamic game module loaded via `dlopen` (no SDL3 linkage)                                                                                                                   | Always dynamic                                         |

## Engine subsystems

### `engine/core`

Portable types, virtual filesystems, memory arenas, threading, cryptography, achievements seam, save archives, and format decoding. No SDL3, GPU, or windowing dependencies.

| Component                | Files                                                                                                                                                                                      | Responsibility                                                                                                                                                                                          |
| ------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Portable core and VFS    | `engine/core/{vfs,zip,save}/`                                                                                                                                                              | Fixed-width types, FNV-1a 64-bit hash, versioned pack graph, virtual mounts (memory, ZIP), `io::SaveArchive` (`.mcr`/`.mcd`/`.srm` bridge).                                                             |
| Memory arenas            | [`arena.hpp`](../../engine/core/memory/arena.hpp), [`context.hpp`](../../engine/core/memory/context.hpp), [`heap_box.hpp`](../../engine/core/memory/heap_box.hpp)                          | `core::memory::Arena` (OS virtual memory or fixed buffer), `ArenaTemp`, thread-local `Scratch()`, double-buffered `FrameArena`, `MemoryContext`, `HeapBox<T>`.                                          |
| UTF-8 strings            | [`strings.hpp`](../../engine/core/strings.hpp)                                                                                                                                             | `StrID` (8 B FNV-1a), `StrView`/`ZStrView`, `SmallStr<N>`/`Str`, `TextID`, `StringInterner`.                                                                                                            |
| Jobs, clock, RNG, dynlib | [`jobs.hpp`](../../engine/core/jobs/jobs.hpp), [`clock.hpp`](../../engine/core/clock.hpp), [`rng.hpp`](../../engine/core/random/rng.hpp), [`dynlib.hpp`](../../engine/platform/dynlib.hpp) | Lock-free worker pool, monotonic `FrameClock` (clamped at 0.25s) and `FixedStepClock`, deterministic `RNGHub`, cross-platform `platform::os::DynLib`.                                                   |
| Scope guards             | [`raii.hpp`](../../engine/core/raii/raii.hpp)                                                                                                                                              | Standalone `core::raii` (`ScopeExit`, `ScopeFail`, `ScopeSuccess`, `UniqueResource`, `ScopedValue`, `ScopedCounter`).                                                                                   |
| SHA-256                  | [`sha256.hpp`](../../engine/core/sha256.hpp)                                                                                                                                               | Wuffs-backed `core::SHA256Hasher` (opaque implementation pointer hides Wuffs headers).                                                                                                                  |
| Format decoders          | [`format.hpp`](../../engine/core/format/format.hpp), [`format_adapters.hpp`](../../engine/core/format_adapters.hpp)                                                                        | Unified `core::format` interface: PNG/JPEG/BMP/GIF/TGA/WebP/QOI (`wuffs` + guarded `stb_image`), KTX2, glTF 2.0 (`cgltf`), WebM AV1+Opus (`dav1d` + `libopus`), TOML/JSON/CSV, Markdown (`md4c`), Zstd. |

### Rendering (`engine/rhi`, `engine/client`)

- [The RHI](../../engine/rhi/rhi.hpp) selects one backend at link time with `ENGINE_RHI_BACKEND`. Use `null` for headless tests or `sdl_gpu` for SDL3. Public handles carry an index and generation. Device pools own native resources. Window pointers stay opaque.
- Query `Device::capabilities()` before preparing a draw. Both backends support 16-bit and 32-bit indices, instancing, scissor rectangles and single-channel R8 masks. A buffer offset counts bytes, `first_index` counts indices and `vertex_offset` counts vertices. The [shared checks](../../engine/rhi/draw.hpp) validate buffer ranges. Callers must also ensure the index values address valid vertices. Use one color attachment for portable draws.
- Each shader stage supports four uniform slots. Use up to 64 bytes per slot for portability. The [Vulkan readback tests](../../engine/rhi/tests/gpu_render_test.cpp) show the same transform and tint in two slots per stage. SDL_GPU binds separate uniform blocks. Check the return values of binding and indexed draw commands before submitting more work.
- **Shader compilation (`engine_slang` in `engine/rhi/`):** Compiles and validates shaders and pairs with `Device::ComputePsoKey` / `LoadPsoCache` / `ExportPsoCache`.
- **Client presentation (`engine/client/`):** [`frame_graph.hpp`](../../engine/client/render/frame_graph.hpp) (pass scheduling and barrier derivation), [`interpolation.hpp`](../../engine/client/render/interpolation.hpp) (60 Hz simulation to 120+ Hz display interpolation), [`ui.hpp`](../../engine/client/ui/ui.hpp) (Flexbox layout and 13-language HarfBuzz/FreeType text shaping), and [`platform.hpp`](../../engine/client/editor/platform.hpp) (SDL3 window and input).

### `audio` (`engine/client/audio/audio.hpp`)

- **Lock-free game / audio boundary:** [`SoundWorld`](../../engine/client/audio/audio.hpp) accepts `PlayClip`, `SetListener`, `AttachSynthNode`, and `DetachSynthNode` on the game thread and pushes `AudioCommand` structs into a single-producer, single-consumer ring buffer (`SpscRingBuffer<AudioCommand, 1024>`, 64-byte cache-line aligned acquire/release atomics, TSan-clean).
- The real-time callback must avoid heap allocations, blocking locks and system calls. Apply the same rule to every registered synth.
- The client uses miniaudio to decode WAV, FLAC and MP3 to float32 PCM. Vorbis and Opus support depend on installed decoders. The [stereo mixer](../../engine/client/audio/simd.cpp) uses a portable, compiler-vectorizable loop. `AudioSynthNode` supplies the versioned C callback. SDL owns the device stream.

### `vfs` (`engine/core/vfs/`, `engine/core/save/`)

- **Layered mounts:** [`AsyncVFS`](../../engine/core/vfs/async_vfs.hpp) wraps `io::Vfs` so every `ReadAsync()` and bounded-chunk `StreamAsync()` runs strictly on `JobSystem` worker threads.
- **Deterministic provenance:** `AsyncVFS::ResolveProvenance(virtual_path)` returns the highest-priority `pack_id` that owns any path (loose dev folder > mods in topological order > DLC > base pack).
- **Compression, saves, and hot reload:** Built-in Zstd helpers (`ZstdCompress` / `ZstdDecompress` with a `256 MiB` default zip-bomb safety cap), [`SaveArchive`](../../engine/core/save/archive.hpp), platform-independent `IFileWatcher`, and [`AssetSystem`](../../engine/core/asset_store.hpp) (uncapped deduplicating ref-counted residency cache with `Invalidate(asset_id)` for live asset reload).

### `logging` and diagnostics

- **Structured logging ([`engine/core/log/log.hpp`](../../engine/core/log/log.hpp)):** Per-channel, thread-safe logging (`LogChannel`, `LogLevel`, `LogRecord`, `ApplyLogFilter`, `LogEmit`, `SetLogFile`, `SetStructuredLogSink`) with a lock-free fast path on filtered messages and zero heap allocations for lines `<= 512 B`. Exposed across the C module ABI via `EngineServices::log_write` and `EngineServices::log_should_emit`, and wired to Luau `log.*` (`LogChannel::Mods`).
- **CLI log controls ([`hosts/client/main.cpp`](../../hosts/client/main.cpp)):** `-v/--verbose`, `-q/--quiet`, `--log-level (error|warn|info|debug|trace or channel=level)`, and `--log-file PATH`.
- **Privacy-safe crash/diagnostic bundler ([`engine/core/crash_report.hpp`](../../engine/core/crash_report.hpp)):** `SanitizeCrashText()` scrubs user home paths and caller-supplied `private_roots`/`sensitive_tokens`; `CreateCrashBundle()` emits `<bundle_id>.share.zip` + `<bundle_id>.ISSUE.md` with strict attachment allowlisting (never bundles saves or disc binaries) and last-5 retention pruning.

### `physics` (`engine::physics`: [`physics.hpp`](../../engine/sim/physics.hpp))

- **Game-independent 3D physics interface:** Exposes `PhysicsWorld`, `Heightfield`, `Aabb`, `CharacterBody`, `RigidBodyDesc` (static/kinematic/dynamic spheres, capsules, boxes), `Raycast()`, `OverlapAabb()`, and bit-exact `Snapshot()` / `Restore()`.
- **Box3D backend (`third_party/box3d`, MIT C17):** Erin Catto's Box3D handles 3D rigid bodies, heightfield collision shapes, BVH raycasts, and AABB overlap queries. `<box3d/box3d.h>` is isolated strictly inside [`engine/sim/physics/physics.cpp`](../../engine/sim/physics/physics.cpp) behind an opaque implementation pointer, configured by [`cmake/Vendors.cmake`](../../cmake/Vendors.cmake) (`ENABLE_BOX3D=ON` by default, with a built-in deterministic fallback when `ENABLE_BOX3D=OFF`).

### Events and scheduling (`engine/sim`)

A world owns one [event bus](../../engine/sim/event_bus.hpp). Both `world.events()` and `world.event_bus()` use its [queue](../../engine/sim/event_queue.hpp). Publish on the simulation thread. A job returns data to its owner, who can publish it at a phase boundary. The audio callback never enters the bus.

| Call                                              | Delivery                         | Lifetime                                                            |
| ------------------------------------------------- | -------------------------------- | ------------------------------------------------------------------- |
| `emit<E>` or `enqueue`                            | FIFO per type at the next flush  | The queue owns the value.                                           |
| `trigger<E>`                                      | Immediate, in subscription order | The event is borrowed for this call.                                |
| `connect<E, Method>` or `subscribe<E>` on the bus | Both paths                       | Keep the returned `EventSubscription` until the subscriber is done. |
| `subscribe<E>` on the queue                       | Both paths                       | Retain its ID for explicit `unsubscribe`.                           |

A flush swaps all channels before calling any handlers. An event emitted by a handler waits for the next barrier, including the first event of a newly seen type. A handler can unsubscribe itself or another listener. A new subscription starts with the next delivery. A throwing handler consumes its event and leaves later events queued. Nested flush, clear and reserve calls fail during dispatch. Reserve channel capacity before the first tick for allocation-free steady delivery of fixed-size values.

[ConnectionGroup](../../engine/sim/event_bus.hpp) owns bus subscriptions and callback handles. Disconnect a module’s callbacks before unloading its code. C++ consumers use `runtime.EventsBus()` and retain their subscriptions. The flat C ABI continues to use POD events.

[PhaseScheduler](../../engine/sim/scheduler.hpp) flushes after every phase in this order.

```text
PreSim → Input → Sim → Rules → Physics → PostSim → RenderPrep
```

A system has one base callback. Named override layers can independently change the callback and the enabled flag. The last applicable layer in ascending `(order, owner)` order wins for each field. Removing a layer restores the previous behavior. Removing a base leaves overrides dormant until it returns. Each change resolves the effective function once. Tick invokes that function without scanning overrides. The scheduler rejects structural changes during dispatch and defers destruction of retiring callbacks.

A [rule pipeline](../../engine/sim/rule_pipeline.hpp) is a synchronous decision. Its context type is fixed on first registration. Rules run in ascending `(stage, priority, owner, id)` order. Cancellation skips subsequent Before and Resolve rules. All After rules observe cancellation and cannot undo it.

### `scripting` (`engine/sim/luau_host.hpp`)

Sandboxed Luau `0.751` host (`LuauHost`) embedded in `libengine_sim`:

- **Quotas:** Custom allocator enforces `max_memory_bytes = 64 MiB`; interrupt callback aborts runaway scripts after `max_interrupt_ticks = 200,000`. `require` blocks absolute paths, `..`, and drive prefixes.
- Scripts use `data.*`, `events.*`, `rules.*`, `systems.*`, `saves.*`, `ui.*`, `log.*`, and `game.*`. Creating script tables, registering callbacks and serializing saves can allocate. Keep frequent numerical work in the native policy. The [generated declarations](../../sdk/luau/engine.d.luau) describe the script interface.

## BOF3 game subsystems (`games/bof3/`)

[`games/bof3/CMakeLists.txt`](../../games/bof3/CMakeLists.txt) builds a single `GameModuleApi` shared library (`game.so`, see [`client.md`](client.md)):

- **BOF3 module ([`games/bof3/bridge/host/game_module.cpp`](../../games/bof3/bridge/host/game_module.cpp), [`games/bof3/bridge/host/decomp_module_host.cpp`](../../games/bof3/bridge/host/decomp_module_host.cpp)):** Runs the compiled `bof3-decomp` native gameplay inside a single `GameModuleApi` shared library with its own `SimRuntime`, `VideoBridge`, PSX compatibility runtime (CD-ROM/XA/MDEC/SPU/memory card/snapshots), live Luau modding via [`RulePipelines`](../../games/bof3/systems/core/rule_pipelines.hpp) and [`mod_hook_bridge.hpp`](../../games/bof3/bridge/ext/mod_hook_bridge.hpp), localization via [`text_i18n_bridge.hpp`](../../games/bof3/bridge/ext/text_i18n_bridge.hpp), and single-skin document UI synchronization via [`ui_rml_bridge.hpp`](../../games/bof3/bridge/ext/ui_rml_bridge.hpp).

| Subsystem         | Core files                                                                                                                                                                                                                                                                                                                                                                                                 | Responsibility                                                                                                                 |
| ----------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------ |
| Module entry      | [`game_module.cpp`](../../games/bof3/bridge/host/game_module.cpp), [`decomp_module_host.hpp`](../../games/bof3/bridge/host/decomp_module_host.hpp), [`decomp_module_host.cpp`](../../games/bof3/bridge/host/decomp_module_host.cpp), [`native_runtime.hpp`](../../games/bof3/bridge/state/native_runtime.hpp)                                                                                              | `GameModuleContract` entry point, `DecompGameHost` lifecycle, overlay activation registry, telemetry, and fingerprinted state. |
| Video and scene   | [`video_bridge.hpp`](../../games/bof3/bridge/video/video_bridge.hpp), [`scene_hooks.hpp`](../../games/bof3/bridge/scene/scene_hooks.hpp), [`scene_classifier.hpp`](../../games/bof3/bridge/scene/scene_classifier.hpp), [`scene_transition.hpp`](../../games/bof3/bridge/scene/scene_transition.hpp), [`video.h`](../../games/bof3/runtime/gpu/video.h), [`scene.h`](../../games/bof3/runtime/gpu/scene.h) | Translates GP0/VRAM frames, ordering-table buckets, painted shadows, and world lights into OpenBOF's Vulkan HD-2D render ABI.  |
| PSX runtime       | [`console.h`](../../games/bof3/runtime/compat/bus/console.h), [`spu.h`](../../games/bof3/runtime/compat/spu/spu.h), [`disc.h`](../../games/bof3/runtime/compat/cdrom/disc.h), [`snapshot.h`](../../games/bof3/runtime/compat/state/snapshot.h)                                                                                                                                                             | Isolated PSX bus, coroutine kernel, CD-ROM/XA/MDEC streaming, 24-voice SPU + reverb, memory cards, and CRC-checked snapshots.  |
| Modding and hooks | [`mod_hook_bridge.hpp`](../../games/bof3/bridge/ext/mod_hook_bridge.hpp), [`hook_bridge.hpp`](../../games/bof3/bridge/ext/hook_bridge.hpp), [`rule_pipelines.hpp`](../../games/bof3/systems/core/rule_pipelines.hpp), [`rule_pipelines.cpp`](../../games/bof3/systems/core/rule_pipelines.cpp)                                                                                                             | Generated decomp mod hook table, Stage 1/2 VFS Luau runtime, 16 allocation-free formula pipelines, and `--vanilla` bypass.     |
| UI and locale     | [`ui_rml_bridge.hpp`](../../games/bof3/bridge/ext/ui_rml_bridge.hpp), [`text_i18n_bridge.hpp`](../../games/bof3/bridge/ext/text_i18n_bridge.hpp), [`ui_art.hpp`](../../games/bof3/assets/schema/ui_art.hpp)                                                                                                                                                                                                | Live RmlUi data bindings, single-authority `HOOK_UI_SUPPRESS` sync, and UTF-8 `LocalizationCatalog` dialogue hook routing.     |
| EMI and dev tools | [`emi_bridge.hpp`](../../games/bof3/bridge/ext/emi_bridge.hpp), [`dev_bridge.hpp`](../../games/bof3/bridge/host/dev_bridge.hpp), [`extended_state.hpp`](../../games/bof3/bridge/state/extended_state.hpp)                                                                                                                                                                                                  | Virtual EMI archive overrides, dev command dispatch (`lang`, `vanilla`, mod reload), and extended module state persistence.    |
| Gameplay rules    | [`combat_formulas.hpp`](../../games/bof3/systems/battle/combat_formulas.hpp), [`character_stats.hpp`](../../games/bof3/systems/party/character_stats.hpp), [`dialogue.hpp`](../../games/bof3/systems/field/dialogue.hpp), [`map_controls.hpp`](../../games/bof3/systems/world/map_controls.hpp)                                                                                                            | Portable GPU-free C++23 gameplay rules and standalone formula policies (`bof3_gameplay`, `bof3_systems`).                      |
| Importer          | `games/bof3/assets/import/`                                                                                                                                                                                                                                                                                                                                                                                | Isolated disc, EMI, and memory-card importer library (`bof3_importer`).                                                        |

## Build and review checks

Run `make hygiene` for paths and includes. Run `cmake -DSELF_TEST=1 -P cmake/Lint.cmake` to exercise the [syntax rules](../../rules/ast-grep) and the [paths where they apply](../../tools/tests/test_architecture.py). Each negative fixture must report the expected rule ID at the expected file. The positive fixtures include legal platform adapters. The [CMake fixtures](../../cmake/tests/layer_hygiene.cmake) also check generated source templates and build target names.

| Boundary           | Contract                                                                                                                                                                                                              |
| ------------------ | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Engine             | Keep game-specific names out of engine paths, source, public symbols, and CMake definitions. The root build owns product names, output filenames, and compatibility aliases.                                          |
| SDK                | Keep the public `openbof` namespace and ABI spellings (`sdk::sdk_*`, `openbof_ffi`). Use game-neutral interfaces. The content corpus test reads the existing `BOF3_DISC_DIR` environment variable.                    |
| `engine/core`      | Core targets have no dependencies on higher layers. I/O consumes core types. Archive parsing reads byte sources. Platform implementations own OS access.                                                              |
| Simulation         | Inject inputs, elapsed time, and RNG streams. Keep filesystem access, processes, render devices, and client namespaces outside the simulation. The async saver measures compression separately from simulation state. |
| Graphics and sound | Only client implementations, client tests, and the `sdl_gpu` backend files may reference SDL symbols. Keep public headers independent. Prepare buffers before device callbacks.                                       |
| Game               | Put game-specific names and rules under `games/bof3`. Keep classic gameplay ceilings in the opt-in pack and fixed storage widths in compatibility adapters. Check shared objects for forbidden dependencies.          |
| Disc formats       | Keep PS1 format headers in `games/bof3/assets/formats/` and `games/bof3/assets/import/` (included only from there and `sdk/ffi/`). Runtime engine, SDK modding, `sdk/content`, and game state use concrete types.     |
| Tests              | Keep tests and test-only generators under the owning component's `tests/` directory. Shared filesystem fixtures use fresh private directories so parallel presets cannot clean up one another's files.                |

`make lint` adds strict Luau, Python, documentation and clang-tidy checks. The active preset determines the translation units in the compile database. Build `all_verify_interface_header_sets` for header self-containment and run each relevant preset for behavior. The [dependency graph](../../cmake/CheckDependencyGraph.cmake) checks link direction separately. Source scans catch direct syntax and selected include patterns. They cannot establish runtime allocation behavior, ownership or arbitrary indirect calls. Keep the allocation tests, sanitizer builds and shared-library checks.
