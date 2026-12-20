# Modding & Asset Pipeline Architecture

OpenBOF uses a Factorio-inspired two-stage modding model (`Data` → `Control`) backed by a layered Virtual File System, uncapped prototype tables, typed hook/trigger registries, and an open-format source asset workflow that compiles into runtime `.pk4` packs. For user-facing authoring examples, see [`docs/MODDING.md`](../MODDING.md).

## Factorio-Style Data + Control Modding

Packs declare metadata in `pack.toml` (or loose `mod.toml`), resolved before simulation boot by [`resolve_pack_load_order()`](../../sdk/include/openbof3/sdk/pack.hpp). Incompatible `requires_sdk` semver versions, duplicate IDs, missing dependencies, dependency cycles, and declared `conflicts` fail fast with structured `PackProblem` diagnostics before any script executes.

```mermaid
flowchart LR
    Manifest["1. Pack Discovery (pack.toml / mod.toml)"] --> Resolve["2. Load Order (resolve_pack_load_order)"]
    Resolve --> Mount["3. Layered VFS + TOML Deep Merge"]
    Mount --> S1A["4a. Stage 1: data.luau"]
    S1A --> S1B["4b. Stage 1: data-updates.luau"]
    S1B --> S1C["4c. Stage 1: data-final-fixes.luau"]
    S1C --> Freeze["5. Prototype Freeze (PrototypeDb -> PrototypeRegistry)"]
    Freeze --> S2["6. Stage 2: control.luau (Hooks, Triggers, UI, saves.mods)"]
    S2 -. "Reload one control script" .-> S2
```

### Pack order

The [planner](../../engine/foundation/src/io/packages.cpp) validates requests before a script runs. Its default order sorts by dependency depth and then ID. This gives tools the same order regardless of directory enumeration. The [campaign](../../games/bof3/src/sys/campaign_data.cpp) selects `by_request` for [explicit player selections](client.md#change-menu-and-reward-timing). Each request visits its prerequisites in request order before applying the pack. Prerequisites include required dependencies and any present `load_after` entries. A pack runs once, even in a diamond dependency.

`PlannedPack::priority_level` always means dependency depth. In request mode, use the index in `PackPlan::order` when assigning VFS priorities. A later independent override can have a smaller depth. [AsyncVfs](../../engine/core/include/engine/core/vfs.hpp) reports the winning mount through `resolve_provenance`. The campaign snapshots supported [replacement textures](client.md#replace-textures) from the resolved order and keeps their decoded cache local to that generation.

### Publishing data

[TwoStageModLoader](../../sdk/modding/src/mod_loader.cpp) builds an isolated world and Luau environment for the data phase. The loader reads prototypes from TOML, merges locale layers by key and runs each of the three data phases across all packs. The VM defaults to 64 MiB and 200,000 interrupt ticks. Scripts that run during this phase cannot publish save writes or systems to the live world.

- [PrototypeDb](../../engine/sim/include/engine/sim/luau_host.hpp) indexes script records by category and ID. A batch passed to `data.extend` must be a dense array of valid records. An error caught with `pcall` cannot leave a partial batch. `data.patch` records the writer of each changed field. `data.remove` also removes the corresponding TOML record when the data is published.
- [PrototypeRegistry](../../sdk/modding/include/openbof3/modding/prototype_registry.hpp) checks types, ranges, custom validators and cross-references. Patching one field preserves untouched TOML integers and lists. Each row keeps its original source, ordered override history and revision. Reacquire handles by category and ID after publishing a new registry.
- The loader publishes frozen records and merged locales together. A failed data phase leaves previously published records, locales and saves intact. The new plan remains available for correction. The campaign applies validated timing, labels, [escape bonuses](client.md#change-escape-bonuses) and texture changes together to one world.

### Control scripts

The SDK runs `control.luau` against frozen records. Reset an active loader before selecting a different set of packs. Failure during control startup detaches the new script registrations and restores mod saves. An individual control reload also retains previous hooks on syntax and runtime errors. Direct mutations to world entities during startup are outside this rollback. The campaign keeps control scripts disabled while it still depends on the temporary adapter. Campaign F6 repeats the data phase only.

## Typed Hook & Trigger Registries

### Engine Runtime Extension Points (`engine/sim`)

Runtime extensibility in [`engine/sim/include/engine/sim/events.hpp`](../../engine/sim/include/engine/sim/events.hpp), [`scheduler.hpp`](../../engine/sim/include/engine/sim/scheduler.hpp), and [`sdk/luau/openbof3.d.luau`](../../sdk/luau/openbof3.d.luau) provides four extension points:

1. **Rule pipelines (`RulePipelineRegistry` / `rules.add`):** Synchronous `Before` → `Resolve` → `After` interceptors ordered deterministically by `(RuleStage, priority, StrId)`. A rule returning `cancelled = true` short-circuits remaining `Before`/`Resolve` hooks while still notifying `After` observers.
2. **Deferred events (`EventQueue` / `events.subscribe` / `events.emit`):** Double-buffered channels flushed strictly at `SimPhase` barriers so listeners never observe mid-mutation state or cause unbounded recursion.
3. **System replacement (`PhaseScheduler` / `systems.*`):** Mods can disable, enable, replace, or wrap named simulation systems by `StrId`.
4. **Declarative mod UI (`ui.*`):** `ui.toggle`, `ui.int`, `ui.slider`, `ui.choice`, `ui.action`, `ui.section`, and `ui.submenu` declare overlay rows queried through `LuauHost::options()` / `activate_option()` (host overlay wiring tracked in [`full-transparent-port.md`](../plans/full-transparent-port.md)).

### SDK Hook & Trigger Registries (`sdk/modding`)

Implemented in [`hook_registry.hpp`](../../sdk/modding/include/openbof3/modding/hook_registry.hpp) and [`trigger_registry.hpp`](../../sdk/modding/include/openbof3/modding/trigger_registry.hpp) and owned by `TwoStageModLoader`:

| Registry          | Execution Model                                                                          | Payload Typing                                                                                          | Primary Use Cases                                                                        |
| ----------------- | ---------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------- |
| `HookRegistry`    | Synchronous `Before` / `Main` / `After` + `Cancel`/`AbortAll`, fault limits, `HookGuard` | Typed C++ `Ctx` channels + script-friendly `HookPayload` (`bridge_luau_rule_pipeline`)                  | Damage calculation, stat clamps, shop pricing, loot rolls, encounter rate modifiers      |
| `TriggerRegistry` | Event-bucket dispatch with priority, `once`, `cooldown_ticks`, and error isolation       | `TriggerContext` (`event_name`, `tick`, `PrototypeFieldMap`) + composable `TriggerCondition` predicates | Field step/cell/arrive triggers, scenario chapter transitions, quest hooks, achievements |

**Remaining integration work:** Wire live BOF3 gameplay hooks and area/chapter triggers onto `HookRegistry` and `TriggerRegistry` during Stage 2 ownership transfers ([`full-transparent-port.md`](../plans/full-transparent-port.md)), and emit typed hook/trigger definitions into [`sdk/luau/openbof3.d.luau`](../../sdk/luau/openbof3.d.luau) via `LuauHost::emit_dts()`. (`games/bof3/compat/` holds test-only parity oracles, not runtime triggers.)

## Source Assets → `openbof_cook` Runtime Packs

Modders edit open file formats directly instead of proprietary binary containers, while shipping builds load pre-validated cooked packs.

### Modding-Friendly Source Formats (Baseline)

Registered in [`engine/core/include/engine/core/format_adapters.hpp`](../../engine/core/include/engine/core/format_adapters.hpp) and decoded asynchronously on `JobSystem` workers through `AssetStore` + `AsyncVfs`:

| Asset Class     | Authoring Formats                                                                                        | Engine Decoder (`engine/core` or `engine/client`)                                                               |
| --------------- | -------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------- |
| Textures        | PNG, WebP, KTX2, QOI (plus JPEG/BMP/GIF/TGA)                                                             | `wuffs` (PNG/JPEG/BMP/GIF/TGA/WebP/QOI) + guarded `stb_image` exotic fallback, KTX2 header + level-0 RGBA8/Zstd |
| Sprites & VFX   | PNG/WebP/KTX2 + Aseprite JSON (`frames`/`meta.frameTags`/`meta.slices`) + `.gpl` + `meta.bof3` ABR/STP   | Wuffs/KTX2 + JSON metadata + palette table (clean round-trip with Aseprite & Godot)                             |
| Audio & Music   | WAV, OGG (`LOOPSTART`/`LOOPLENGTH`), FLAC; SoundFont 2 (`.sf2`) + SMF (`.mid`) + `.vab.json`/`.seq.json` | system `miniaudio` + `vorbisfile`/`opusfile` + retail VAB/SEP synth (clean round-trip with Audacity/DAWs)       |
| 3D Areas/Models | glTF 2.0 (`.glb`, `.gltf`) with `extras` collision/lighting metadata                                     | `cgltf` (clean round-trip with Blender & Godot)                                                                 |
| Video           | WebM (AV1+Opus), retail STR/MDEC                                                                         | system `dav1d` + `libopus` (`IMovieSource`), built-in MDEC (100% permissive license, zero FFmpeg)               |
| Fonts           | TTF, OTF, bitmap PNG                                                                                     | FreeType + HarfBuzz (13-language shaping)                                                                       |
| Data & i18n     | UTF-8 JSON, TOML, CSV                                                                                    | `toml++`, JSON/CSV adapters + TOML deep merge                                                                   |
| Scripts         | Luau `.luau` (`--!strict` named types)                                                                   | Luau `0.750` compiler/AST + sandboxed VM                                                                        |

### Offline Cooker Pipeline (`openbof_cook`)

The Python cooker CLI lives at [`tools/cook/openbof_cook.py`](../../tools/cook/openbof_cook.py) (with spec in [`tools/cook/ASSET_SPEC.md`](../../tools/cook/ASSET_SPEC.md)); `content/retail/` C++ includes remain isolated to `sdk/content/` and `games/bof3/legacy/` in [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake):

```text
Modder Loose Source Tree                     Optional Retail Disc (BOF3)
(PNG/QOI, WAV/OGG, glTF,                     (SLUS_004.22, *.EMI, SCENA*,
 TOML/CSV, *.luau, pack.toml)                 AREA*, XA/VAB/STR)
             \                                       /
              \                                     /
               +------> [ openbof_cook CLI ] <-----+
                          |  1. Validate pack.toml, semver & SchemaDesc
                          |  2. Convert/compress textures -> KTX2 / QOI
                          |  3. Optimize meshes & atlas UV tables
                          |  4. Lower retail SCENA/AREA overlays -> data IR
                          |  5. Pre-compile & validate Luau AST / bytecode
                          |  6. Deep-merge base TOML & Zstd-compress blobs
                          |  7. Emit content-addressed TOC + SHA-256 manifest
                          v
                Cooked Runtime Pack (.pk4)
                          |
                          |  Mounted by AsyncVfs (priority < loose dev dir)
                          v
             AssetStore (zero-parse worker streaming)
                          |
      Dev override: loose folder shadows cooked .pk4 + IFileWatcher -> AssetStore::invalidate()
```

**Core cooking invariants:**

1. **Zero runtime retail parsing in cooked builds:** Once `openbof_cook` lowers retail disc archives (`EMI`, `AREA`, `SCENA00`–`SCENA19`, `CLUT` palettes, `XA`/`VAB`) into standard RGBA/KTX2 textures, PCM/OGG audio, and declarative `ScenarioGraph` / `PrototypeRegistry` blobs, `game` runs identically without loading `game_legacy.{dll,so,dylib}` at runtime.
2. **Loose source always wins in dev:** Mounting a loose mod directory at higher priority than cooked `.pk4` archives lets creators edit a PNG, TOML, or `.luau` file and see changes immediately via `IFileWatcher` → `AssetStore::invalidate()` or F6 script reload without re-running `openbof_cook`.
3. **Deterministic, content-addressed packs:** Identical inputs produce bit-identical `.pk4` packs with bounded Zstd decompression caps (`256 MiB` default in [`engine/core/include/engine/core/vfs.hpp`](../../engine/core/include/engine/core/vfs.hpp)) and full pack provenance.
