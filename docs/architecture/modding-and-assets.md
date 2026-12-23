# Modding & Asset Pipeline Architecture

OpenBOF uses a Factorio-inspired two-stage modding model (`Data` → `Control`) backed by a layered Virtual File System, uncapped prototype tables, typed hook/trigger registries, and an open-format source asset workflow that compiles into runtime `.pk4` packs. For user-facing authoring examples, see [`docs/MODDING.md`](../MODDING.md).

## Factorio-Style Data + Control Modding

Packs declare metadata in `pack.toml` (or loose `mod.toml`), resolved before simulation boot by [`resolve_pack_load_order()`](../../sdk/include/openbof/sdk/pack.hpp). Incompatible `requires_sdk` semver versions, duplicate IDs, missing dependencies, dependency cycles, and declared `conflicts` fail fast with structured `PackProblem` diagnostics before any script executes.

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

The [planner](../../engine/base/src/io/packages.cpp) validates requests before a script runs. Its default order sorts by dependency depth and then ID. This gives tools the same order regardless of directory enumeration. Explicit player selections visit prerequisites in request order before applying each pack. Prerequisites include required dependencies and any present `load_after` entries. A pack runs once, even in a diamond dependency.

`PlannedPack::priority_level` always means dependency depth. In request mode, use the index in `PackPlan::order` when assigning VFS priorities. A later independent override can have a smaller depth. [AsyncVFS](../../engine/base/include/engine/base/io/async_vfs.hpp) reports the winning mount through `resolve_provenance`. The campaign snapshots supported [replacement textures](client.md#replace-textures) from the resolved order and keeps their decoded cache local to that generation.

### Package snapshots

The [portable ZIP reader](../../engine/base/include/engine/base/archive/zip_mount.hpp) takes a shared byte source. The [host adapter](../../engine/base/include/engine/base/platform/zip_mount.hpp) opens a file once and passes the source to that reader. A tool can also use memory or a slice of a larger source. Parallel readers require a source that supports concurrent offset reads.

Each mount owns its index. Each open checks the decoded length and CRC and returns independently owned bytes. The reader accepts single-volume stored and deflated archives, including streaming writers and ZIP64 records as described in the [ZIP specification](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT). It skips Unix symbolic links and rejects encrypted entries. The caller can set limits for file count, directory bytes, per-file bytes, total decoded bytes and expansion ratio.

The [cooker](../../tools/cook/openbof_cook.py) writes and flushes an adjacent temporary file before replacing the published path. New mounts see the replacement. Existing worlds retain their original file. Other pack writers must also replace the path atomically. Editing the same file in place can invalidate the bytes held by a running world.

### Publishing data

[TwoStageModLoader](../../sdk/modding/src/loader/mod_loader.cpp) builds an isolated world and Luau environment for the data phase. The loader reads prototypes from TOML, merges locale layers by key and runs each of the three data phases across all packs. The VM defaults to 64 MiB and 200,000 interrupt ticks. Scripts that run during this phase cannot publish save writes or systems to the live world.

- [PrototypeDb](../../engine/sim/include/engine/sim/luau_host.hpp) indexes script records by category and ID. A batch passed to `data.extend` must be a dense array of valid records. An error caught with `pcall` cannot leave a partial batch. `data.patch` records the writer of each changed field. `data.remove` also removes the corresponding TOML record when the data is published.
- [PrototypeRegistry](../../sdk/modding/include/openbof/modding/prototype_registry.hpp) checks types, ranges, custom validators and cross-references. Patching one field preserves untouched TOML integers and lists. Each row keeps its original source, ordered override history and revision. Reacquire handles by category and ID after publishing a new registry.
- The loader publishes frozen records and merged locales together. A failed data phase leaves previously published records, locales and saves intact. The new plan remains available for correction. The campaign applies validated timing, labels, [escape bonuses](client.md#change-escape-bonuses), progression limits, texture changes and opt-in dialogue packs together to one world.

### Progression limits

Try `make run ARGS="--mod games/bof3/packs/wide_stats"` in a separate save profile. The [example pack](../../games/bof3/packs/wide_stats/scripts/data.luau) registers a single `progression` prototype named `limits`. Set at least one of the following fields to an integer from 0 to 65,535. Validation preserves previous settings if a candidate fails.

| Field  | Unset             | `0`     | Nonzero value |
| ------ | ----------------- | ------- | ------------- |
| `hp`   | provider HP cap   | `65535` | explicit cap  |
| `ap`   | provider AP cap   | `65535` | explicit cap  |
| `stat` | provider stat cap | `65535` | explicit cap  |

The `campaign bridge` applies these limits during growth, stat changes and battle scaling. Its default cap is 999 before hooks. A zero value selects the full unsigned 16-bit range. The 99-level growth table, memory cards and display fields still use the original layouts.

For independent games, [CharacterStats and StatCaps](../../games/bof3/include/bof3/character_stats.hpp) support signed 64-bit stats and experience. Zero means no configured cap. Gains saturate at the chosen cap or the largest representable value.

### Control scripts

Pass script bytes to `LuauHost::reload_mod` or pass a mod ID, the host VFS and a virtual path to `reload_mod_from_file`. Both check `LuauQuotas::max_script_bytes` (4 MiB by default) before compilation. A mounted script is read from the resolved provider. A disappearing file fails the reload even if another provider has a file of the same size and name. The client owns directory watching and debounce timing.

The data phases run in a temporary world. A successful load publishes frozen prototypes. [LuauRuntime](../../games/bof3/src/scripting/luau_runtime.cpp) materializes overlays and activates controls in the live simulation.

All control scripts in the selection share a staged set of entity, component, schema, relation, event and save changes. Later scripts see earlier writes. Options and media must validate before the old controls are detached. Rejected scripts leave prior registrations, system order, rule quarantine and saved values in place. Successful replacements run on the next host tick. The SDK rejects reloads inside callbacks.

Use [ModRuntime](../../sdk/modding/include/openbof/modding/mod_runtime.hpp) to bind editable options to a live world. `publish_snapshot` skips unchanged generations. The [client](client.md#open-the-mod-menu) reads the active options through the world context. On unload the game removes that reference before destroying the runtime.

### Script components

`ecs.define_component` sorts field names before assigning offsets so a different table iteration order gives the same layout. A duplicate component leaves both catalogs unchanged. A declaration accepts `bool`, `i32`, `i64`, `u32`, `u64`, `f32`, `f64`, `strid`, `entity` and `vec3`. Script numbers use double precision, so use only exactly representable numeric IDs.

`ecs.set_component` reads explicit table entries. Omitted fields keep their current values. Unknown names, wrong types, non-finite numbers and integers outside their range reject the whole edit before the storage changes. Relation endpoints must be live entities.

## Typed Hook & Trigger Registries

### Engine Runtime Extension Points (`engine/sim`)

Runtime extensibility in [`engine/sim/include/engine/sim/events.hpp`](../../engine/sim/include/engine/sim/events.hpp), [`scheduler.hpp`](../../engine/sim/include/engine/sim/scheduler.hpp), and [`sdk/luau/openbof3.d.luau`](../../sdk/luau/openbof3.d.luau) provides four extension points:

1. `rules.add(pipeline, id, stage, priority, fn)` registers a rule owned by the active mod. Order is `(stage, priority, owner, id)` with `before`, `resolve`, then `after`. The callback receives the current value and cancellation flag. A nil return field leaves that field unchanged. After rules always run and cancellation is permanent. A thrown error, non-finite value or wrong result type leaves both fields unchanged and quarantines that rule until a successful reload. `rules.tag()` and `rules.param(name)` expose the active context. They return nil outside a rule, as does a missing parameter.
2. `events.emit` delivers named events at the next phase barrier. `events.subscribe` preserves mod and registration order across reload. Events emitted during a flush wait until the following barrier.
3. `systems.register` returns false for a native or foreign system ID. A mod can register its own system again in the same phase to change priority or behavior. `systems.disable`, `enable` and `replace` affect only that mod’s layer. Removing the mod reveals the next layer or base system.
4. **Declarative mod UI (`ui.*`):** `ui.toggle`, `ui.int`, `ui.slider`, `ui.choice`, `ui.action`, `ui.section`, and `ui.submenu` declare overlay rows queried through `LuauHost::options()` / `activate_option()` (host overlay wiring tracked in [`full-transparent-port.md`](../plans/full-transparent-port.md)).

### SDK Hook & Trigger Registries (`sdk/modding`)

Implemented in [`hook_registry.hpp`](../../sdk/modding/include/openbof/modding/hook_registry.hpp) and [`trigger_registry.hpp`](../../sdk/modding/include/openbof/modding/trigger_registry.hpp) and owned by `TwoStageModLoader`:

| Registry          | Execution Model                                                                          | Payload Typing                                                                                          | Primary Use Cases                                                                        |
| ----------------- | ---------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------- |
| `HookRegistry`    | Synchronous `Before` / `Main` / `After` + `Cancel`/`AbortAll`, fault limits, `HookGuard` | Typed C++ `Ctx` channels + script-friendly `HookPayload` (`bridge_luau_rule_pipeline`)                  | Damage calculation, stat clamps, shop pricing, loot rolls, encounter rate modifiers      |
| `TriggerRegistry` | Event-bucket dispatch with priority, `once`, `cooldown_ticks`, and error isolation       | `TriggerContext` (`event_name`, `tick`, `PrototypeFieldMap`) + composable `TriggerCondition` predicates | Field step/cell/arrive triggers, scenario chapter transitions, quest hooks, achievements |

### Live Gameplay Rule Bridge (`games/bof3/src/scripting`)

[`formula_bridge.hpp`](../../games/bof3/src/scripting/formula_bridge.hpp) exposes zero-allocation fast-path evaluators over `sim::RulePipelineRegistry` that return the native C++ base value directly when no mod rules are registered on a pipeline. All 16 BOF3 formula pipelines listed in `LuauRuntime::kFormulaPipelines` ([`luau_runtime.hpp`](../../games/bof3/src/scripting/luau_runtime.hpp)) are wired into live gameplay:

- **Battle (`8` pipelines):** `battle.damage`, `battle.hit`, `battle.crit`, `battle.turn_speed`, `battle.ex_turn`, `battle.escape`, `battle.exp`, `battle.zenny`
- **Progression and Dragon (`2` pipelines):** `character.stat`, `dragon.ap_drain`
- **Field (`2` pipelines):** `field.move_speed`, `field.encounter_rate`
- **Economy and minigames (`4` pipelines):** `shop.buy_price`, `shop.sell_price`, `fishing.tension`, `fairy.growth`

`LuauRuntime::LoadPackFromVFS` loads optional `data.luau`, `data-updates.luau`, `data-final-fixes.luau`, and `control.luau` scripts through `openbof::HostServices::VFS`, and exposes the `game.*` host table (`heal_party`, `set_weather`, `register_custom_area`, `custom_areas`, `trigger_battle`, and related helpers) for runtime mod and DLC extensions. (`games/bof3/compat/` holds test-only parity oracles, not runtime triggers.)

## Per-world rules

Session ABI 39 binds rules through [FieldControls](../../games/bof3/include/bof3/field_controls.hpp) and [CombatFormulas](../../games/bof3/include/bof3/combat_formulas.hpp). Replace individual C++ callbacks before binding a world. The campaign still uses private adapters for its original data and effects.

| Policy                                                                                 | Responsibility                                              |
| -------------------------------------------------------------------------------------- | ----------------------------------------------------------- |
| [ActorMotion](../../games/bof3/include/bof3/actor_motion.hpp)                          | Velocity, grid alignment and motion reset                   |
| [ActorTurn](../../games/bof3/include/bof3/actor_turn.hpp)                              | Ramp state, angle deltas and random facing                  |
| [MovementStep](../../games/bof3/include/bof3/movement_step.hpp)                        | Velocity, slope probes and movement completion              |
| [RouteWait](../../games/bof3/include/bof3/route_wait.hpp)                              | Route timers, contact, alternatives and resuming movement   |
| [RockCollision](../../games/bof3/include/bof3/rock_collision.hpp)                      | Cell and edge probes, rock and projectile contacts          |
| [BlockMotion](../../games/bof3/include/bof3/block_motion.hpp)                          | Cell claims, path probes, pushes, slides and shattering     |
| [ActorEffects](../../games/bof3/include/bof3/domain/field/actor_effects_policy.hpp)    | Toss arcs, landing and one-shot animations                  |
| [BattleDamage](../../games/bof3/include/bof3/battle_damage.hpp)                        | Hits, damage rolls, defenses and status effects             |
| [TurnOrder](../../games/bof3/include/bof3/turn_order.hpp)                              | Eligibility, priority, preemptive turns and sorting         |
| [TurnQueue](../../games/bof3/include/bof3/turn_queue.hpp)                              | Cancellation, insertion, attack commands and reprisals      |
| [RoundEnd](../../games/bof3/include/bof3/round_end.hpp)                                | Recovery, poison and regeneration at the end of a round     |
| [BattleRewards](../../games/bof3/include/bof3/battle_rewards.hpp)                      | Experience grants, eligible recipients and target selection |
| [DamageNumbers](../../games/bof3/include/bof3/domain/battle/damage_numbers_policy.hpp) | Damage labels, rolling digits, motion and lifetime          |
| [StatusFade](../../games/bof3/include/bof3/status_fade.hpp)                            | Poison palettes, recovery chances, countdowns and flashes   |
| [Progression](../../games/bof3/include/bof3/progression.hpp)                           | Gains, scaling and [campaign limits](#progression-limits)   |

## Replace EMI data in a campaign

An EMI is a disc archive with numbered entries. Override one data slot by adding `emi/<archive path>/<slot>.bin` to an SDK pack with a root `pack.toml`. Use lowercase paths and a zero-based decimal slot. For example, `emi/bin/etc/demo.emi/7.bin` contains just the title palette. You can try it with the [local example](client.md#recolour-the-title-palette). Supply a folder or a ZIP-based PK4 with the same root layout. The Enhanced v1 texture manifest has a separate contract.

1. Pack resolution orders dependencies across all selected packs. The later layer in that order wins for each path. The same mounted files supply scripts, art and archives.
   Dialogue packs additionally supply a root `dialogue.toml` and `locales/<locale>.toml` layers. Validation runs before control activation and rejects a selection with more than one story pack. The [game module](../../games/bof3/src/world/world_step.cpp) handles live dialogue playback cleanly per world.
2. `The session loader` reads the original archives affected by the selection. [Virtual EMI](../../games/bof3/importer/include/bof3/importer/virtual_emi.hpp) chooses a decoder from each original slot and validates the replacement with it. Known formats use their data decoders. Field edits also use the original map and module to identify eligible operands. Raw code changes, auxiliary modules, unidentified slots and ambiguous names such as `0.bin` with `00.bin` fail the load. Message and resource tables must keep every previously populated message slot. Mod authors remain responsible for cross-file references and scripted behaviour. Native code comes from the compiled provider.
3. `The disc adapter` publishes the complete set before the first tick. It preserves the original sector addresses, headers, trailers and unrelated files. Each session owns its bytes. The base source stays untouched.

The campaign requires each replacement to have exactly the original length. That preserves offsets used by streaming reads. Staged original archives and replacement payloads each have a 256 MiB budget for the full selection. F6 accepts the same effective archive bytes. Restart to add, change or remove an archive once the game has started. A rejected reload preserves the previous settings and media.

### Import Studio field edits

Use an unmodified USA extraction as the source for conversion. Both directories and ZIP-based PK4 exports are accepted. Set `PACK_DIR` to a new directory for each export.

```sh
make extract DISC="/path/to/game.cue"
make studio-pack STUDIO="/path/to/field.pk4" PACK_ID=orchard.map PACK_DIR=build/packs/orchard
make run DISC=build/disc/usa ARGS="--mod build/packs/orchard"
```

The [converter](../../games/bof3/tools/studio_pack.py) reads `assets/entries.toml`. Each `[[entries]]` names an uppercase `archive`, a zero-based `entry`, the `sha256` of the original slot without sector padding and a replacement `file`. The optional `assets/catalog.json` must describe the same rows in order, identify `SLUS_004.22` and use version 1. Its addresses, types, sizes and original and replacement hashes must match. Conversion streams one slot at a time and publishes `pack.toml` and the `emi/` files together. The game checks what each payload can change when it opens the pack.

- A [field grid](../../games/bof3/importer/src/field_grid.hpp) has 5,000 bytes. Width and height come from the original map. Cell zero uses the high nibble. A final unused low nibble and all trailing bytes must match the original, including in an initially empty grid.
- A [field map](../../games/bof3/importer/src/field_map_patch.cpp) keeps the same dimensions, descriptor count and height table layout in a campaign. You can edit cell corners, terrain codes the game recognizes, grid indices, tile references and heights. Banks, command lists, objects, cells and padding stay fixed. The comparison importer also accepts rebuilt layouts with matching dimensions.
- A [field animation](../../games/bof3/importer/src/field_animation.cpp) can change a pose or its timing. The archive path must match `bin/worldNN/areaNNN.emi` for the area and have exactly one type 0 script at `0x800D3800`. Keep its length unchanged and within 65,536 bytes, including for rebuilt layouts. Both poses must refer to declared frames. Both delays must be below 128. A delay of zero holds for 256 ticks. Jumps, external frame references, empty frames, aliases, cells and padding stay fixed.
- Actor appearance edits in a fixed campaign archive preserve IDs and script sections. Each changed row must reference a local palette, page 7, 9, 11 or 13, a vertical texture offset divisible by 8 and mode 1 through 4. Preview the result in motion. A valid texture offset can still crop a sprite.
- [Field placement](../../games/bof3/importer/src/field_placement.cpp) requires a unique area module and matching area number. The game reads the original disc executable once per load to locate the setup. It walks the original instructions, checks in-bounds positions, supported facing values and scene changes within the same script section, then rebuilds those operands on a copy. The executable counts toward the original archive budget.
- A [direct exit](../../games/bof3/importer/src/field_exits.cpp) can take its destination and facing from another direct exit in the same original table. A swap reads both original destinations before changing either row. Changing a trigger, conditional exit, pointer or instruction rejects the whole selection.
- To compare every edited and untouched slot with the source, set `BOF3_DISC_DIR` to the extraction and `OPENBOF_TEST_STUDIO_PACK` to the converted pack when running `ctest --test-dir build/linux-debug -R games_bof3_studio_session -V`.

### Comparison importer

Use `make run-legacy ARGS="--mod /path/to/overrides"` for a directory or ZIP with an `emi/` tree. The [disc mount](../../games/bof3/importer/include/bof3/importer/disc_mount.hpp) exposes the source to [CatalogSource](../../games/bof3/importer/src/catalog_source.cpp) through the VFS. This path accepts raw layers in argument order, without campaign manifests. It uses the same slot policy and can resize decoded entries. It budgets 256 MiB of overrides per archive. EMI payload lengths fit a 32-bit field.

## Source Assets → `openbof_cook` Runtime Packs

Modders edit open file formats directly instead of proprietary binary containers, while shipping builds load pre-validated cooked packs.

### Modding-Friendly Source Formats (Baseline)

Registered in [`engine/base/include/engine/base/format_adapters.hpp`](../../engine/base/include/engine/base/format_adapters.hpp) and decoded asynchronously on `JobSystem` workers through `AssetStore` + `AsyncVFS`:

| Asset Class     | Authoring Formats                                                                                        | Engine Decoder (`engine/core` or `engine/client`)                                                                                                          |
| --------------- | -------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Textures        | PNG, WebP, KTX2, QOI (plus JPEG/BMP/GIF/TGA)                                                             | `wuffs` (PNG/JPEG/BMP/GIF/TGA/WebP/QOI) + guarded `stb_image` exotic fallback. KTX2 8-bit R/RG/RGB/BGR/RGBA/BGRA UNORM/SRGB (raw or Zstd level 0) to RGBA8 |
| Sprites & VFX   | PNG/WebP/KTX2 + Aseprite JSON (`frames`/`meta.frameTags`/`meta.slices`) + `.gpl` + `meta.bof3` ABR/STP   | Wuffs/KTX2 + JSON metadata + palette table (clean round-trip with Aseprite & Godot)                                                                        |
| Audio & Music   | WAV, OGG (`LOOPSTART`/`LOOPLENGTH`), FLAC; SoundFont 2 (`.sf2`) + SMF (`.mid`) + `.vab.json`/`.seq.json` | system `miniaudio` + `vorbisfile`/`opusfile` + retail VAB/SEP synth (clean round-trip with Audacity/DAWs)                                                  |
| 3D Areas/Models | glTF 2.0 (`.glb`, `.gltf`) with `extras` collision/lighting metadata                                     | `cgltf` (clean round-trip with Blender & Godot)                                                                                                            |
| Video           | WebM (AV1+Opus), retail STR/MDEC                                                                         | system `dav1d` + `libopus` (`IMovieSource`), built-in MDEC (100% permissive license, zero FFmpeg)                                                          |
| Fonts           | TTF, OTF, bitmap PNG                                                                                     | FreeType + HarfBuzz (13-language shaping)                                                                                                                  |
| Data & i18n     | UTF-8 JSON, TOML, CSV, Markdown                                                                          | `toml++`, JSON/CSV adapters, Markdown CommonMark/GFM (`md4c`) + TOML deep merge                                                                            |
| Scripts         | Luau `.luau` (`--!strict` named types)                                                                   | Luau `0.750` compiler/AST + sandboxed VM                                                                                                                   |

### Replacement Texture Packs

Use `media/render/<width>x<height>-<hash>.<ext>`. Width and height are native dimensions. Hash the original decoded RGBA bytes with FNV-1a64 and write 16 lowercase hex digits. Supply a 4× image along each axis. [TexturePack](../../games/bof3/src/ui/texture_pack.cpp) validates the selection before replacing the current generation.

| Layer type                       | Accepted formats under `media/render/`                                            |
| -------------------------------- | --------------------------------------------------------------------------------- |
| SDK pack (`pack.toml`)           | `.png`, `.jpg`/`.jpeg`, `.bmp`, `.gif`, `.tga`, `.webp`, `.qoi`, `.ktx2`, `.rgba` |
| Enhanced v1 archive (`mod.toml`) | `.png` only (other formats under `media/render/` reject the selection)            |

PNG must be 4× RGB or RGBA. `.rgba` is raw, tightly packed 4× RGBA8 of exactly `64 × native-width × native-height` bytes. KTX2 expands uncompressed 8-bit level-0 color data to RGBA8 for `VkFormat` `9`/`15` (R8), `16`/`22` (RG8), `23`/`29` (RGB8), `30`/`36` (BGR8), `37`/`43` (RGBA8), and `44`/`50` (BGRA8). Missing channels become `0` (alpha `255`) and BGR channels are swapped. KTX2 must use supercompression scheme `0` (raw) or `2` (Zstd), `pixel_depth = 0`, `layer_count = 0`, `face_count <= 1`, and valid tightly packed sizes for every declared mip level.

Within one layer, `.rgba` wins over `.png` for the same key. Any other duplicate format is ambiguous. Later selected layers win for the same key, missing keys retain native pixels, and all selected files are validated atomically. Limits are 16 MiB per encoded file, 1 GiB of encoded data per world, a 64 MiB decoded cache (1024 entries), and decoded images no larger than 16384 pixels per 4× axis or 256 MiB. F6 reloads the selection and keeps the previous generation on error.

```toml
# textures.pk4/pack.toml: SDK layer, non-PNG formats allowed
[pack]
id = "mod.my_textures"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
```

```text
textures.pk4/
├── pack.toml
└── media/render/
    └── 256x192-0123456789abcdef.qoi
```

Enhanced v1 archives instead use a root `mod.toml` with `api_version = 1`, `textures = true` (or `profile = "profile.toml"`), a name, and an ID equal to the file stem. Only `.png` keys are accepted. A display-profile archive may not include `media/render/`.

### Offline Cooker Pipeline (`openbof_cook`)

The Python cooker CLI lives at [`tools/cook/openbof_cook.py`](../../tools/cook/openbof_cook.py) (with spec in [`tools/cook/ASSET_SPEC.md`](../../tools/cook/ASSET_SPEC.md)); `bof3/content/retail/` C++ includes remain isolated to `games/bof3/content/retail/`, `games/bof3/legacy/`, and `sdk/ffi/src/` in [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake):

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

1. **Zero runtime retail parsing in cooked builds:** Once `openbof_cook` lowers retail disc archives (`EMI`, `AREA`, `SCENA00`-`SCENA19`, `CLUT` palettes, `XA`/`VAB`) into standard RGBA/KTX2 textures, PCM/OGG audio, and declarative `ScenarioGraph` / `PrototypeRegistry` blobs, `game` runs identically without loading `game_legacy.{dll,so,dylib}` at runtime.
2. **Loose source always wins in dev:** Mounting a loose mod directory at higher priority than cooked `.pk4` archives lets creators edit a PNG, TOML, or `.luau` file and see changes immediately via `IFileWatcher` → `AssetStore::invalidate()` or F6 script reload without re-running `openbof_cook`.
3. **Deterministic, content-addressed packs:** Identical inputs produce bit-identical `.pk4` packs with bounded Zstd decompression caps (`256 MiB` default in [`engine/base/include/engine/base/io/async_vfs.hpp`](../../engine/base/include/engine/base/io/async_vfs.hpp)) and full pack provenance.
