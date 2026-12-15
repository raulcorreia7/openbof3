# Follow a game symbol into OpenBOF

The [source map generator](../../games/bof3/tools/source_map.py) reads local Git objects from Enhanced Decomp commit `42d3b76d3632ea27d785e7aa923e6f9730a2aed6`. It uses the same revision as the [mine compatibility test](../../games/bof3/compat/CMakeLists.txt). It never checks out, builds or runs the reference. The local SQLite database contains names, addresses, relationships, numeric values and source locations. Source bodies stay in memory.

## Generate and check the map

From the OpenBOF repository root, use Python 3.11 or newer, Git with `--no-lazy-fetch`, and ast-grep on PATH. The tested parser was ast-grep 0.51.1. The repository must already contain the pinned objects.

```sh
python3 -B games/bof3/tools/source_map.py /path/to/bof3-decomp
python3 -B games/bof3/tools/test_source_map.py
sqlite3 -readonly -header -column build/linux-sdl-gpu/reference/source-map.sqlite
```

The generator replaces the ignored database after a successful scan. The [tests](../../games/bof3/tools/test_source_map.py) run an independent C fixture. With the database present, they also check the Dauna Mine ID, callback slots, address and flag calls.

## Trace the mine trigger

In the SQLite shell, check the revision, look up the Whelp map ID and locate the handler by virtual address. Filter by image because different overlays can use the same address.

```sql
SELECT * FROM metadata;
SELECT * FROM ids WHERE name = 'AREA_ID_DAUNA_MINE_WHELP';
SELECT name, path, line, matched FROM definitions
WHERE image = 'emi/scenario/scena00/00' AND address = 0x801FC818;
```

For area 24, handler slot 2 selects `Scene_TestStepTrigger`. Inspect its calls and follow the scene dispatcher to the callback for each step.

```sql
SELECT caller, kind, slot, target, target_image, line FROM links
WHERE image = 'emi/scenario/scena00/00'
  AND caller IN ('g_Scenario00Handlers', 'Scene_TestStepTrigger',
                 'Scene_ModeRun', 'g_SceneStateHandlers')
ORDER BY caller, slot, line;

SELECT c.slot, c.value FROM constants c JOIN definitions d ON d.id = c.owner
WHERE d.image = 'emi/scenario/scena00/00'
  AND d.name = 'g_SceneWhelpRoomSteps' ORDER BY c.slot;

SELECT name, implementation, test, scope FROM ports;
```

The last query lists reviewed examples with paths relative to `games/bof3/`. Read the test for the exact behavior covered. A reference entry alone says nothing about whether OpenBOF implements it.

## Trace a gene discovery

The [client test](../../games/bof3/tests/gene.py) walks to actor 633 at (16, 17) in AREA123. The spawn script contains `F1 10 0E`. Test 16 queries the found-genes mask, so the crystal appears when bit 14 is clear. The actor label `C000` selects a local condition list. Test 11 compares the leader's character ID. Nina sees message `20F8`. Young and adult Ryu see `20F9`, followed by `D0 08 80 26`.

The [area importer](../../games/bof3/legacy/src/field_actors.cpp) verifies the guard against the scene object's selection. In the enhanced C source the `SCENE_HANDLERS` macro supplies 66 addresses. The scanner preserves those in `constants` by slot. Restrict the address lookup to the loaded area image.

```sql
SELECT caller, slot, target FROM links
WHERE (caller = 'g_AreaScriptTests' AND slot IN (11, 16))
   OR (caller = 'g_SceneEvents' AND slot = 44);

SELECT c.slot, printf('%08X', c.value) AS address, handler.image, handler.path
FROM constants AS c
JOIN definitions AS owner ON c.owner = owner.id
JOIN definitions AS handler ON handler.address = c.value
WHERE owner.name = 'g_SceneObjects' AND c.slot = 0x26
  AND handler.image = 'emi/world03/area123/13';
```

Slots `25`, `26` and `2A` in hexadecimal all point to `801F2C04`. The selection comes from the overlay loaded at that address. The table covers the thirteen field crystals.

| Callback | Area | Gene ID |
| -------- | ---- | ------- |
| 0x1e     | 100  | 2       |
| 0x1f     | 067  | 1       |
| 0x20     | 146  | 4       |
| 0x21     | 117  | 5       |
| 0x22     | 077  | 7       |
| 0x23     | 103  | 8       |
| 0x24     | 105  | 9       |
| 0x25     | 093  | 11      |
| 0x26     | 123  | 14      |
| 0x27     | 114  | 13      |
| 0x28     | 145  | 15      |
| 0x29     | 075  | 12      |
| 0x2a     | 054  | 10      |

The [game module](../../games/bof3/src/adventure.cpp) grants Trance after the first message closes. Event 44 displays `20FA` with the name from `4172 + 14` and starts [XA cue 9](media.md). Control resumes once the dialogue has closed and 228 ticks have elapsed. The [party catalog](../../games/bof3/src/party_catalog.cpp) rebuilds the guard from unlocked genes when entering an area or loading the diary. The [client test](../../games/bof3/tests/gene.py) checks this in a fresh process. A second route walks to Mutant in AREA075, Reverse in AREA093 and Trance in AREA123, then verifies all three discoveries after reloading the diary. Both routes use the World Map shortcut to enter each area. The other ten callback mappings have disc evidence. Their routes need separate verification.

## Interpret the results

- `images` and `symbols` come from image manifests and symbol TOML. The SHA-1 values describe the manifest targets. This command does no binary verification.
- `definitions` records function bodies and initialized globals. Lines start at one. Addresses come from the image symbol table, a preceding address comment or an address-bearing name. `matched` means the source uses the `MATCH` marker. Shared C includes can appear in several images. Count distinct `(path, line)` pairs to count source sites.
- `links` joins the underlying `edges` to definitions. Its kinds are direct `call`, array `lookup`, indexed or macro `dispatch`, and initializer `slot`. Slot numbers start at zero and preserve gaps. Resolution uses the current file and image, matching symbol addresses, resident modules and declared image owners. A null target image means ownership remains uncertain. Only names found among indexed definitions are considered.
- `constants` records simple integer initializer entries. `ids` records enum members, with null values for unsupported expressions and their implicit successors. The scanner handles local aliases, shifts and simple integer arithmetic.
- The parser sees unexpanded C. Conditional branches can coexist. It recovers top-level `MATCH` declarations when preprocessor branches split a function body. Nested initializer fields, designated array positions, computed pointers, local shadowing and macro-generated calls require manual review. These static relationships do not measure runtime execution or game completion.
