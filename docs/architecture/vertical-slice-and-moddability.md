# 1:1 Retail Fidelity, Declarative Moddability & Vertical-Slice Parity

This document defines the empirically backed decomp-to-engine architecture rules that govern how OpenBOF adapts Breath of Fire III onto C++23, EnTT `v4.0.0`, Luau `0.750`, and `SDL3`/`SDL_GPU`.

## 1. 1:1 Original Presentation + 100% Replaceable Everything

The release target is the original presentation and behavior with each layer replaceable. The current campaign runs through a temporary session provider. The comparison module stops at the mine camera. The [migration plan](../plans/full-transparent-port.md#shortest-path-to-the-first-playable-entt-slice) records measured progress and the order of ownership transfers. The following contracts remain acceptance criteria.

- **Declarative UI layers:** Retail HUD, window chrome (`WindowStyle`), message boxes, battle command wheel/panels, camp/shop/save/status menus, and notifications live on explicit, overridable UI layers (`HUD`, `Windows`, `Dialogue`, `Battle`, `Notification`) rather than opaque host draws.
- **VFS asset overrides:** Cooked packs (`.pk4`) and loose mod directories override retail textures, fonts, sprites, audio, and locales cleanly by VFS path without mutating disc assets.
- **Data-driven tables & rules:** All gameplay prototypes (`DragonGene`, `Master`, `SkillInk`, `EncounterFormation`, items, skills, areas, bosses, shops, quests) flow through `PrototypeDb` -> frozen `PrototypeRegistry`, Stage 1 (`data.luau` -> `data-updates.luau` -> `data-final-fixes.luau`), and Stage 2 (`control.luau` typed `events`, `rules`, `hooks`, `triggers`, `ui`).
- **Strict Luau API:** Every mod script uses `--!strict` with named `type`/`export type` aliases verified by `luau-lsp analyze`, `luau-analyze --mode=strict`, `selene`, and `stylua`.

## 2. Vertical-Slice First Parity Gate

Before scaling horizontally across later chapters and all 200 areas, one complete Act 1 vertical slice serves as the end-to-end gold standard for visual, mechanical, audio, and moddability parity:

```text
Boot -> Logo -> Title -> New Game -> Name Entry
  -> Dauna Mine (SCENA00) -> battle -> field return -> train
  -> Cedar Woods (SCENA01) -> Yraall world map
  -> McNeil -> Camp Diary -> defeat -> cold Continue
```

The continuous recording verifies a return to the title in the same process. Also test a cold Continue in a fresh process. Add branches for ladders, chests, NPCs, dialogue, party menus, Examine, magic, items, EX-Turn, victory, experience and drops where those actions are available. Loading an area alone proves none of those interactions.

Every subsystem proven on this slice must pass four checks before horizontal expansion across `SCENA02`-`SCENA19`:

1. **Visual frame verification:** Real-disc GPU captures inspected directly against retail presentation (zero synthetic placeholders, crisp window chrome, ABR blend modes, proper palettes/sprites).
2. **Oracle parity:** Zero-drift unit parity against the pinned `bof3-decomp` `origin/enhanced` formulas and tables (`bof3::compat` test-only oracles).
3. **Audio & persistence:** Real-time BGM/SE/XA playback with zero xruns, deterministic `RngHub` replay, and bit-exact `SaveDiary` reload.
4. **Live mod replacement proof:** A `--!strict` Luau mod cleanly replaces or augments UI/HUD/rule behavior on the same live vertical slice without engine hacks.

## 3. Ubiquitous BOF3 Domain Vocabulary in Modern Subsystems

Preserve exact semantic BOF3 domain names adapted directly into EnTT components, `registry.ctx()` resources, `PrototypeRegistry` schemas, `PhaseScheduler` stages, and `RulePipeline` hooks. The table below distinguishes types already implemented under `games/bof3/` from target domain subsystems still pending Stage 2 ownership transfer ([`full-transparent-port.md`](../plans/full-transparent-port.md)):

| Retail Domain Concept | Current Implementation (`games/bof3/`)                                                                                                                                                                                                                                                                     | Pending Stage 2 Expansion                                                   |
| --------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------- |
| `AreaMap`             | `FieldMap`, `MapQuad`, `CellPatch`, `TileAnimGate`, `CellFlags` (`map_geometry.hpp`, `content.hpp`, decoded in `game_legacy`)                                                                                                                                                                              | Native area streaming & cooked `.pk4` map replacement without `game_legacy` |
| `FieldActor`          | EnTT entities in `FieldParty` with POD `FieldActor` (`bof3.field_actor`) & `FieldMotion` (`bof3.field_motion`); `FieldControls`, `FieldContact`, `FieldForage`, `WalkStep`, `WalkSteering`, `WalkDispatch`, `WalkArrival`, `CellWalk`, `ScriptWalk`, `PartyWalk`, `PartyJump`, `PartyLadder`, `PartyModes` | Full non-party NPC entities, actor script VM, and retired provider storage  |
| `ScenarioState`       | `FieldStory`, `FlagStore`, `ChapterFlow`, `CampaignEntry`, `WhelpScene`, `CedarScene`, `CageEscape`, `MineTriggers`, `WoodsTriggers`                                                                                                                                                                       | Remaining `SCENA02`-`SCENA19` and effect overlays in native world state     |
| `BattleParty`         | `BattleParty`, `PartyRoster`, `PartyGather`, `ScriptedBattle`, `CombatFormulas`, `Vitals`, `AbilityRules`, `BattleAnimation`                                                                                                                                                                               | Per-battler entities, turn scheduler, and retired provider combat loop      |
| `EnemyBattler`        | `Enemy` records in `content.hpp` / `legacy/src/enemy_sprites.cpp`; scripted pairs in `ScriptedBattle`                                                                                                                                                                                                      | Native enemy AI, boss/spell overlay logic, and battler components           |
| `DragonGene`          | Native retail import & `LuauRuntime` prototype category                                                                                                                                                                                                                                                    | Native gene inventory, fusion rules, and dragon form systems                |
| `Master`              | Native retail import & `LuauRuntime` prototype category                                                                                                                                                                                                                                                    | Native apprenticeship links (`RelationStore`), stat deltas, and skill learn |
| `SkillInk`            | `AbilityRules` (panel, learning, elements, AP cost)                                                                                                                                                                                                                                                        | Native Camp skill-note transfer and equipment/command integration           |
| `EncounterFormation`  | `EncounterPacing` (`EncounterPacing::Progress`), `EncounterLayout`, `FieldPath`                                                                                                                                                                                                                            | Native formation tables and world-owned encounter RNG stream                |
| `WindowStyle`         | `UiArt`, `PsxCanvas`, `MenuLabels`, `ConfigMenu`, `TitleSequence`, `TitleChoice`, `NameEditor`, `ContinueMenu`, `DiaryMenu`                                                                                                                                                                                | Declarative replaceable UI layers (`HUD`/`Windows`/`Dialogue`/`Battle`)     |
| `MessageTable`        | Decoded system messages (`legacy/src/system_messages.cpp`), `engine::client::TextShaper` (HarfBuzz + FreeType)                                                                                                                                                                                             | Native dialogue runner, pagination, and UTF-8 multi-language localization   |
| `FairyJob`            | Provider table hooks verified in compat/transition                                                                                                                                                                                                                                                         | Native Fairy Village world resource, rooms, jobs, and day progression       |
| `FishingRod`          | Fishing table/catalog decoding in `legacy/src/minigames_catalog.cpp`, `legacy/src/retail_tables.cpp`                                                                                                                                                                                                       | Native fishing session, lure prototypes, and fish AI                        |

Zero mutable process globals, zero PSX `D_80*`/`func_*` symbol leaks, zero redundant `BOF3_` prefixes inside `namespace bof3`, and zero hardcoded retail caps in C++ (classic PS1 caps live strictly in opt-in `games/bof3/packs/vanilla_caps/`).
