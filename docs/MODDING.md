# OpenBOF modding and pack reference

## Compose UI mods

Use one `mod.toml` at the root of each `.zip`. A directory works during development.
The loader also reads legacy `.pk4` archives and prefers `.zip` for the same stem.
A bundle can contain just a manifest. This example requires an installed font, orders
an optional icon set before the bundle and rejects a conflicting theme.

```toml
[mod]
id = "reader"
version = "1.0.0"
dependencies = ["typeface", "? icons", "! old_theme"]
```

All ordered mods run `scripts/data.luau` before any run `scripts/data-updates.luau`,
then `scripts/data-final-fixes.luau`. Control scripts run last.

| Asset                  | Path                                                                                |
| ---------------------- | ----------------------------------------------------------------------------------- |
| Regular and bold faces | `fonts/ui.ttf`, `fonts/ui_bold.ttf` or TTF, OTF and TTC files under `assets/fonts/` |
| Font and UI sheet      | `ui/font_page.png`                                                                  |
| Pointer                | `ui/cursor_hand.png`                                                                |
| Individual icons       | `ui/icons/8x8/0.png`, `ui/icons/16x16/0.png` with zero-based decimal indices        |
| Named sheets           | `ui/chrome/<name>.png` or `assets/sprites/ui/<name>.png`                            |

Images accept PNG, WebP or uncompressed KTX2 at 1x, 2x or 4x the
[logical dimensions](../games/bof3/packs/base/ui/atlas.toml).
Mount priority wins across formats. Within a mount an individual icon replaces its sheet cell
and a named sheet replaces its region of the page. A vector face supplies mapped text cells
at equal or higher priority. The `--font` option supplies the highest priority regular face.
Use `--vanilla` to bypass overrides.

## Built-in packs

The base pack supplies the campaign rules. The [catalog](../games/bof3/packs/catalog.toml) lists
the optional packs. See [client setup](architecture/client.md#configure-modern-rules-and-classic-caps)
for launch examples.

| Pack                                                           | Role                                          |
| -------------------------------------------------------------- | --------------------------------------------- |
| [`base`](../games/bof3/packs/base/pack.toml)                   | Default campaign rules.                       |
| [`modern_preset`](../games/bof3/packs/modern_preset/pack.toml) | Groups the four optional rules below.         |
| [`world_tier`](../games/bof3/packs/world_tier/pack.toml)       | Scales enemy stats and reduces hazard damage. |
| [`true_hit_2rn`](../games/bof3/packs/true_hit_2rn/pack.toml)   | Applies a two-roll curve to hit chances.      |
| [`drop_pity`](../games/bof3/packs/drop_pity/pack.toml)         | Guarantees a rare drop at the pity threshold. |
| [`turn_regen`](../games/bof3/packs/turn_regen/pack.toml)       | Restores HP and AP each turn.                 |
| [`vanilla_caps`](../games/bof3/packs/vanilla_caps/pack.toml)   | Restores [classic limits](#classic-limits).   |

A dialogue pack supplies a root `dialogue.toml` using version 1. `locales/<locale>.toml` files are
deep-merged in selected-pack order for every line, speaker, choice, and ending key. Select at most
one story pack at a time; locale-only packs can overlay its text. Loading validates every
referenced key before anything is installed.

## Try a live mod

Set `BOF3_DISC` to your own USA disc image or extracted folder. Run this from the checkout root to
try the [sample controls](../games/bof3/tests/fixtures/campaign_control/scripts/control.luau) in a
separate profile.

```sh
make run ARGS="--mod games/bof3/tests/fixtures/campaign_control --profile build/control-demo"
```

1. Press **F10** to pause the campaign and open **Mods**. Use Up and Down to select a row. Left and
   Right do nothing until you start editing.
2. Select **Power**. Press Enter or Z, change the draft with Left or Right, and press X to discard
   it. Repeat and press Enter to apply. With a fresh profile the initial value is 2.
3. Select **Report** to see the applied value. Switch **Enabled** off to hide **Power**. The sample
   demonstrates the menu and persistence. It leaves combat unchanged.
4. Close with X or F10. Press **Ctrl+F6** to reload all selected packs. If a pack fails, the previous
   selection remains active. Fix the file and press Ctrl+F6 again.

## Preview packs with a disc

For a standalone editor session, set `engine_editor_config_t.pack_path` to `preview:` followed by
JSON. Use a JSON encoder for paths, especially on Windows. The sample controls above need the
base pack, so request both explicitly.

```text
preview:{"disc":"<your disc source>","pack":["games/bof3/packs/base","games/bof3/tests/fixtures/campaign_control"]}
```

The `pack` field accepts a directory or ZIP path, or a nonempty array of paths. Select only local
packs you trust. The planner verifies manifests and dependencies before the game module runs
their Luau stages in dependency order. A total conversion cannot share the preview with a disc.
The disc supplies data under `disc/`. The host pins script reads to the selected packs under
`mods/<id>/`. To inspect disc data alone, use `disc:<source>`. A plain path keeps the standalone
editor's root-level script behavior.

## Load Studio field edits

Choose **Create OpenBOF mod** in Studio, enter a name and select **Download ZIP**.
You can also create a directory with the two files below. The direct
module reads the same layout from a ZIP. Keep `pack.toml` at the archive root.

```sh
build/linux-dev/bin/openbof --disc "$BOF3_DISC" --game build/linux-dev/lib/game_modern.so \
  --mod /path/to/field-mod.zip
```

This example uses a standalone `pack.toml` with no base pack dependency.

```toml
[pack]
format_version = 1
id = "studio.mine_demo"
version = "1.0.0"
sdk_api_version = "1.0"
kind = "mod"
title = "Mine study"
```

Save the following as `field/edits.json`. These sample edits lower one floor, turn a
placement and move a single point. The mounted disc supplies the geometry and textures.

```json
{
  "schema": 1,
  "area": 24,
  "edits": [
    { "x": 102, "y": 2, "z": 18 },
    { "id": 0, "x": 100, "y": 3, "z": 13, "yaw": 90, "scale": 1 },
    { "id": 0, "vertex": 19, "local": [-0.375, 3.25, 0.25] }
  ]
}
```

Use the [field inspection commands](architecture/modern-4plane-and-pbr.md#edit-a-mounted-field)
to find placement and vertex IDs. Each file covers one area. Select multiple packs with
`--mod`. Later edits in resolved pack order and then file order replace earlier values for
the same floor cell, placement transform or vertex. These three targets are independent.

- A cell needs a textured floor and integer X and Z. Y sets the first corner in steps of
  0.125 cells. All four corners must fit from -16 to 15.875. Collision follows the slope.
- A placement needs a valid `id`, a position inside the map, Y from -128 to 127, yaw
  from -360 to 360 degrees and scale from 0.125 to 8. Positions are absolute.
- A vertex uses a zero-based index and three local coordinates from -128 to 128.
  The placement transform also applies to the edited vertex.

The loader accepts up to 1 MiB of field JSON across all selected packs. It validates every
entry against the mounted game before activating the selection. A missing target, invalid
coordinate, empty edit list, extra property or unsupported schema rejects the selection.
A failed reload keeps the previous field. A successful reload affecting the active field
replaces unsaved preview edits. Area entry and snapshot restore apply the selected edits
again. Removing the pack restores the disc geometry. The JSON accepts only data and
never runs scripts. `--vanilla` ignores mods. The campaign module does not apply these edits.

## Declare a menu

Create a directory with `pack.toml` and `scripts/control.luau`. Pass one `--mod` per directory or
ZIP archive. Each mod with controls gets its own page. A single page opens directly. Press X to
back out of a submenu.

Declare each control with a Luau table in `scripts/control.luau`. The client shows rows in
declaration order. The [SDK declarations](../sdk/luau/engine.d.luau) describe the argument types.

```luau
local enabled = false
ui.toggle {
    id = "tip", label = "Show tips", default = true,
    on_change = function(value) enabled = value end,
}
ui.action {
    id = "read", label = "Read tip", visible_when = "tip",
    on_press = function()
        if enabled then return "Visit camp to rest." end
        return nil
    end,
}
```

| Function                   | Fields and behavior                                                                                                       |
| -------------------------- | ------------------------------------------------------------------------------------------------------------------------- |
| `ui.toggle`                | Boolean `default` and optional `on_change(boolean)`.                                                                      |
| `ui.int`, `ui.slider`      | Signed integer `min`, `max`, `step`, `default` and optional `on_change(number)`. Defaults are 0, 100, 1, and the minimum. |
| `ui.choice`                | A nonempty `choices` array of labels. The default and callback use one-based indices.                                     |
| `ui.action`                | Required `on_press()` callback. Return an optional string for the status line.                                            |
| `ui.section`, `ui.submenu` | Create pages. Set `parent` to an earlier page ID to nest a row or another page.                                           |

Every row needs an `id` unique within the mod and a `label`. To conditionally display a row, set
`visible_when` to an earlier value control's ID and `equals` to the required value. Omitting
`equals` means true or 1.

When a mod loads, the client calls `on_change` with each restored or default value. It saves
committed edits to `mods.bin` in the profile directory. Keep both mod and control IDs stable.
Invalid values fall back to the row default. Removing a pack preserves its settings.

`saves.set(key, value)` stores strings in the same profile under the current mod ID. These values
survive Ctrl+F6 and flush to disk on normal shutdown. They are shared across that profile's card slots.
A crash can lose changes since startup. An unreadable profile disables writes so you can recover
the original file.

## Pack directory layout

Keep the manifest at the root of the folder or archive. Only include sections you use. This example
shows campaign paths.

```text
my_mod/
├── pack.toml
├── data/                       # TOML prototypes
├── emi/                        # Verified disc entry replacements
├── locales/                    # Optional dialogue locale layers
├── media/render/               # Replacement textures
├── dialogue.toml               # Optional opt-in story preview
└── scripts/
    ├── data.luau
    ├── data-updates.luau
    ├── data-final-fixes.luau
    └── control.luau
```

### Manifest (`pack.toml`)

```toml
[pack]
id = "mod.my_expansion"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod" # base | dlc | mod | total_conversion
load_after = ["bof3.base"]
conflicts = []

[dependencies]
"bof3.base" = "0.1.0"
```

The planner checks SDK versions, dependencies, and conflicts. The campaign honors
[request order](architecture/modding-and-assets.md#pack-order) after dependencies. Later layers win
when they supply the same asset. The campaign merges `locales/<locale>.toml` layers for dialogue
text and rejects `replaces`.

## Localized UI and game names

Load a language bundle with `--mod /path/to/languages.pk4 --lang fr-FR` alongside your usual
game and disc options. Both game modules read UTF-8 catalogs from the pinned pack list. For each
pack they merge `assets/localizations/<tag>.toml` and
`assets/localizations/<tag>/game_data.toml`, using lowercase tags from the fallback chain before
the selected tag. An optional `assets/localization.toml` applies last, regardless of tag.

For example, place this catalog in `assets/localizations/fr-fr.toml` in a local pack.

```toml
version = 1

[strings]
"ui.battle.cmd.attack" = "Attaquer"
"ui.camp.stock" = "Techniques"
```

The desktop settings menu shares `title.settings`, `tab.*.label`, `menu.hint.back`, `value.*`
and `setting.*` with Enhanced. OpenBOF-specific options use `ui.settings.*`. Existing
`ui.tab.*` overrides win over shared tab names. Missing strings retain their built-in fallback.

For personal disc dialogue translations, run Enhanced's `tools/l10n_tool.py import` on an
edited copy of your own export with `--reference <clean-export> --changes-only`. Mount the
result after the language bundle with another `--mod`. OpenBOF reads
`assets/localizations/dialogue.toml` using `game.dialogue.<archive-stem>.<slot>`. The disc
module presents text only when each native page finishes. Native code still owns timing,
choices and script execution. Dynamic substitutions, unresolved bytes and unsupported script
commands fall back to the original. The modern stepper checks page counts before using these
aliases. Its existing campaign keys take precedence.

Keep all extracted scripts and personal translations private.

## Reading packages from a tool

Link the smallest target that supplies the operations your tool needs.

| CMake target      | Entry point                                       | Use                                          |
| ----------------- | ------------------------------------------------- | -------------------------------------------- |
| `engine::pack`    | [Pack manifest](../engine/modding/pack/pack.hpp)  | Parse, validate, and resolve pack manifests. |
| `engine::modding` | [PackPlanner](../engine/modding/pack_planner.hpp) | Plan and verify pack load order and digests. |

## Two-stage Luau loader

### Read files from the current pack

The desktop game, headless host and standalone editor give each mod its own read-only mount.
Both `require("helpers.loot")` and `vfs` use that mount alone. The helper loads from
`helpers/loot.luau` or `scripts/helpers/loot.luau`. Replacing a mount clears that mod's module cache.

The desktop and headless hosts pin declared folders and archives in dependency order. Loose assets cannot
supply missing scripts, helpers or data. Reload activates all four stage files together, up to
32 MiB of source across packs. A failed stage keeps the previous scripts and mounts active.
Only hosts that isolate `mods/.pack_order` and each `mods/<id>/` provider may advertise
`ENGINE_SERVICE_CAP_PACK_VFS`. Earlier hosts retain their existing script loader.

`vfs.exists(path)` and `vfs.is_directory(path)` return booleans. `vfs.resolve_path(path)` returns
the canonical pack-relative name of an existing entry. `vfs.file_size(path)` returns the file
size in bytes. `vfs.read_text(path)` preserves the file contents, including empty strings. Missing
entries, absolute paths and parent traversal return `false` for predicates and `nil` for values.
Text and module reads each allow up to 4 MiB. Smaller script and memory quotas lower this limit.
An oversized text read returns `nil`, and an unavailable module raises a Luau error.

### Stage 1 (`scripts/data.luau`)

Run all `data.luau` scripts in pack order, then all `data-updates.luau` scripts, then all
`data-final-fixes.luau` scripts. Only validated prototype changes carry over to play. Register
event handlers, systems, rules, and UI in the control script.

The [base data script](../games/bof3/packs/base/scripts/data.luau) registers the `retail_base`
prototype with `data.extend`. To change menu repeat timing, use the campaign's `timing` category.

```luau
data.extend({
    { type = "timing", id = "campaign", repeat_delay = 6, repeat_interval = 2 },
})
```

The campaign also accepts `encounter` and `progression` records.
The SDK can validate additional schemas registered by other games.

### Stage 2 (`scripts/control.luau`)

Register a callback with `rules.add`. This example adds 50 to positive normal-attack damage dealt
by the party and counts control starts in the mod's profile.

```luau
local visits = tonumber(saves.get("visits")) or 0
saves.set("visits", tostring(visits + 1))

rules.add("bof3.luau_damage_mod", "my_damage_bonus", "after", 20, function(val, cancelled)
    return val + 50, cancelled
end)
```

The campaign runs `bof3.luau_damage_mod` once per positive party hit after the critical-hit
calculation. The tag is `damage`. Enemy attacks and misses skip this callback. The campaign also
exposes `bof3.luau_encounter_mod` for scaled field distance. Its tag is `encounter` and
`rules.param("running")` returns 1 or 0. Both pipelines run the before, resolve, and after stages.
The runtime quarantines a rule that fails.

Ctrl+F6 prepares new data, validates controls and media, and installs the new systems in the game's
`sim::SimRuntime`. A rejected selection leaves the old callbacks, saves, and live state intact. The
game freezes disc archive contents at startup. Restart to apply
[field edits](architecture/modding-and-assets.md#import-field-pack-edits) or other EMI changes. The
SDK also supports [reloading a single control script](architecture/modding-and-assets.md#control-scripts).

## Custom areas in the SDK

The SDK exposes these records for games that implement custom areas. The campaign does not yet load
them.

- `custom_area`: Dimensions (`width`, `height`), arrival `spawn_x` / `spawn_y`, retail
  `atlas_source` (e.g. `"area002"`), optional `floor_tile_x` / `floor_tile_y`, `safe_zone`,
  `all_items_shop`, and `bgm_area`.
- `custom_area_region`: Rectangular patches with corner heights (`height`, `h0`..`h3`, or
  `ramp_dir` + `height_start` / `height_end`), retail cell codes (`0x00` walkable floor, `0x10`
  wall, `0x70` one-way jump-down ledge, `0xB0`..`0xB8` directional climbable ladders), and
  automatic 3D vertical cliff walls.
- `custom_area_entity`: NPCs, chests, retail/mod portals (`portal`), battle & boss spawners
  (`battle_spawner`, `boss_spawner`), RPG stations (`shop`, `inn`, `camp`, `master`, `skills`,
  `party_station`), side-activity portals (`activity_portal`), chapter portals (`chapter_portal`),
  and field action obstacles (`target`).
- `custom_area_trigger`: Spatial step-on triggers that display banners, warp, or emit
  `LuauNamedEvent`s to Stage 2 `control.luau`.

## Classic limits

The [vanilla_caps pack](../games/bof3/packs/vanilla_caps/pack.toml) and its
[control script](../games/bof3/packs/vanilla_caps/scripts/control.luau) opt back into original
PlayStation limits (party size, stats, level, gear slots, item stacks, zenny, and village food) via
rule pipelines. Without that pack, native C++23 gameplay runs uncapped. See
[progression limits](architecture/modding-and-assets.md#progression-limits) for details.

## Total conversions and standalone headless boot

Repeat `--pack` to combine folders and ZIP archives. For example, `host_headless --pack base --pack tuning.zip --ticks 120`
loads both manifests. Each `--provider library=source` supplies assets only. Use `--disc` when the game needs
the original source. The `--vanilla` policy disables pack scripts.

With `--game`, modules that expose `reload_mods` own script activation. The campaign and modern modules run
the four entries under `scripts/` in their own game session. The modern session applies character changes
before seeding the initial roster. Reload preserves live party progress. Standalone runs and modules without
`reload_mods` use the host VM, including its root-level script aliases. Headless telemetry counts prototypes
in the host VM only.

A pack with `type = "total_conversion"` boots directly on `host_headless` with no BOF3 assets or
disc importers (see [`sdk/tests/external/pack.toml`](../sdk/tests/external/pack.toml)):

```sh
./build/linux-dev/bin/host_headless \
  --pack sdk/tests/external \
  --game ./path/to/libyour_game.so \
  --ticks 120 --verify-zero-alloc --verify-formats
```
