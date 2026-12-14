# OpenBOF3 Modding & Pack Reference

OpenBOF3 uses one unified layered VFS package model across base games, DLCs, mods, and Total Conversions. Unpacked folders and `.pk4` (`.zip`) archives are 100% interchangeable in `AsyncVfs`.

## Pack Directory Layout

Every pack shares the same convention-over-configuration layout rooted at `pack.toml`:

```text
my_mod.pk4 (or loose folder my_mod/)
├── pack.toml
├── assets/
│   ├── textures/     # PNG, QOI, KTX2
│   ├── audio/        # WAV, FLAC, OGG Vorbis
│   ├── video/        # MPEG-1 (.mpg)
│   ├── models/       # glTF 2.0 (.glb / .gltf)
│   ├── fonts/        # TTF / OTF / bitmap PNG
│   └── shaders/
├── data/             # TOML / JSON / CSV (key-level deep merge)
├── locales/          # TOML UTF-8 translations (key-level deep merge)
└── scripts/
    ├── data.luau     # Stage 1: prototype declarations
    └── control.luau  # Stage 2: runtime RulePipeline & ECS hooks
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

## Two-Stage Luau Loader

### Stage 1 (`scripts/data.luau`)

Declares or patches prototypes in `PrototypeDb` with zero fixed count caps (e.g., adding items beyond retail index 256, custom Masters, custom Dragon Genes, or new areas):

```luau
data.extend({
    { type = "item", id = "item_300", price = 3000 },
    { type = "dragon_gene", id = "astral_void", hp_mult = 3.5, pwr_mult = 4.0 },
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

Live Luau hot reload (`LuauHost::reload_mod`) reloads `control.luau` in `< 5 ms` while preserving `saves.mods[mod_id]` and live world entities.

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
