# 1:1 Retail Fidelity, Declarative Moddability & Vertical-Slice Parity

This document defines the empirically backed decomp-to-engine architecture rules that govern how OpenBOF adapts Breath of Fire III onto C++23, EnTT `v4.0.0`, Luau `0.750`, and `SDL3`/`SDL_GPU`.

## 1. 1:1 Original Presentation + 100% Replaceable Everything

Out of the box, OpenBOF renders and plays identically to the 1997 PS1 release of Breath of Fire III using real retail disc assets decoded through `game_legacy.{dll,so,dylib}`. At the same time, no UI widget, gameplay formula, table, or asset is hardcoded in a way that prevents a mod from replacing it:

- **Declarative UI layers:** Retail HUD, window chrome (`WindowStyle`), message boxes, battle command wheel/panels, camp/shop/save/status menus, and notifications live on explicit, overridable UI layers (`HUD`, `Windows`, `Dialogue`, `Battle`, `Notification`) rather than opaque host draws.
- **VFS asset overrides:** Cooked packs (`.pk4`) and loose mod directories override retail textures, fonts, sprites, audio, and locales cleanly by VFS path without mutating disc assets.
- **Data-driven tables & rules:** All gameplay prototypes (`DragonGene`, `Master`, `SkillInk`, `EncounterFormation`, items, skills, areas, bosses, shops, quests) flow through `PrototypeDb` -> frozen `PrototypeRegistry`, Stage 1 (`data.luau` -> `data-updates.luau` -> `data-final-fixes.luau`), and Stage 2 (`control.luau` typed `events`, `rules`, `hooks`, `triggers`, `ui`).
- **Strict Luau API:** Every mod script uses `--!strict` with named `type`/`export type` aliases verified by `luau-lsp analyze`, `luau-analyze --mode=strict`, `selene`, and `stylua`.

## 2. Vertical-Slice First Parity Gate

Before scaling horizontally across later chapters and all 200 areas, one complete Act 1 vertical slice serves as the end-to-end gold standard for visual, mechanical, audio, and moddability parity:

```text
Boot -> Logo/FMV -> Title -> New Game -> Name Entry
  -> Dauna Mine (SCENA00: 3/4 isometric field, elevation/ladders/chests/NPCs/dialogs,
                 Camp/Item/Equip/Status/Skills/Formation/Config/Save menus,
                 Turn-Based Battle w/ EX-Turn, command wheel, magic, Examine, items,
                 Victory/EXP/Drops, Dragon/Whelp scene, train escape)
  -> World Map -> Cedar Woods Cabin (SCENA01)
```

Every subsystem proven on this slice must pass four checks before horizontal expansion across `SCENA02`–`SCENA19`:

1. **Visual frame verification:** Real-disc GPU captures inspected directly against retail presentation (zero synthetic placeholders, crisp window chrome, ABR blend modes, proper palettes/sprites).
2. **Oracle parity:** Zero-drift unit parity against `/home/rcorreia/projects/bof3/decomp/` formulas and tables (`bof3::compat` test-only oracles).
3. **Audio & persistence:** Real-time BGM/SE/XA playback with zero xruns, deterministic `RngHub` replay, and bit-exact `SaveDiary` reload.
4. **Live mod replacement proof:** A `--!strict` Luau mod cleanly replaces or augments UI/HUD/rule behavior on the same live vertical slice without engine hacks.

## 3. Ubiquitous BOF3 Domain Vocabulary in Modern Subsystems

Preserve exact semantic BOF3 domain names adapted directly into EnTT components, `registry.ctx()` resources, `PrototypeRegistry` schemas, `PhaseScheduler` stages, and `RulePipeline` hooks:

| Retail Domain Concept | Modern OpenBOF Subsystem Representation                                                                                |
| --------------------- | ---------------------------------------------------------------------------------------------------------------------- |
| `AreaMap`             | `FieldMap` / `AreaDef` + `MapQuad` / `CellPatch` / `TileAnimation` in `bof3` (decoded in `game_legacy.{dll,so,dylib}`) |
| `FieldActor`          | EnTT entity with `Transform`, `PrevTransform`, `ActorLocomotion`, `Interactable`                                       |
| `ScenarioState`       | `FieldStory`, `FlagStore`, `ScenarioProgress`, `ScenarioScheduler` (`registry.ctx()`)                                  |
| `BattleParty`         | `PartyRoster`, `FormationKind`, `BattleUnit`, `Combat`                                                                 |
| `EnemyBattler`        | `Enemy`, `Tactics`, `BossOverlayRecord`, `SpellEffectRecord`                                                           |
| `DragonGene`          | `DragonGeneBank`, `DragonFormResult`, `kPipeGeneFusion` (`RulePipeline`)                                               |
| `Master`              | `MasterCatalog`, `kRelApprenticeOf` (`RelationStore`)                                                                  |
| `SkillInk`            | `SkillInkBank`, `AbilityBook`                                                                                          |
| `EncounterFormation`  | `EncounterZone`, `formation_weights`, `RngHub::encounter()`                                                            |
| `WindowStyle`         | 5 retail swatches decoded in `game_legacy`, declarative window chrome renderer (`ui_assets.cpp`)                       |
| `MessageTable`        | UTF-8 `LocaleCatalog` (13 languages), `DialogueSession`, `TextShaper` (HarfBuzz + FreeType fallback chain)             |
| `FairyJob`            | `FairyVillageState`, rooms, jobs, battle-driven day progression                                                        |
| `FishingRod`          | Fishing tackle/lure prototypes (`retail_tables.cpp`), `bate` session & fish AI                                         |

Zero mutable process globals, zero PSX `D_80*`/`func_*` symbol leaks, zero redundant `BOF3_` prefixes inside `namespace bof3`, and zero hardcoded retail caps in C++ (classic PS1 caps live strictly in opt-in `games/bof3/packs/vanilla_caps/`).
