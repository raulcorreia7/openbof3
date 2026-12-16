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
    S2 -. "F6 Live Reload (under 5 ms, keeps entities and saves)" .-> S2
```

### Priority & Merge Rules

| Layer Priority (High → Low) | Source                                  | Override Semantics                                                                                                 |
| --------------------------- | --------------------------------------- | ------------------------------------------------------------------------------------------------------------------ |
| 1 (Highest)                 | Loose developer folder (`--mod` / dev)  | Wins all binary/asset lookups; supports F6 script reload and `AssetStore::invalidate()`.                           |
| 2                           | Enabled mods (topological `load_after`) | Ordered by `dependencies`, `load_after`, and `replaces` in `PackPlan`.                                             |
| 3                           | DLC packs (`type = "dlc"`)              | Layered above base pack, below user mods.                                                                          |
| 4 (Lowest)                  | Base / Total Conversion pack            | `type = "base"` or `type = "total_conversion"` (e.g., [`games/sandbox/pack.toml`](../../games/sandbox/pack.toml)). |

- **Binary assets:** Highest-priority mount wins. [`AsyncVfs::resolve_provenance(path)`](../../engine/core/include/engine/core/vfs.hpp) reports the exact winning `pack_id`.
- **Structured data (`data/`, `locales/`):** TOML tables merge recursively at key granularity via [`deep_merge_toml_layers()`](../../sdk/include/openbof3/sdk/pack.hpp) so a mod patching one key never clobbers untouched sibling keys.
- **Stage separation (`LuauHost`, [`engine/sim/include/engine/sim/luau_host.hpp`](../../engine/sim/include/engine/sim/luau_host.hpp)):**
  - **Stage 1 (`run_stage1_data`):** Runs `data.luau` across all packs, then `data-updates.luau` across all packs, then `data-final-fixes.luau` across all packs. Defines and patches static game prototypes (`data.extend`, `data.patch`, `data.remove`). No live world entities or save mutations exist yet.
  - **Stage 2 (`run_stage2_control`):** Runs `control.luau` per pack with an isolated save namespace (`saves.mods[mod_id]` persisted via `SimWorld::mod_saves()` in [`snapshot.hpp`](../../engine/sim/include/engine/sim/snapshot.hpp)). Registers runtime hooks, event listeners, system overrides, and declarative `ui.*` options.
  - **Live reload (`reload_mod`):** Re-validates syntax via Luau's AST parser (`validate_luau_syntax`) before swapping callbacks. A syntax error leaves the previous hooks active; a valid reload finishes in `< 5 ms` without resetting entities or `saves.mods[mod_id]`.
- **Sandbox quotas ([`engine/sim/src/luau_host.cpp`](../../engine/sim/src/luau_host.cpp)):** Every Luau VM enforces `64 MiB` memory ceiling (`luau_quota_alloc`), `200,000` interrupt ticks (`luau_interrupt_cb`), and safe `require` (rejects `/`, `\`, `..`, and `:`).
- **Zero hardcoded console caps:** Classic PlayStation limits (3 active party members, 999 stats, level 99, 6 gear slots, 99 item stacks, 9,999,999 Zenny) are forbidden in C++ by [`rules/ast-grep/no-retail-caps-in-game-cpp.yml`](../../rules/ast-grep/no-retail-caps-in-game-cpp.yml) and implemented strictly as an opt-in Stage-2 mod in [`games/bof3/packs/vanilla_caps/scripts/control.luau`](../../games/bof3/packs/vanilla_caps/scripts/control.luau).

## Unlimited Prototype Pipeline (`PrototypeDb` + `PrototypeRegistry`)

Neither the engine nor `game` imposes fixed array sizes on characters, abilities, items, enemies, Masters, Dragon Genes, growth tables, or areas. [`TwoStageModLoader`](../../sdk/modding/include/openbof3/modding/mod_loader.hpp) orchestrates both structures across Stage 1:

### Stage-1 Luau Buffer (`PrototypeDb`)

Implemented in [`engine/sim/include/engine/sim/luau_host.hpp`](../../engine/sim/include/engine/sim/luau_host.hpp):

- Backed by nested `ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, PrototypeRecord>>` (`category` → `id` → typed `numbers`/`strings`/`flags` maps).
- Populated from TOML declarations (`PrototypeRegistry::export_to_luau_db`) and mutated through `data.extend()`, `data.patch()`, and `data.remove()` during `data.luau` → `data-updates.luau` → `data-final-fixes.luau` (see [`games/bof3/packs/astral/scripts/data.luau`](../../games/bof3/packs/astral/scripts/data.luau) and [`games/bof3/packs/quick_menus/scripts/data.luau`](../../games/bof3/packs/quick_menus/scripts/data.luau)).

### Validated Frozen Registry (`PrototypeRegistry`)

Implemented in [`sdk/modding/include/openbof3/modding/prototype_registry.hpp`](../../sdk/modding/include/openbof3/modding/prototype_registry.hpp) and already used by campaign data loading ([`games/bof3/src/sys/campaign_data.cpp`](../../games/bof3/src/sys/campaign_data.cpp)):

| Property          | `PrototypeDb` (`engine/sim`)             | `PrototypeRegistry` (`sdk/modding`, implemented)                                                             |
| ----------------- | ---------------------------------------- | ------------------------------------------------------------------------------------------------------------ |
| Lookup key        | String category + string ID              | Dense `PrototypeHandle` (`u32` slot index) + `(category, id)` index map                                      |
| Immutability      | Mutable during Stage 1 Luau phases       | Hard `freeze()` barrier after `import_from_luau_db()` + `validate_references()`; post-freeze writes rejected |
| Schema validation | Untyped scalar maps (`f64`/`Str`/`bool`) | Per-category `PrototypeSchema` (`FieldRule` type/range/required/ref checks) + custom `ValidatorFn`           |
| Provenance        | Not tracked per field                    | Records `source_mod`, ordered `override_history`, and `revision` per prototype                               |
| Serialization     | Re-evaluated from Luau/TOML on boot      | Loads atomic TOML batches (`load_toml`); cooked binary snapshot emitted by cooker remains planned            |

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

The Python cooker CLI lives at [`tools/cook/openbof_cook.py`](../../tools/cook/openbof_cook.py) (with spec in [`tools/cook/ASSET_SPEC.md`](../../tools/cook/ASSET_SPEC.md)); an optional native C++ cooker under `sdk/cook/` is whitelisted for `content/retail/` import in [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake) but not yet implemented:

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
