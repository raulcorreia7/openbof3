# OpenBOF Modding & Pack Reference

## Try a live mod

From the checkout root, build the SDL GPU preset and set `BOF3_DISC` to your own CUE file. Launch the client with the [Astral manifest](../games/bof3/packs/astral/mod.toml) and a separate profile.

```sh
./build/linux-sdl-gpu/bin/openbof \
  --mod games/bof3/packs/astral --profile build/astral-profile
```

1. Open **Mods**. Press Up or Down to browse. Left and Right leave all values intact until you press Enter to edit one.
2. Select **Power**, change its multiplier with the arrow keys, then press X to discard the draft. Repeat and press Enter to apply the change. **Check power** reports the current multiplier.
3. Turn **Boost** off and the **Power** slider disappears. **Tactics** opens a second page. **Focus** opens another page with an integer bonus. Press X to return.
4. Edit the message in [control.luau](../games/bof3/packs/astral/scripts/control.luau). Press F6 to reload the control scripts. Run **Check power** again.
5. Open **Developer Test Area**. The [data script](../games/bof3/packs/astral/scripts/data.luau) supplies six active party slots, a level 500 leader, an Astral Master and an Aurora Dragon Gene. Change the data script and restart the client to apply new prototypes.

With the USA disc mounted, the Developer Test Area starts with the entire roster, all Masters and Dragon Genes, and every named ability. Choose **Cheats** → **All skills** to switch between the full book and abilities each member has learned. Turn it off to test Examine and Skill Ink. The diary keeps the setting and learned abilities separately.

## Declare a menu

Create a loose mod directory containing `mod.toml`, `scripts/control.luau` and an optional `scripts/data.luau`. Use the manifest format below. Pass the directory to `--mod`, or pass a parent directory to load its immediate child directories containing `mod.toml`. Each mod receives a page in the overlay. A single mod opens directly.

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

The client applies restored values through `on_change` when loading or reloading a mod. A committed change calls the same callback before saving the values to `mod-<id hash>.toml` in the profile directory. Keep IDs stable across edits. Profile settings belong to the player. Use `saves.set` for progress that belongs to a particular Save Diary.

## Pack directory layout

The SDK supports loose folders and archives through its layered VFS. The interactive script loader reads loose directories so the client can reload edited scripts. A single folder may also use the existing `pack.toml` name.

```text
my_mod.pk4 (or loose folder my_mod/)
├── pack.toml
├── assets/
│   ├── textures/     # PNG, QOI, KTX2
│   ├── audio/        # WAV, FLAC, OGG Vorbis
│   ├── video/        # WebM (AV1+Opus, .webm)
│   ├── models/       # glTF 2.0 (.glb / .gltf)
│   ├── fonts/        # TTF / OTF / bitmap PNG
│   └── shaders/
├── data/             # TOML tables (key-level deep merge)
├── locales/          # TOML UTF-8 translations (key-level deep merge)
└── scripts/
    ├── data.luau             # Declare prototypes
    ├── data-updates.luau     # Amend declarations
    ├── data-final-fixes.luau # Apply final edits
    └── control.luau          # Register runtime rules and systems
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

- **Priority order**: loose dev folder > enabled mods (topological dependency order) > DLCs > base pack.
- **VFS provenance**: `AsyncVfs::resolve_provenance(path)` reports which pack won any binary override.
- **Key-level deep merge**: `data/` and `locales/` TOML tables merge recursively via `deep_merge_toml_layers`, patching overridden keys without clobbering untouched sibling keys.
- **Compatibility**: `requires_sdk` semver mismatches and declared `conflicts` are rejected with diagnostics before boot.

## Reading packages from a tool

Link the smallest target that supplies the operations your tool needs.

| CMake target                    | Entry point                                                                         | Use                                                                   |
| ------------------------------- | ----------------------------------------------------------------------------------- | --------------------------------------------------------------------- |
| `openbof3::sdk_modding_data`    | [PrototypeRegistry](../sdk/modding/include/openbof3/modding/prototype_registry.hpp) | Validate and apply TOML prototype edits in memory.                    |
| `openbof3::sdk_modding_package` | [mount_package](../sdk/modding/include/openbof3/modding/package.hpp)                | Read a VFS mount and retain the same asset aliases for later lookups. |
| `openbof3::sdk_modding_host`    | [mount_package_from_path](../sdk/modding/include/openbof3/modding/package_host.hpp) | Open a host folder or ZIP archive and run the same package reader.    |
| `openbof3::sdk_modding`         | [Two-stage loader](../sdk/modding/include/openbof3/modding/mod_loader.hpp)          | Run scripts against the simulation.                                   |

Use `load_package_from_mount` if you only need the owned documents and script text. The reader prefers `pack.toml` and falls back to `mod.toml` only when the first file is absent. A malformed manifest fails the load. Scripts are optional.

`PackageReadLimits` defaults to 4 MiB per script, 16 MiB per document and 128 MiB total. The reader checks the reported size against the smaller of the per-file limit and the remaining budget before opening a file. The total includes the cook manifest, pack manifest, TOML data, translations and scripts. Assets read later have their own limits.

The [Luau bridge](../sdk/modding/include/openbof3/modding/prototype_luau.hpp) provides `import_from_luau_db(registry, db)` and `export_to_luau_db(registry, db)`. Pass the registry as the first argument when migrating from the former member functions. A rejected prototype batch leaves existing rows and their provenance intact.

## Two-Stage Luau Loader

### Stage 1 (`scripts/data.luau`)

With the USA disc mounted, the client populates `PrototypeDb` with seven `character`, 17 `master` and 18 `dragon_gene` records before loading data scripts. IDs use lowercase names without apostrophes. The `???` gene uses `question`. The opening Whelp has a separate `dragon_form` record with ID `whelp`. Changes to the regular party apply when it replaces Whelp or when you enter the Developer Test Area from the title screen.

The following script changes Ryu's starting HP, adds an extra lesson to Bunyan's apprenticeship and defines a new gene. The battle menu reads `ap_cost` from the gene. The `dragon_splice` records carry the combinations, stat multipliers and skills, including separate rows for the three Kaiser variants. You can patch a result such as `trygon` without changing the costs of its component genes.

Skill numbers are indices in the disc ability table. The first lesson uses `milestone_level` and `milestone_skill`, followed by contiguous suffixes `_1`, `_2` and so on. The client also processes `party_member` records in ascending ID order when forming the regular party, adding members as needed. Each record can name a `master`, choose a target `level` and grant additional `exp`. A target below the character's current level leaves that level intact.

Each `growth` record uses a character ID and target level, such as `ryu_4`. Its `exp` field is cumulative. The `hp`, `ap`, `pwr`, `def`, `agl` and `intel` fields are gains for that level before Master adjustments. Optional `skill_0`, `skill_1` and later entries teach abilities. Beyond the character's `growth_levels`, the engine continues at the last nonzero EXP interval using the default growth profile. To extend the table, add growth records and update the character's `growth_levels` and `growth_step`.

```luau
data.patch("character", "ryu", { hp = 30 })
data.patch("master", "bunyan", { milestone_level_4 = 12, milestone_skill_4 = 91 })
data.extend({
    { type = "dragon_gene", id = "astral_void", ap_cost = 6, hp_mult = 3.5, pwr_mult = 4.0, skill_0 = 131 },
})
```

### Stage 2 (`scripts/control.luau`)

Attaches runtime `RulePipeline` hooks and persists mod-scoped save data via `saves.get` / `saves.set` (automatically isolated under `saves.mods[mod_id]`):

```luau
local visits = tonumber(saves.get("visits")) or 0
saves.set("visits", tostring(visits + 1))

rules.add("bof3.luau_damage_mod", "my_damage_bonus", "after", 20, function(val, cancelled)
    return val + 50, cancelled
end)
```

Live Luau reload replaces control hooks and UI callbacks while retaining mod saves and live world entities. The client reruns control scripts in pack order. A syntax error leaves that script's previous callbacks in place.

## Custom Mod-Defined Areas & `dev-gym` Sandbox

Mods can declare brand-new playable areas in Stage 1 (`scripts/data.luau`) using `custom_area`, `custom_area_region`, `custom_area_entity`, and `custom_area_trigger` prototypes while reusing retail disc tile atlases and sprites (zero synthetic placeholder textures):

- `custom_area`: Dimensions (`width`, `height`), arrival `spawn_x` / `spawn_y`, retail `atlas_source` (e.g. `"area002"`), optional `floor_tile_x` / `floor_tile_y`, `safe_zone`, `all_items_shop`, and `bgm_area`.
- `custom_area_region`: Rectangular patches with corner heights (`height`, `h0`..`h3`, or `ramp_dir` + `height_start` / `height_end`), retail cell codes (`0x00` walkable floor, `0x10` wall, `0x70` one-way jump-down ledge, `0xB0`..`0xB8` directional climbable ladders), and automatic 3D vertical cliff walls.
- `custom_area_entity`: NPCs, chests, retail/mod portals (`portal`), battle & boss spawners (`battle_spawner`, `boss_spawner`), RPG stations (`shop`, `inn`, `camp`, `master`, `skills`, `party_station`), side-activity portals (`activity_portal`), chapter portals (`chapter_portal`), and field action obstacles (`target`).
- `custom_area_trigger`: Spatial step-on triggers that display banners, warp, or emit `LuauNamedEvent`s to Stage 2 `control.luau`.

An opt-in Dev Sandbox pack ships in [`mods/dev-gym/mod.toml`](../mods/dev-gym/mod.toml) ([`data.luau`](../mods/dev-gym/scripts/data.luau), [`control.luau`](../mods/dev-gym/scripts/control.luau)) combining height steps, a `0x70` one-way ledge, a `0xB3` climbable ladder, spatial triggers, Party & All-18-Dragon-Genes, normal/wildcard/chapter boss spawners, Shop/Inn/Master/Skill-Ink/Camp stations, Side-Activity portals, and `SCENA00`..`SCENA19` chapter portals in one room. Launch directly with `--dev-gym` or open it from the **Mods** menu:

```sh
./build/linux-sdl-gpu/bin/openbof --disc "$BOF3_DISC" --dev-gym
```

## Classic Retail Caps (`vanilla_caps`)

Engine and game C++ code contain zero hardcoded PS1 gameplay ceilings (party size, HP/AP/stats, level, equipment slots, item stacks, and Zenny are uncapped by default). Classic console caps live exclusively in the opt-in compatibility pack [`games/bof3/packs/vanilla_caps/pack.toml`](../games/bof3/packs/vanilla_caps/pack.toml) and [`games/bof3/packs/vanilla_caps/scripts/control.luau`](../games/bof3/packs/vanilla_caps/scripts/control.luau).

## Total Conversions & Standalone Headless Boot

A pack with `type = "total_conversion"` boots directly on `openbof3_headless` with zero BOF3 assets or legacy adapters (see [`games/sandbox/pack.toml`](../games/sandbox/pack.toml)):

```sh
./build/linux-debug/engine/hosts/headless/openbof3_headless \
  --pack games/sandbox \
  --game ./build/linux-debug/games/sandbox/libsandbox_game.so \
  --ticks 120 --verify-zero-alloc --verify-formats
```
