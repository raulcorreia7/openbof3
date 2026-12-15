# OpenBOF3 Modding Source Asset & `.pk4` Pack Spec

OpenBOF3 mods are authored in plain, human-readable, diff-friendly source formats and cooked into
deterministic runtime `.pk4` archives (standard ZIP containers with embedded `cook_manifest.json`
and SHA-256 checksums) via `tools/cook/openbof_cook.py`.

## Source Directory Layout

```text
my_mod/
├── pack.toml                    # Manifest (or mod.toml; normalized to pack.toml on cook)
├── data/                        # Plain UTF-8 TOML prototype definitions & overrides
│   ├── items.toml
│   ├── skills.toml
│   ├── enemies.toml
│   ├── formations.toml
│   ├── areas.toml
│   ├── quests.toml
│   └── recipes.toml
├── locales/                     # Plain UTF-8 TOML string tables (key-level deep merge)
│   └── en.toml
├── assets/
│   ├── textures/                # PNG (validated signature, IHDR, chunk CRC32, IEND)
│   ├── audio/                   # WAV (RIFF/WAVE PCM/Float) or OGG (Vorbis/Opus)
│   ├── models/                  # Optional glTF 2.0 (.glb / .gltf)
│   ├── fonts/                   # Optional TTF / OTF / bitmap PNG
│   └── shaders/                 # Optional shader sources
└── scripts/
    ├── data.luau                # Stage 1a: prototype registration
    ├── data-updates.luau        # Stage 1b: cross-mod prototype updates
    ├── data-final-fixes.luau    # Stage 1c: final Stage 1 adjustments
    └── control.luau             # Stage 2: runtime hooks, triggers, events, UI
```

## Manifest (`pack.toml`)

```toml
[pack]
id = "mod.my_expansion"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod" # base | dlc | mod | total_conversion
load_after = ["core.base"]
conflicts = []
replaces = []

[dependencies]
"core.base" = "1.0.0"
```

## Prototype TOML Schema (`data/*.toml`)

Zero fixed-array caps: mods may define unlimited prototypes across all 7 built-in categories
(`item`, `skill`, `enemy`, `formation`, `area`, `quest`, `recipe`) plus custom categories.

| Category    | Required Fields                         | Common Optional Fields & Cross-References                                     |
| ----------- | --------------------------------------- | ----------------------------------------------------------------------------- |
| `item`      | `id`, `name`                            | `kind`, `price >= 0`, `power`, `max_stack >= 1`, `consumable`, `icon`, `tags` |
| `skill`     | `id`, `name`                            | `ap_cost >= 0`, `power`, `element`, `target`, `tags`                          |
| `enemy`     | `id`, `name`, `hp >= 1`                 | `ap`, `attack`, `defense`, `agility`, `exp`, `gold`, `skills -> skill`, `drops -> item`, `sprite` |
| `formation` | `id`, `name`, `enemies -> [enemy]`      | `weight >= 1`, `boss`, `bgm`                                                  |
| `area`      | `id`, `name`                            | `map_id`, `formations -> [formation]`, `encounter_rate >= 0`, `bgm`, `safe_zone` |
| `quest`     | `id`, `name`                            | `stages`, `prerequisites -> [quest]`, `reward_items -> [item]`, `reward_exp`, `reward_gold`, `repeatable` |
| `recipe`    | `id`, `name`, `ingredients -> [item]`, `result -> item` | `result_count >= 1`, `cost >= 0`, `station`                                   |

Overrides patch existing prototypes without clobbering untouched sibling fields. Use either the
keyed table syntax or array-of-tables syntax (do not mix both in the same file):

```toml
# Keyed table syntax
[override.item.herb]
price = 25
```

```toml
# Array-of-tables syntax
[[override]]
category = "enemy"
id = "goblin"
hp = 120
```

## Source Asset Validation Rules

- **TOML** (`pack.toml`, `data/*.toml`, `locales/*.toml`): UTF-8, valid TOML syntax, LF-normalized on cook. Data files are validated against category schemas and checked for duplicate IDs.
- **PNG** (`*.png`): Valid 8-byte PNG signature, valid `IHDR` dimensions/color-type/bit-depth, valid CRC32 on every chunk, `IDAT` and terminating `IEND` present. Stored uncompressed (`ZIP_STORED`) inside `.pk4`.
- **WAV** (`*.wav`): Valid `RIFF....WAVE` container, valid `fmt ` chunk (PCM/IEEE float, channels >= 1, sample rate >= 8000 Hz, 8/16/24/32-bit), non-empty `data` chunk. Compressed with `ZIP_DEFLATED`.
- **OGG** (`*.ogg`): Valid `OggS` page capture, stream version 0, consistent segment table, Vorbis or Opus header detected. Stored uncompressed (`ZIP_STORED`) inside `.pk4`.
- **Luau** (`*.luau`): Valid UTF-8 with zero NUL bytes, LF-normalized on cook, rejects path-traversal `require("..")`.

## Deterministic Runtime `.pk4` Pack Contract

1. Standard unencrypted ZIP readable directly by `foundation::host::make_zip_mount` (`ZIP_CHECKCONS`).
2. Lexicographically sorted forward-slash paths, zero case-insensitive collisions, fixed ZIP timestamp (`1980-01-01 00:00:00`), fixed UNIX permissions (`0644`), no directory-only entries.
3. Embedded `cook_manifest.json` records `format_version`, pack metadata, per-file `sha256`, byte `size`, `compression`, extracted asset `meta`, `prototype_counts`, and aggregate `pack_sha256`.
4. Cooking identical source trees always produces byte-identical `.pk4` archives.

## CLI Usage

```sh
python3 tools/cook/openbof_cook.py cook path/to/my_mod -o build/my_mod.pk4
python3 tools/cook/openbof_cook.py verify build/my_mod.pk4
python3 tools/cook/openbof_cook.py inspect build/my_mod.pk4 --json
python3 tools/cook/openbof_cook.py extract build/my_mod.pk4 -o /tmp/unpacked --verify
```
