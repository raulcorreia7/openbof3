# Modding and asset pipeline

OpenBOF uses a two-stage modding model (`Data` then `Control`) backed by a layered Virtual File System, uncapped prototype tables, typed hook and trigger registries, and an open-format source asset workflow that compiles into runtime `.zip` packs. For user-facing authoring examples, see [`docs/MODDING.md`](../MODDING.md).

## Two-stage data and control modding

Packs declare metadata in `pack.toml` (or loose `mod.toml`), resolved before simulation boot by [`ResolvePackLoadOrder()`](../../engine/modding/pack/pack.hpp). Incompatible `requires_sdk` semver versions, duplicate IDs, missing dependencies, dependency cycles, and declared `conflicts` fail fast with structured `PackProblem` diagnostics before any script executes.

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

The [planner](../../engine/core/vfs/packages.cpp) validates requests before a script runs. Its default order sorts by dependency depth and then ID. This gives tools the same order regardless of directory enumeration. Explicit player selections visit prerequisites in request order before applying each pack. Prerequisites include required dependencies and any present `load_after` entries. A pack runs once, even in a diamond dependency.

`PlannedPack::priority_level` always means dependency depth. In request mode, use the index in `PackPlan::order` when assigning VFS priorities. A later independent override can have a smaller depth. [AsyncVFS](../../engine/core/vfs/async_vfs.hpp) reports the winning mount through `resolve_provenance`. The campaign snapshots supported [replacement textures](client.md#replace-textures) from the resolved order and keeps their decoded cache local to that generation.

### Package snapshots

The [portable ZIP reader](../../engine/core/zip/mount.hpp) takes a shared byte source. The [host adapter](../../engine/platform/zip/file_mount.hpp) opens a file once and passes the source to that reader. A tool can also use memory or a slice of a larger source. Parallel readers require a source that supports concurrent offset reads.

Each mount owns its index. Each open checks the decoded length and CRC and returns independently owned bytes. The reader accepts single-volume stored and deflated archives, including streaming writers and ZIP64 records as described in the [ZIP specification](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT). It skips Unix symbolic links and rejects encrypted entries. The caller can set limits for file count, directory bytes, per-file bytes, total decoded bytes and expansion ratio.

Pack writers write and flush an adjacent temporary file before replacing the published path. New mounts see the replacement. Existing worlds retain their original file. Editing the same file in place can invalidate the bytes held by a running world.

### Publishing data

Pack planning lives in [`pack_planner.hpp`](../../engine/modding/pack_planner.hpp) and [`pack.hpp`](../../engine/modding/pack/pack.hpp).

- [PrototypeDb](../../engine/sim/luau_host.hpp) indexes script records by category and ID. A batch passed to `data.extend` must be a dense array of valid records. An error caught with `pcall` cannot leave a partial batch. `data.patch` records the writer of each changed field. `data.remove` also removes the corresponding TOML record when the data is published.

### Progression limits

By default, gameplay runs uncapped. To restore classic console limits (party size, stats, level, gear slots, stacks, zenny, and village food), enable the opt-in [`vanilla_caps`](../../games/bof3/packs/vanilla_caps/pack.toml) pack. Mods can also register a single `progression` prototype named `limits` with any of the following fields set to an integer from 0 to 65,535. Validation preserves previous settings if a candidate fails.

| Field  | Unset             | `0`     | Nonzero value |
| ------ | ----------------- | ------- | ------------- |
| `hp`   | provider HP cap   | `65535` | explicit cap  |
| `ap`   | provider AP cap   | `65535` | explicit cap  |
| `stat` | provider stat cap | `65535` | explicit cap  |

The `campaign bridge` applies these limits during growth, stat changes and battle scaling. Its default cap is 999 before hooks. A zero value selects the full unsigned 16-bit range. The 99-level growth table, memory cards and display fields still use the original layouts.

For independent games, [CharacterStats and StatCaps](../../games/bof3/systems/party/character_stats.hpp) support signed 64-bit stats and experience. Zero means no configured cap. Gains saturate at the chosen cap or the largest representable value.

### Control scripts

Pass script bytes to `LuauHost::reload_mod` or pass a mod ID, the host VFS and a virtual path to `reload_mod_from_file`. Both check `LuauQuotas::max_script_bytes` (4 MiB by default) before compilation. A mounted script is read from the resolved provider. A disappearing file fails the reload even if another provider has a file of the same size and name. The client owns directory watching and debounce timing.

The data phases run in a temporary world. A successful load publishes frozen prototypes. [RulePipelines](../../games/bof3/systems/core/rule_pipelines.cpp) applies data overrides and activates controls in the live simulation.

All control scripts in the selection share a staged set of entity, component, schema, relation, event and save changes. Later scripts see earlier writes. Options and media must validate before the old controls are detached. Rejected scripts leave prior registrations, system order, rule quarantine and saved values in place. Successful replacements run on the next host tick. The SDK rejects reloads inside callbacks.

On unload the game removes active option references before destroying the runtime.

## Hook and trigger registries

### Engine runtime extension points (`engine/sim`)

Runtime extensibility in [`event_bus.hpp`](../../engine/sim/event_bus.hpp), [`scheduler.hpp`](../../engine/sim/scheduler.hpp), and [`sdk/luau/engine.d.luau`](../../sdk/luau/engine.d.luau) provides four extension points:

1. `rules.add(pipeline, id, stage, priority, fn)` registers a rule owned by the active mod. Order is `(stage, priority, owner, id)` with `before`, `resolve`, then `after`. The callback receives the current value and cancellation flag. A nil return field leaves that field unchanged. After rules always run and cancellation is permanent. A thrown error, non-finite value or wrong result type leaves both fields unchanged and quarantines that rule until a successful reload. `rules.tag()` and `rules.param(name)` expose the active context. They return nil outside a rule, as does a missing parameter.
2. `events.emit` delivers named events at the next phase barrier. `events.subscribe` preserves mod and registration order across reload. Events emitted during a flush wait until the following barrier.
3. `systems.register` returns false for a native or foreign system ID. A mod can register its own system again in the same phase to change priority or behavior. `systems.disable`, `enable` and `replace` affect only that mod’s layer. Removing the mod reveals the next layer or base system.
4. **Declarative mod UI (`ui.*`):** `ui.toggle`, `ui.int`, `ui.slider`, `ui.choice`, `ui.action`, `ui.section`, and `ui.submenu` declare overlay rows queried through `LuauHost::options()` / `activate_option()`.

### Gameplay rule bridge (`games/bof3/systems/core`)

[`rule_pipelines.hpp`](../../games/bof3/systems/core/rule_pipelines.hpp) exposes allocation-free evaluators over `sim::RulePipelineRegistry` that return the native C++ base value directly when no mod rules are registered on a pipeline. All 16 BOF3 formula pipelines listed in `RulePipelines` ([`rule_pipelines.cpp`](../../games/bof3/systems/core/rule_pipelines.cpp)) are wired into live gameplay:

- **Battle (`8` pipelines):** `battle.damage`, `battle.hit`, `battle.crit`, `battle.turn_speed`, `battle.ex_turn`, `battle.escape`, `battle.exp`, `battle.zenny`
- **Progression and Dragon (`2` pipelines):** `character.stat`, `dragon.ap_drain`
- **Field (`2` pipelines):** `field.move_speed`, `field.encounter_rate`
- **Economy and minigames (`4` pipelines):** `shop.buy_price`, `shop.sell_price`, `fishing.tension`, `fairy.growth`

`LuauRuntime::LoadPackFromVFS` loads optional `data.luau`, `data-updates.luau`, `data-final-fixes.luau`, and `control.luau` scripts through `sdk::HostServices::VFS`, and exposes the `game.*` host table (`heal_party`, `set_weather`, `register_custom_area`, `custom_areas`, `trigger_battle`, and related helpers) for runtime mod and DLC extensions.

## Per-world rules

Session ABI 39 binds rules through [CombatFormulas](../../games/bof3/systems/battle/combat_formulas.hpp) and the standalone `bof3_gameplay` policies. Replace individual C++ callbacks before binding a world. The campaign still uses internal disc importers for its original data and effects.

| Policy                                                                     | Responsibility                                              |
| -------------------------------------------------------------------------- | ----------------------------------------------------------- |
| [BlockMotion](../../games/bof3/systems/field/block_motion.hpp)             | Block code classification and field puzzle probes           |
| [PartyGather](../../games/bof3/systems/field/party_gather.hpp)             | Party member gather and follow-up positioning               |
| [BattleDamage](../../games/bof3/systems/battle/damage.hpp)                 | Hits, damage rolls, defenses and status effects             |
| [TurnOrder](../../games/bof3/systems/battle/turn_order.hpp)                | Eligibility, priority, preemptive turns and sorting         |
| [TurnQueue](../../games/bof3/systems/battle/turn_queue.hpp)                | Cancellation, insertion, attack commands and reprisals      |
| [RoundEnd](../../games/bof3/systems/battle/round_end.hpp)                  | Recovery, poison and regeneration at the end of a round     |
| [BattleRewards](../../games/bof3/systems/battle/rewards.hpp)               | Experience grants, eligible recipients and target selection |
| [DamageNumbers](../../games/bof3/systems/battle/damage_numbers_policy.hpp) | Damage labels, rolling digits, motion and lifetime          |
| [StatusFade](../../games/bof3/systems/battle/status_fade.hpp)              | Poison palettes, recovery chances, countdowns and flashes   |
| [Progression](../../games/bof3/systems/party/progression_rules.hpp)        | Gains, scaling and [campaign limits](#progression-limits)   |

## Replace EMI data in a campaign

An EMI is a disc archive with numbered entries. Override one data slot by adding `emi/<archive path>/<slot>.bin` to an SDK pack with a root `pack.toml`. Use lowercase paths and a zero-based decimal slot. For example, `emi/bin/etc/demo.emi/7.bin` contains just the title palette. You can try it with the [local example](client.md#recolour-the-title-palette). Supply a folder or a ZIP with the same root layout. The v1 texture manifest (`mod.toml`) has a separate contract.

1. Pack resolution orders dependencies across all selected packs. The later layer in that order wins for each path. The same mounted files supply scripts, art and archives.
   Dialogue packs additionally supply a root `dialogue.toml` and `locales/<locale>.toml` layers. Validation runs before control activation and rejects a selection with more than one story pack. The [text localization bridge](../../games/bof3/bridge/ext/text_i18n_bridge.hpp) inside [decomp_module_host.cpp](../../games/bof3/bridge/host/decomp_module_host.cpp) routes live dialogue translations per session.
2. `The session loader` reads the original archives affected by the selection. [Virtual EMI](../../games/bof3/assets/import/virtual_emi.hpp) chooses a decoder from each original slot and validates the replacement with it. Known formats use their data decoders. Field edits also use the original map and module to identify eligible operands. Raw code changes, auxiliary modules, unidentified slots and ambiguous names such as `0.bin` with `00.bin` fail the load. Message and resource tables must keep every previously populated message slot. Mod authors remain responsible for cross-file references and scripted behaviour. Native code comes from the compiled provider.
3. `The disc adapter` publishes the complete set before the first tick. It preserves the original sector addresses, headers, trailers and unrelated files. Each session owns its bytes. The base source stays untouched.

The campaign requires each replacement to have exactly the original length. That preserves offsets used by streaming reads. Staged original archives and replacement payloads each have a 256 MiB budget for the full selection. Ctrl+F6 accepts the same effective archive bytes. Restart to add, change or remove an archive once the game has started. A rejected reload preserves the previous settings and media.

### Import field pack edits

Use an unmodified USA extraction as the source for field pack overrides (`emi/` layers under a pack directory or ZIP). The game checks what each payload can change when it opens the pack.

- A [field grid](../../games/bof3/assets/import/field_grid.hpp) has 5,000 bytes. Width and height come from the original map. Cell zero uses the high nibble. A final unused low nibble and all trailing bytes must match the original, including in an initially empty grid.
- A [field map](../../games/bof3/assets/import/field_map_patch.cpp) keeps the same dimensions, descriptor count and height table layout in a campaign. You can edit cell corners, terrain codes the game recognizes, grid indices, tile references and heights. Banks, command lists, objects, cells and padding stay fixed. The comparison importer also accepts rebuilt layouts with matching dimensions.
- A [field animation](../../games/bof3/assets/import/field_animation.cpp) can change a pose or its timing. The archive path must match `bin/worldNN/areaNNN.emi` for the area and have exactly one type 0 script at `0x800D3800`. Keep its length unchanged and within 65,536 bytes, including for rebuilt layouts. Both poses must refer to declared frames. Both delays must be below 128. A delay of zero holds for 256 ticks. Jumps, external frame references, empty frames, aliases, cells and padding stay fixed.
- Actor appearance edits in a fixed campaign archive preserve IDs and script sections. Each changed row must reference a local palette, page 7, 9, 11 or 13, a vertical texture offset divisible by 8 and mode 1 through 4. Preview the result in motion. A valid texture offset can still crop a sprite.
- [Field placement](../../games/bof3/assets/import/field_placement.cpp) requires a unique area module and matching area number. The game reads the original disc executable once per load to locate the setup. It walks the original instructions, checks in-bounds positions, supported facing values and scene changes within the same script section, then rebuilds those operands on a copy. The executable counts toward the original archive budget.
- A [direct exit](../../games/bof3/assets/import/field_exits.cpp) can take its destination and facing from another direct exit in the same original table. A swap reads both original destinations before changing either row. Changing a trigger, conditional exit, pointer or instruction rejects the whole selection.

### Disc mount importer

Pass `--mod /path/to/overrides` for a directory or ZIP with an `emi/` tree. The [disc mount](../../games/bof3/assets/import/disc_mount.hpp) exposes the source to [CatalogSource](../../games/bof3/assets/import/catalog_source.cpp) through the VFS. This path accepts raw layers in argument order, without campaign manifests. It uses the same slot policy and can resize decoded entries. It budgets 256 MiB of overrides per archive. EMI payload lengths fit a 32-bit field.

## Source assets to cooked runtime packs

Modders edit open file formats directly instead of proprietary binary containers, while shipping builds load pre-validated cooked packs.

### Source asset formats

Registered in [`engine/core/format_adapters.hpp`](../../engine/core/format_adapters.hpp) and decoded asynchronously on `JobSystem` workers through `core::AssetSystem` and `AsyncVFS`:

| Asset class     | Authoring formats                                                                                        | Engine decoder (`engine/core` or `engine/client`)                                                                                                                  |
| --------------- | -------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Textures        | PNG, WebP, KTX2, QOI (plus JPEG/BMP/GIF/TGA)                                                             | `wuffs` (PNG/JPEG/BMP/GIF/TGA/WebP/QOI) + guarded `stb_image` fallback. KTX2 8-bit R/RG/RGB/BGR/RGBA/BGRA UNORM/SRGB (raw or Zstd) to RGBA8 for every authored mip |
| Sprites and VFX | PNG/WebP/KTX2 + Aseprite JSON (`frames`/`meta.frameTags`/`meta.slices`) + `.gpl` + `meta.bof3` ABR/STP   | Wuffs/KTX2 + JSON metadata + palette table (compatible with Aseprite and Godot)                                                                                    |
| Audio and music | WAV, OGG (`LOOPSTART`/`LOOPLENGTH`), FLAC; SoundFont 2 (`.sf2`) + SMF (`.mid`) + `.vab.json`/`.seq.json` | system `miniaudio` + `vorbisfile`/`opusfile` + PS1 VAB/SEP synth (compatible with Audacity and DAWs)                                                               |
| 3D areas/models | glTF 2.0 (`.glb`, `.gltf`) with `extras` collision/lighting metadata                                     | `cgltf` (compatible with Blender and Godot)                                                                                                                        |
| Video           | WebM (AV1+Opus), PS1 STR/MDEC                                                                            | system `dav1d` + `libopus` (`IMovieSource`), built-in MDEC (permissively licensed, without FFmpeg)                                                                 |
| Fonts           | TTF, OTF, bitmap PNG                                                                                     | FreeType + HarfBuzz (13-language shaping)                                                                                                                          |
| Data and i18n   | UTF-8 JSON, TOML, CSV, Markdown                                                                          | `toml++`, JSON/CSV decoders, Markdown CommonMark/GFM (`md4c`) + TOML deep merge                                                                                    |
| Scripts         | Luau `.luau` (`--!strict` named types)                                                                   | Luau `0.751` compiler/AST + sandboxed VM                                                                                                                           |

### Presentation assets in the direct module

For `game_modern`, put these files under `assets/` in a declared pack and select it with
`--mod`. The host pins the asset inventory with the pack order. The
[loader](../../games/bof3/view/scene_overrides.cpp) reads the files at activation. A failed
reload keeps the previous bindings. An empty stack and `--vanilla` use the original scene.

The following `assets/materials/areas/024/ground.mat.toml` binds the opaque ground batch in
area 24. Use `draw_4480` in place of `ground` to address an untagged
[mesh draw ID](../../games/bof3/view/scene_terrain.cpp) directly. Each ID must be unique in
the visible area.

```toml
albedo = "textures/stone.png"
normal = "textures/ground.ktx2"
orm = "textures/stone_orm.png"
emissive = "CLEAR"
height = "textures/height.png"
palette_lut = "UNSET"
```

Omit a channel or use `"UNSET"` to inherit it. A path sets it from the declaring pack.
`"CLEAR"` restores the base channel. Use lowercase paths from the pack root or start with
`textures/` for `assets/textures/`. Two-channel KTX2 normals recover positive Z. ORM stores
linear occlusion, roughness and metalness in RGB order. Emission uses sRGB and alpha.
Height supplies normal alpha from a matching red channel. A palette LUT maps each albedo
red byte to a linear index in an RGBA image. The combined map and projected geometry budget
is 256 MiB. Individual map files may be up to 64 MiB.

Use `assets/models/areas/024/ground.glb` to replace the geometry. Its optional
`ground.model.toml` accepts a positive `scale`. Mesh coordinates are world units. The loader
retains node transforms, primitive material indices, animation tracks and signed glTF tangents.
The direct module projects the static pose with the draw's material. Author pigment in
`COLOR_0` and a separate floating-point multiplier in `_BOF3_SHADE` (1 is neutral).
Use `assets/sprites/7.png` to replace the party billboard for character 7.

An area can override individual lighting defaults in `assets/lighting/area_024.toml`.

```toml
[atmosphere]
ambient_color = [0.51, 0.58, 0.73]
key_color = [1.0, 0.89, 0.67]
time_of_day = 0.35
```

The following `assets/spells/91.vfx.toml` changes the impact motif and light of Flare.
The battle still resolves ability 91. Each impact uses an existing motif and the original
cast lifetime. Safety limits are 3 flashes per second, 0.18 accent intensity, 0.11 additive
contribution and a minimum bloom threshold of 0.92.

```toml
motif_id = 7
color = [0.2, 0.5, 1.0]
radius_vh = 0.28
intensity = 0.18
shader = "assets/shaders/ice.slang"
```

The optional Slang tint accepts only the following expression with three coefficients in
[0, 1]. The loader folds the coefficients into the impact light at activation. Imports,
resources and other statements are rejected.

```hlsl
float3 tint(float3 color) { return color * float3(0.6, 0.8, 1.0); }
```

### Replacement texture packs

Use `media/render/<width>x<height>-<hash>.<ext>`. Width and height are native dimensions. Hash the original decoded RGBA bytes with FNV-1a64 and write 16 lowercase hex digits. Supply a 4× image along each axis. The [pack loader](../../engine/modding/pack/pack.hpp) and [video bridge](../../games/bof3/bridge/video/video_bridge.cpp) validate replacement packs and refresh texture cache entries cleanly across generations.

| Layer type                      | Accepted formats under `media/render/`                                            |
| ------------------------------- | --------------------------------------------------------------------------------- |
| SDK pack (`pack.toml`)          | `.png`, `.jpg`/`.jpeg`, `.bmp`, `.gif`, `.tga`, `.webp`, `.qoi`, `.ktx2`, `.rgba` |
| v1 texture archive (`mod.toml`) | `.png` only (other formats under `media/render/` reject the selection)            |

PNG replacements use 4× RGB or RGBA. A `.rgba` file contains tightly packed 4× RGBA8 with
exactly `64 × native-width × native-height` bytes.

#### Texture choices

Use an indexed source and its palette when the game changes colors at runtime. Preserve source
coordinates, palette selection and transparent texels through the final sampling step. Use a
lossless, exact-RGB WebP for single images that need the RGB under transparent pixels. The
[WebP encoder](https://developers.google.com/speed/webp/docs/cwebp) requires `-lossless -exact`
to preserve those bytes. Specify `-m 6` for an offline size-oriented encode.

For authored mip chains, use 2D KTX2 with raw or Zstandard-compressed levels. The
[semantic texture loader](../../engine/core/asset_loader_texture.cpp) retains every decoded level.
The [renderer](../../engine/client/render/renderer_texture.cpp) validates the dimensions and byte
counts before upload. A consumer requesting a single image still receives the base level.
Provide each successive level at half the previous width and height, rounded down with a minimum
of one texel. Keep the two axes independent for non-square images.

| Source content                      | Recommended representation                    | Verification                                                                                                    |
| ----------------------------------- | --------------------------------------------- | --------------------------------------------------------------------------------------------------------------- |
| Albedo and transparent sprite edges | RGBA8 with the intended transfer function     | Compare RGBA bytes, palette variants and cutout coverage at each distance.                                      |
| Tangent normals                     | Linear RG8 XY or RGB8 XYZ                     | Recover positive Z for tagged XY values and retain B for authored XYZ. Check mirrored UVs and rotated lighting. |
| Occlusion, roughness and metalness  | Linear RGB8 in that order                     | Check each channel independently with a constant light and camera.                                              |
| Emission                            | Separate color and authored source parameters | Compare a source-enabled frame against the same frame with only its energy disabled.                            |

Supported eight-bit `VkFormat` pairs for UNORM and sRGB are 9/15 (R), 16/22 (RG), 23/29
(RGB), 30/36 (BGR), 37/43 (RGBA) and 44/50 (BGRA). Missing color channels become zero and
missing alpha becomes 255. BGR channels are reordered. The loader expects tightly packed,
nonoverlapping levels from a single 2D surface. Set depth and layer count to zero and face count
to one.

`KTXorientation` selects the origin. The decoder normalizes all four 2D origins to top-left at
every mip level. `KTXswizzle` selects four components from `rgba01` after BGR conversion and default
expansion. Repeated channels and constants are valid. These operations preserve encoded values.
They do not invert the normal's Y component or convert color spaces. For an RG8 normal map,
`rgba` and `grba` leave blue implicit so the renderer reconstructs positive Z. An explicit blue
selector such as the zero in `rg01` keeps that value.

The [KTX2 specification](https://registry.khronos.org/KTX/specs/2.0/ktxspec.v2.html) distinguishes
the storage scheme from the texture format. Scheme 2 inflates each Zstandard payload into the
original format. A block-compressed payload still needs a compatible decoder or device. The
format registry can inspect opaque containers, but the RGBA loader returns `UnsupportedCapability`
if it cannot provide pixels. Check [Vulkan format support](https://docs.vulkan.org/spec/latest/chapters/features.html)
before choosing a GPU-specific format. Retain the lossless path for critical masks, glyphs and
palette data.

Within one layer, `.rgba` wins over `.png` for the same key. Any other duplicate format is ambiguous. Later selected layers win for the same key, missing keys retain native pixels, and all selected files are validated atomically. Limits are 16 MiB per encoded file, 1 GiB of encoded data per world, a 64 MiB decoded cache (1024 entries), and decoded images no larger than 16384 pixels per 4× axis or 256 MiB. Ctrl+F6 reloads the selection and keeps the previous generation on error.

```toml
# textures.zip/pack.toml: SDK layer, non-PNG formats allowed
[pack]
id = "mod.my_textures"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
```

```text
textures.zip/
├── pack.toml
└── media/render/
    └── 256x192-0123456789abcdef.qoi
```

v1 texture archives instead use a root `mod.toml` with `api_version = 1`, `textures = true` (or `profile = "profile.toml"`), a name, and an ID equal to the file stem. Only `.png` keys are accepted. A display-profile archive may not include `media/render/`.

### Native pack cooking pipeline

Native pack cooking runs directly via `openbof --disc "$BOF3_DISC" --cook-pack <out.zip>` ([`cook_disc.cpp`](../../games/bof3/assets/import/cook_disc.cpp)); retail format includes remain isolated to `games/bof3/assets/formats/`, `games/bof3/assets/import/`, and `sdk/ffi/` in [`cmake/CheckLayerHygiene.cmake`](../../cmake/CheckLayerHygiene.cmake).

The [binary schema](../../games/bof3/assets/schema/cooked_content.hpp) covers the catalog, image tables, animations and field maps. The cooker also writes available UI textures as PNG and audio clips as PCM WAV. It sorts entries by path, stores per-file SHA-256 digests in `cook_manifest.json` and compresses nonempty entries with Zstd. Keep the archive local because it contains disc-derived assets.

The [importer verifier](../../games/bof3/assets/import/importer_abi.h) checks file coverage, digests and the required binary chunks. The hosts check declared digests during mounting. See [campaign startup](client.md#cooked-assets-and-ui-backends) for the runtime source requirement.

Higher-priority loose assets can override the mounted archive in development. Ctrl+F6 reloads scripts without cooking the archive again.
