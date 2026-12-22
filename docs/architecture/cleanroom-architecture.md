# Cleanroom architecture

Canonical overview of the OpenBOF cleanroom engine, runtime contracts, packaging layout, and modding seams. For target-level dependency graphs and generated Mermaid diagrams, see [`subsystems.md`](subsystems.md). For game-module ownership rules, see [`engine-game-contract.md`](engine-game-contract.md). For coding standards and ABI boundaries, see [`../coding-style.md`](../coding-style.md).

## Seven-tier layer pyramid

Dependencies flow strictly downward. Lower tiers never include headers from higher tiers, and the configure-time checks in [`cmake/CheckDependencyGraph.cmake`](../../cmake/CheckDependencyGraph.cmake) and [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake) enforce acyclic boundaries.

| Tier | Path / targets                                                  | Responsibility                                                                                                                         | Allowed dependencies   |
| ---- | --------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------- | ---------------------- |
| 0    | `engine/base` (`engine_scalars`, `engine_base`, `engine_io`)    | Portable scalar aliases, arenas, flat pools, `JobSystem`, `AsyncVFS`, `AssetStore`, `RNGHub`, `SaveArchive`, `FormatAdapterRegistry`.  | Standard library only  |
| 1    | `engine/rhi`, `engine/slang`, platform seams in `engine/client` | Device-independent GPU, shader compilation, window, input, and audio backends (`SDL_GPU`, `null`, `WebGL2`, `miniaudio`/SDL audio).    | Tier 0                 |
| 2    | `engine/sim` (`sim`)                                            | Deterministic fixed-timestep simulation, `SimWorld`, EnTT registry, `HostBridge`, `GameHost`, `ReflectionCatalog`, `EventBus`, rules.  | Tier 0, `sdk/abi`      |
| 3    | `engine/client` (`engine_client`)                               | Frame graph, post-FX and weather presets, `FontHQ` upscaler, `DevConsole`, `DevInspector`, reactive UI documents, mod store FSMs.      | Tiers 0, 1, 2          |
| 4    | `sdk/` (`sdk/abi`, `sdk/pack`, `sdk/modding`, `sdk/ffi`)        | Public C/C++ contracts, `.pk4` packaging, mod loader and Luau bridge, and C11 shared libraries (`openbof_ffi`, `openbof_editor_host`). | Tiers 0 to 3 as needed |
| 5    | `games/<game>` (`games/bof3`, `games/sandbox`)                  | Loadable cleanroom game modules, pure gameplay rules, dialogue/save systems, and isolated retail format importers.                     | Tiers 0 to 4           |
| 6    | `engine/hosts/*`, external Studio and CLI consumers             | Composition roots (`openbof_client`, `openbof_headless`) and external tools consuming the narrow C11 `openbof_ffi`/`editor_host` ABIs. | Tiers 0 to 5 (or ABI)  |

```text
Tier 6: Hosts, CLIs, Studio (C11 ABI consumers)
Tier 5: Games (games/bof3, games/sandbox)
Tier 4: SDK (abi, pack, modding, ffi / editor_host)
Tier 3: Client (presentation, presets, UI, dev tools)
Tier 2: Sim (deterministic world, rules, EventBus, snapshots)
Tier 1: Platform & RHI (GPU, audio, window, input, shaders)
Tier 0: Base (core, io, jobs, VFS, AssetStore, SaveArchive)
```

## Coordinate and determinism contract

- **Coordinate space:** right-handed world space with Y up and meter-scale floating-point coordinates. Retail PS1 fixed-point coordinates and orientation convert explicitly at the importer seam so simulation and rendering operate in native modern types.
- **Fixed timestep:** simulation advances in discrete `fixed_dt_sec` steps inside `engine/sim`. Render rate and interpolation alpha are decoupled from simulation tick rate so high-refresh displays interpolate smoothly without altering simulation state.
- **Deterministic randomness:** all gameplay randomness draws from seeded `core::RNGHub` streams. Simulation rules expose four explicit `RngMode` policies (`Original`, `Modern`, `Lucky`, `RawModern`) in `engine/sim/include/engine/sim/rng_modes.hpp` for parity or modernized runs.
- **Replayability:** simulation ticks avoid wall-clock queries and unordered iteration. World state serializes deterministically through `WorldSnapshotBinary`, enabling Play-In-Editor rollback, save/load, and headless replay verification.

## Naming and engineering conventions

OpenBOF applies flat, idTech-inspired domain engineering documented in [`../coding-style.md`](../coding-style.md):

- **Flat domain namespaces:** `core`, `io`, `sim`, `client`, `modding`, and game-specific namespaces such as `bof3`. No legacy prefixes on generic engine types.
- **Action-verb functions:** concise names that read like prose (`load_dynamic`, `invalidate_path`, `apply_component_json`).
- **Explicit state machines:** prefer `enum class` states with validated transition functions over scattered booleans and nested condition trees (for example Play-In-Editor modes and mod store catalog/pack lifecycles).
- **Data-oriented layout:** contiguous arrays, generational handles, and zero per-frame heap allocations on hot simulation and rendering paths.
- **C++ core with C11 seams:** every engine, runtime, renderer, audio, format, and game layer is C++23. External tools, CLIs, and Studio UIs consume narrow C11 ABIs (`openbof_ffi` and `openbof_editor_host`) with explicit status codes and query-size buffer semantics.

## Extensible registry and bus contracts

| Contract                | Current home / status                                                              | Purpose                                                                                                                                                               |
| ----------------------- | ---------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `FormatAdapterRegistry` | [`format_adapters.hpp`](../../engine/base/include/engine/base/format_adapters.hpp) | Maps `StrID` format tags to pluggable asset decoders so `AssetStore` stays codec-agnostic.                                                                            |
| `EventBus`              | [`event_bus.hpp`](../../engine/sim/include/engine/sim/event_bus.hpp)               | Typed, decoupled publish/subscribe messaging across simulation systems, client listeners, and mod hooks.                                                              |
| `VisualRegistry`        | Client presentation contract (extending `UITextureBank`/materials)                 | Binds logical asset IDs to sprites, PBR material stacks, shaders, and HD-2D presentation overrides without changing simulation data.                                  |
| `SubsystemRegistry`     | Runtime slot contract (exposed live via `editor_host` C11 ABI)                     | Enumerates and selects swappable backends (`renderer`, `audio`, `ui`, `input`, `physics`) via `openbof_editor_list_subsystems` and `openbof_editor_select_subsystem`. |
| `IUIBackend`            | UI backend contract (decoupled from `UIDocument`/`UIViewState`)                    | Separates declarative UI layouts and reactive data stores from the concrete rendering and input toolkit.                                                              |

## Packaging, live dev overlay, and save contract

- **`.pk4` v2 packs:** content-addressed mod archives with `pack.toml` manifests, SHA-256 payload digests, deterministic layer priority, and no arbitrary entry-count ceilings. See [`modding-and-assets.md`](modding-and-assets.md) for pack ordering and overrides.
- **`dev/` overlay:** unpacked filesystem layer mounted at highest priority during development so edits reload immediately without repacking. External editors can invalidate a single logical asset path or `*` via `openbof_editor_reload_asset`, or trigger channel reloads via `openbof_editor_hot_reload`.
- **Save schema v2:** versioned, checksummed archive format implemented around [`save_archive.hpp`](../../engine/base/include/engine/base/io/save_archive.hpp) with explicit namespaced sections (`SaveSection`) so mods store persistent data alongside core state without corrupting unknown blocks. Retail PS1 Memory Card import/export stays isolated inside the compatibility/FFI layer.

## Ship-of-Theseus modding contracts

Every layer supports replacing one piece at a time (a single texture, a table field, a combat formula, a UI document, or an entire subsystem) without forking the engine:

- **Item affixes and modifier stacks:** data-driven prefix/suffix pools combining additive, multiplicative, and override stat layers rolled from deterministic RNG streams (supporting ARPG-style loot depth).
- **Spell and skill reworks:** declarative targeting, cost, composable scaling curves (`engine/sim/include/engine/sim/scaling_math.hpp`), status hooks, and visual/audio cue bindings.
- **`BossPhaseGraph`:** explicit directed phase state machine driven by HP, turn, or event triggers with telegraph cues and per-phase AI or arena overrides.
- **Roguelite `RunMode`:** seeded run generation, draft and relic pools, isolated meta-progression save namespaces, and deterministic replay verification.

### Bidirectional Studio live-edit seam

External editors attach to `libopenbof_editor_host` through the C11 ABI declared in [`sdk/ffi/include/openbof/editor_host.h`](../../sdk/ffi/include/openbof/editor_host.h). Five additive functions extend ABI v1 without changing existing struct layouts or function signatures:

- `openbof_editor_set_component_json`: patch a single named component (`Transform` or reflected dynamic component) on a live entity.
- `openbof_editor_reload_asset`: invalidate and schedule reload of one logical asset path (or `*` for all resident assets).
- `openbof_editor_trigger_feedback_cue`: preview a named haptic/audio/visual feedback cue with normalized intensity and duration.
- `openbof_editor_list_subsystems`: serialize registered subsystem kinds, active backends, and available choices as JSON.
- `openbof_editor_select_subsystem`: switch the active backend for a registered subsystem kind.

External loaders should resolve these five symbols with optional `dlsym` lookups so older ABI v1 shared libraries continue to load gracefully.
