# OpenBOF Modding & Pack Reference

## Try a dialogue preview pack

Select the [sample story pack](../games/bof3/packs/dialogue_preview/pack.toml) in a fresh profile:

```sh
make run ARGS="--mod games/bof3/packs/dialogue_preview --profile build/dialogue-demo"
```

Enter the field and press **Select** (Backspace or R). **Up/Down** moves between choices, **Confirm** advances or chooses, and **Cancel** closes the preview. The preview does not advance the provider simulation while open. F6 reloads the story and locale files; a failed reload keeps the previous story, text and world state. An active story keeps its cursor and named state when reloaded with the same story ID.

A dialogue pack supplies a root `dialogue.toml` using version 1. `locales/<locale>.toml` files are deep-merged in selected-pack order for every line, speaker, choice and ending key. Select at most one story pack at a time; locale-only packs can overlay its text. The sample includes English and Japanese (`ja`) layers; the campaign preview selects English by default. Loading validates every referenced key before anything is installed.

## Try a live mod

Set `BOF3_DISC` to your own USA disc image or extracted folder. Run this from the checkout root to try the [sample controls](../games/bof3/tests/fixtures/campaign_control/scripts/control.luau) in a separate profile.

```sh
make run ARGS="--mod games/bof3/tests/fixtures/campaign_control --profile build/control-demo"
```

1. Press **F10** to pause the campaign and open **Mods**. Use Up and Down to select a row. Left and Right do nothing until you start editing.
2. Select **Power**. Press Enter or Z, change the draft with Left or Right and press X to discard it. Repeat and press Enter to apply. With a fresh profile the initial value is 2.
3. Select **Report** to see the applied value. Switch **Enabled** off to hide **Power**. The sample demonstrates the menu and persistence. It leaves combat unchanged.
4. Close with X or F10. Press **F6** to reload all selected packs. If a pack fails, the previous selection remains active. Fix the file and press F6 again.

## Declare a menu

Create a directory with `pack.toml` and `scripts/control.luau`. Pass one `--mod` per directory or ZIP archive. Each mod with controls gets its own page. A single page opens directly. Press X to back out of a submenu.

Declare each control with a Luau table in `scripts/control.luau`. The client shows rows in declaration order. The [SDK declarations](../sdk/luau/openbof3.d.luau) describe the argument types.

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

| Function                   | Fields and behavior                                                                                                      |
| -------------------------- | ------------------------------------------------------------------------------------------------------------------------ |
| `ui.toggle`                | Boolean `default` and optional `on_change(boolean)`.                                                                     |
| `ui.int`, `ui.slider`      | Signed integer `min`, `max`, `step`, `default` and optional `on_change(number)`. Defaults are 0, 100, 1 and the minimum. |
| `ui.choice`                | A nonempty `choices` array of labels. The default and callback use one-based indices.                                    |
| `ui.action`                | Required `on_press()` callback. Return an optional string for the status line.                                           |
| `ui.section`, `ui.submenu` | Create pages. Set `parent` to an earlier page ID to nest a row or another page.                                          |

Every row needs an `id` unique within the mod and a `label`. To conditionally display a row, set `visible_when` to an earlier value control's ID and `equals` to the required value. Omitting `equals` means true or 1.

When a mod loads, the client calls `on_change` with each restored or default value. It saves committed edits to `mods.bin` in the profile directory. Keep both mod and control IDs stable. Invalid values fall back to the row default. Removing a pack preserves its settings.

`saves.set(key, value)` stores strings in the same profile under the current mod ID. These values survive F6 and flush to disk on normal shutdown. They are shared across that profile’s card slots. A crash can lose changes since startup. An unreadable profile disables writes so you can recover the original file.

## Pack directory layout

Keep the manifest at the root of the folder or archive. Only include sections you use. This example shows campaign paths.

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

The planner checks SDK versions, dependencies and conflicts. The campaign honors [request order](architecture/modding-and-assets.md#pack-order) after dependencies. Later layers win when they supply the same asset. The campaign merges `locales/<locale>.toml` layers for dialogue text and rejects `replaces`.

## Reading packages from a tool

Link the smallest target that supplies the operations your tool needs.

| CMake target                   | Entry point                                                                        | Use                                                                   |
| ------------------------------ | ---------------------------------------------------------------------------------- | --------------------------------------------------------------------- |
| `openbof::sdk_modding_data`    | [PrototypeRegistry](../sdk/modding/include/openbof/modding/prototype_registry.hpp) | Validate and apply TOML prototype edits in memory.                    |
| `openbof::sdk_modding_package` | [MountPackage](../sdk/modding/include/openbof/modding/package.hpp)                 | Read a VFS mount and retain the same asset aliases for later lookups. |
| `openbof::sdk_modding_host`    | [MountPackageFromPath](../sdk/modding/include/openbof/modding/package_host.hpp)    | Open a host folder or ZIP archive and run the same package reader.    |
| `openbof::sdk_modding`         | [Two-stage loader](../sdk/modding/include/openbof/modding/mod_loader.hpp)          | Run scripts against the simulation.                                   |

Use `LoadPackageFromMount` if you only need the owned documents and script text. The reader prefers `pack.toml` and falls back to `mod.toml` only when the first file is absent. A malformed manifest fails the load. Scripts are optional.

`PackageReadLimits` defaults to 4 MiB per script, 16 MiB per document and 128 MiB total. The reader checks the reported size against the smaller of the per-file limit and the remaining budget before opening a file. The total includes the cook manifest, pack manifest, TOML data, translations and scripts. Assets read later have their own limits.

The [Luau bridge](../sdk/modding/include/openbof/modding/prototype_luau.hpp) provides `ImportFromLuauDb(registry, db)` and `ExportToLuauDb(registry, db)`. Pass the registry as the first argument when migrating from the former member functions. A rejected prototype batch leaves existing rows and their provenance intact.

## Two-Stage Luau Loader

### Stage 1 (`scripts/data.luau`)

Run all `data.luau` scripts in pack order, then all `data-updates.luau` scripts, then all `data-final-fixes.luau` scripts. Only validated prototype changes carry over to play. Register event handlers, systems, rules and UI in the control script.

The [Quick menus pack](../games/bof3/packs/quick_menus/scripts/data.luau) changes repeat timing and rewards. The [Fast start example](../games/bof3/packs/fast_start/README.md) shows all three phases. A minimal timing change uses the campaign’s `timing` category.

```luau
data.extend({
    { type = "timing", id = "campaign", repeat_delay = 6, repeat_interval = 2 },
})
```

The campaign also accepts `menu_label`, `combat_formula`, `encounter` and `progression` records. The SDK can validate additional schemas registered by other games.

### Stage 2 (`scripts/control.luau`)

Register a callback with `rules.add`. This example adds 50 to positive normal-attack damage dealt by the party and counts control starts in the mod’s profile.

```luau
local visits = tonumber(saves.get("visits")) or 0
saves.set("visits", tostring(visits + 1))

rules.add("bof3.luau_damage_mod", "my_damage_bonus", "after", 20, function(val, cancelled)
    return val + 50, cancelled
end)
```

The campaign runs `bof3.luau_damage_mod` once per positive party hit after the critical-hit calculation. The tag is `damage`. Enemy attacks and misses skip this callback. The campaign also exposes `bof3.luau_encounter_mod` for scaled field distance. Its tag is `encounter` and `rules.param("running")` returns 1 or 0. Both pipelines run the before, resolve and after stages. The runtime quarantines a rule that fails.

F6 prepares new data, validates controls and media, and installs the new systems in the game’s simulation world. A rejected selection leaves the old callbacks, saves and live world intact. The game freezes disc archive contents at startup. Restart to apply [field edits](architecture/modding-and-assets.md#import-studio-field-edits) or other EMI changes. The SDK also supports [reloading a single control script](architecture/modding-and-assets.md#control-scripts).

## Custom areas in the SDK

The SDK exposes these records for games that implement custom areas. The campaign does not yet load them.

- `custom_area`: Dimensions (`width`, `height`), arrival `spawn_x` / `spawn_y`, retail `atlas_source` (e.g. `"area002"`), optional `floor_tile_x` / `floor_tile_y`, `safe_zone`, `all_items_shop`, and `bgm_area`.
- `custom_area_region`: Rectangular patches with corner heights (`height`, `h0`..`h3`, or `ramp_dir` + `height_start` / `height_end`), retail cell codes (`0x00` walkable floor, `0x10` wall, `0x70` one-way jump-down ledge, `0xB0`..`0xB8` directional climbable ladders), and automatic 3D vertical cliff walls.
- `custom_area_entity`: NPCs, chests, retail/mod portals (`portal`), battle & boss spawners (`battle_spawner`, `boss_spawner`), RPG stations (`shop`, `inn`, `camp`, `master`, `skills`, `party_station`), side-activity portals (`activity_portal`), chapter portals (`chapter_portal`), and field action obstacles (`target`).
- `custom_area_trigger`: Spatial step-on triggers that display banners, warp, or emit `LuauNamedEvent`s to Stage 2 `control.luau`.

## Classic limits

The [vanilla_caps script](../games/bof3/packs/vanilla_caps/scripts/control.luau) declares optional rule pipelines. The campaign still uses fixed-width party and save records and has yet to connect all eight limits. The [wide_stats pack](../games/bof3/packs/wide_stats/pack.toml) changes [campaign progression limits](architecture/modding-and-assets.md#progression-limits) within those record widths.

## Total Conversions & Standalone Headless Boot

A pack with `type = "total_conversion"` boots directly on `openbof_headless` with zero BOF3 assets or legacy adapters (see [`sdk/tests/external/pack.toml`](../sdk/tests/external/pack.toml) or scaffold one with `tools/scaffold.py`):

```sh
./build/linux-debug/bin/openbof_headless \
  --pack sdk/tests/external \
  --game ./path/to/libyour_game.so \
  --ticks 120 --verify-zero-alloc --verify-formats
```
