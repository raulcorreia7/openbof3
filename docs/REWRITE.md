# OpenBOF3 Master Full-Rewrite Checklist (`REWRITE.md`)

**Total Parity Progress: 34 / 974 leaves done (2 / 50 families complete)**

Mechanically generated from `/home/rcorreia/projects/bof3/decomp/src/` by `plans/openbof3/validation/generate_rewrite_checklist.py`.
Full leaf-by-leaf table: [`REWRITE_LEAVES.md`](REWRITE_LEAVES.md) (canonical machine state: [`rewrite_leaves.json`](rewrite_leaves.json)).

> **Rules**:
> 1. **50 families**, each expanded mechanically into **individual leaf rows** (one leaf per Decomp engine module, battle module, menu module, area overlay, `bmagic` effect, boss overlay, `plchar` form, scenario script, Fairy Village scene, and retail game table).
> 2. A leaf moves to **`Done`** **ONLY** when its automated parity test passes against reference behaviour (Classic headless oracle where practical, read-only `BOF3_DISC`, synthetic saves, dummy audio/display).
> 3. Data-driven families marked **`Bulk Enumerating`** (201 areas, 124 `bmagic` effects, 35 bosses, 19 `plchar` forms, retail item/ability/enemy/shop/master/gene tables) may close in bulk through one enumerating parity test that runs every single entry and reports `pass / total`.
> 4. Progress is reported after every card as **`leaves done / total`** overall and per touched family.

## 1. Boot, Title, Input, Core State & Flags

| Family | System / Mechanic | Leaves Done / Total | Closure Mode | OpenBOF3 Design | Data Source | Parity Test |
| --- | --- | :---: | --- | --- | --- | --- |
| [`RW-01`](REWRITE_LEAVES.md#rw-01) | Boot sequence & frontend state machine | **0 / 14** | Individual | `GameStateMachine` on `PhaseScheduler` | Pack boot manifest (`games/bof3/pack.toml`) | `bof3_boot_title_parity_test` |
| [`RW-02`](REWRITE_LEAVES.md#rw-02) | Title screen, New Game & Name Entry | **0 / 10** | Individual | Flexbox Title/NameEntry UI (`sdk/ui.hpp`) + UTF-8 `ActorName` | Title sprites/CLUTs cooked via `legacy.dll` | `bof3_boot_title_parity_test` |
| [`RW-03`](REWRITE_LEAVES.md#rw-03) | Input mapping, button repeat & action bindings | **0 / 2** | Individual | Rebindable `InputActionMap` in `engine/client` + `sdk/input.hpp` | Config pack (`input.toml`) | `bof3_input_repeat_parity_test` |
| [`RW-04`](REWRITE_LEAVES.md#rw-04) | Global flags, scenario progress & script variables | **0 / 5** | Individual | Uncapped `FlagStore` (`StrId -> bool/i64`) + `ScenarioProgress` | Scenario flag schema + cooked initial state | `bof3_flags_progress_parity_test` |
| [`RW-05`](REWRITE_LEAVES.md#rw-05) | Game clock, play timer & fade/lock transitions | **0 / 2** | Individual | `FixedStepClock` + `PlayTime` + `FadeOverlayPass` | Runtime state | `bof3_clock_fade_parity_test` |
| [`RW-06`](REWRITE_LEAVES.md#rw-06) | Scene dispatch (inn, gene-found, chapter advance, return points) | **0 / 11** | Individual | `SceneEventQueue` + Luau `control.luau` handlers | Cooked scenario triggers | `bof3_scene_dispatch_parity_test` |
## 2. Media, Streaming & Optional Retail Format Adapters

| Family | System / Mechanic | Leaves Done / Total | Closure Mode | OpenBOF3 Design | Data Source | Parity Test |
| --- | --- | :---: | --- | --- | --- | --- |
| [`RW-07`](REWRITE_LEAVES.md#rw-07) | Disc/EMI archive streaming & LZ77 decompression | **19 / 19 (Done)** | Individual | Optional `games/bof3/legacy/` async `FormatAdapter`s on `AsyncVfs` | User's read-only `BOF3_DISC` (`.cue`/`.bin`) | `games_bof3_legacy_test` |
| [`RW-08`](REWRITE_LEAVES.md#rw-08) | Area maps, cell meshes, textures & palettes adapter | **15 / 15 (Done)** | Bulk Enumerating | `sdk/content` adapters -> cooked neutral engine mesh/texture assets | Cooked on-demand from `BOF3_DISC` into disk cache | `games_bof3_legacy_test` |
| [`RW-09`](REWRITE_LEAVES.md#rw-09) | Retail tables (items, abilities, enemies, shops, encounters) adapter | **0 / 20** | Bulk Enumerating | `RetailTableAdapter` -> `PrototypeDb` (Stage 1 Luau-patchable, uncapped IDs) | Cooked from `BOF3_DISC` (`SLUS`/`EMI`) | `bof3_tables_parity_test` |
| [`RW-10`](REWRITE_LEAVES.md#rw-10) | Retail script bytecode -> ScenarioIR / Luau lowerer | **0 / 1** | Bulk Enumerating | `RetailScriptLowerer` in `games/bof3/legacy/` emitting ScenarioIR/Luau | Cooked from `BOF3_DISC` area EMIs | `bof3_script_lowerer_parity_test` |
## 3. Field, Areas, 3D/Cell Collision, Camera & Field Actions

| Family | System / Mechanic | Leaves Done / Total | Closure Mode | OpenBOF3 Design | Data Source | Parity Test |
| --- | --- | :---: | --- | --- | --- | --- |
| [`RW-11`](REWRITE_LEAVES.md#rw-11) | Area loading, cell ring streaming & 201 area transitions | **0 / 231** | Bulk Enumerating | Async `AreaAsset` + `AreaPortal` EnTT components (zero 256-area limit) | Cooked area packs from `BOF3_DISC` | `bof3_areas_enumerating_parity_test` |
| [`RW-12`](REWRITE_LEAVES.md#rw-12) | Field movement, walkability, heightfield, ladders & climbing | **0 / 14** | Individual | Deterministic 3D `PhysicsWorld` (capsule + heightfield/walkmesh + ladders) | Cooked area walkmesh/cells from `BOF3_DISC` | `bof3_field_collision_parity_test` |
| [`RW-13`](REWRITE_LEAVES.md#rw-13) | Party leader & follower chain traversal + leader switching | **0 / 13** | Individual | Uncapped `PartyFollowerChain` EnTT system (`vanilla_caps.luau` clamps 3) | Runtime party roster | `bof3_party_field_parity_test` |
| [`RW-14`](REWRITE_LEAVES.md#rw-14) | Field personal actions (slash, bash, push, picklock, cannon, roll, dash) | **0 / 11** | Individual | Data-driven `FieldActionPipeline` (`RulePipeline`) + Luau action scripts | Character action definitions (`data.luau`) | `bof3_field_actions_parity_test` |
| [`RW-15`](REWRITE_LEAVES.md#rw-15) | Field & battle camera (pan, zoom, orbit, encounter, cut snap) | **0 / 10** | Individual | `CameraRig` + `PrevTransform`/`Teleported` 120+ fps interpolation | Area camera bounds cooked from `BOF3_DISC` | `bof3_camera_parity_test` |
| [`RW-16`](REWRITE_LEAVES.md#rw-16) | Random encounter zones, step danger & formation builder | **0 / 3** | Bulk Enumerating | `EncounterZone` + `EncounterRollPipeline` (`RulePipeline`) on `RngHub` | Cooked encounter tables from `BOF3_DISC` | `bof3_encounter_parity_test` |
## 4. Actors, Entity Types, Motion & Scenario Scripts

| Family | System / Mechanic | Leaves Done / Total | Closure Mode | OpenBOF3 Design | Data Source | Parity Test |
| --- | --- | :---: | --- | --- | --- | --- |
| [`RW-17`](REWRITE_LEAVES.md#rw-17) | Actor entity spawning (field, party, scene, search spots, def rows) | **0 / 7** | Individual | `PrefabRegistry` + EnTT `ActorArchetype` (zero actor-slot cap) | Cooked area actor spawn tables | `bof3_actor_spawn_parity_test` |
| [`RW-18`](REWRITE_LEAVES.md#rw-18) | Actor locomotion (velocity, walk step, wander, pace, route, turn) | **0 / 16** | Individual | `ActorLocomotion` + `RouteFollower` EnTT systems in `SimPhase::Update` | Cooked actor motion scripts | `bof3_actor_motion_parity_test` |
| [`RW-19`](REWRITE_LEAVES.md#rw-19) | Actor interactions, facing probes, toss/shatter/popups & proximity SE | **0 / 27** | Individual | `Interactable` + `InteractionPipeline` + spatial audio trigger | Cooked area interaction tables | `bof3_actor_interaction_parity_test` |
| [`RW-20`](REWRITE_LEAVES.md#rw-20) | Actor script VM opcodes (control, flow, motion, face, spawn, stage, wait, sound, tint) | **0 / 25** | Individual | `ScenarioVm` executing lowered ScenarioIR/Luau coroutines on `LuauHost` | Lowered scripts from `BOF3_DISC` | `bof3_actor_script_parity_test` |
| [`RW-21`](REWRITE_LEAVES.md#rw-21) | 20-chapter Scenario overlays & scenario effect scripts | **0 / 21** | Bulk Enumerating | Data-driven Luau chapter/area packs via `PrototypeDb` + `EventQueue` | Cooked scenario packs from `BOF3_DISC` | `bof3_scenario_enumerating_parity_test` |
## 5. Dialogue, Choices, Text Engine & Localisation

| Family | System / Mechanic | Leaves Done / Total | Closure Mode | OpenBOF3 Design | Data Source | Parity Test |
| --- | --- | :---: | --- | --- | --- | --- |
| [`RW-22`](REWRITE_LEAVES.md#rw-22) | Dialogue box state machine, paging, typewriter, wait markers & variables | **0 / 21** | Individual | `DialogueSession` + scriptable Flexbox dialogue widget (zero text-length cap) | Cooked UTF-8 message tables from `BOF3_DISC` | `bof3_dialogue_parity_test` |
| [`RW-23`](REWRITE_LEAVES.md#rw-23) | Dialogue choices, scroll choices & answer dispatch | **0 / 21** | Individual | `DialogueChoiceWidget` + `ChoiceResult` event into `ScenarioVm`/Luau | Cooked choice trees from `BOF3_DISC` | `bof3_dialogue_choice_parity_test` |
| [`RW-24`](REWRITE_LEAVES.md#rw-24) | 13-language text shaping, MSDF fonts & localisation overrides | **0 / 11** | Bulk Enumerating | HarfBuzz + FreeType + MSDF atlas + UTF-8 locale overlay packs | Cooked retail text + community/mod locale packs | `bof3_localisation_13lang_parity_test` |
## 6. Party, Stats, Levelling, Equipment, Abilities, Masters, Skill Notes & Dragon Genes

| Family | System / Mechanic | Leaves Done / Total | Closure Mode | OpenBOF3 Design | Data Source | Parity Test |
| --- | --- | :---: | --- | --- | --- | --- |
| [`RW-25`](REWRITE_LEAVES.md#rw-25) | Party roster, join/swap, active formation & zenny | **0 / 12** | Individual | Uncapped `Party` (`std::vector<Entity>`, `i64 zenny`) + `FormationBonusPipeline` | Cooked formation & character tables | `bof3_party_stats_parity_test` |
| [`RW-26`](REWRITE_LEAVES.md#rw-26) | Character stats, HP/AP, XP curve & level-up growth | **0 / 9** | Individual | `ActorStats` (`i64` stats, uncapped `u32` level) + `StatClampPipeline` | Cooked growth & XP tables from `BOF3_DISC` | `bof3_levelup_parity_test` |
| [`RW-27`](REWRITE_LEAVES.md#rw-27) | Inventory, items, equipment slots & stat previews | **0 / 17** | Bulk Enumerating | Uncapped `Inventory` (`u64 -> i64`) + dynamic `EquipmentSlots` (`>6` slots) | Cooked item/equipment prototypes | `bof3_inventory_equip_parity_test` |
| [`RW-28`](REWRITE_LEAVES.md#rw-28) | Abilities, AP costs, elements & field/battle usability | **0 / 7** | Bulk Enumerating | Uncapped `AbilityBook` (`std::vector<u64>`) + `AbilityCostPipeline` | Cooked ability prototypes | `bof3_abilities_parity_test` |
| [`RW-29`](REWRITE_LEAVES.md#rw-29) | Masters apprenticeship, stat growth modifiers & skill rewards | **0 / 4** | Bulk Enumerating | `MasterApprenticeship` + `MasterPrototype` + `LevelUpGrowthPipeline` | Cooked master tables from `BOF3_DISC` | `bof3_masters_parity_test` |
| [`RW-30`](REWRITE_LEAVES.md#rw-30) | Skill Notes (Skill Ink & Inoculation / transfer) | **0 / 3** | Individual | `SkillNoteBank` + `SkillTransferPipeline` (uncapped skill notes) | Cooked ability/master metadata | `bof3_skill_notes_parity_test` |
| [`RW-31`](REWRITE_LEAVES.md#rw-31) | Dragon Genes collection, fusion matrix & Dragon Forms | **0 / 2** | Bulk Enumerating | `DragonGeneDb` + `GeneFusionPipeline` (moddable beyond retail 18 genes) | Cooked gene & form tables from `BOF3_DISC` | `bof3_dragon_genes_parity_test` |
## 7. Menus, Shops, Inns, Camp & Semantic Save/Load

| Family | System / Mechanic | Leaves Done / Total | Closure Mode | OpenBOF3 Design | Data Source | Parity Test |
| --- | --- | :---: | --- | --- | --- | --- |
| [`RW-32`](REWRITE_LEAVES.md#rw-32) | Main menu (Items, Skills, Equip, Status, Formation, Config) | **0 / 40** | Individual | Scriptable Flexbox menu screens (`sdk/ui.hpp`, 4:3..32:9) + Luau controllers | UI templates + cooked icon atlases | `bof3_main_menu_parity_test` |
| [`RW-33`](REWRITE_LEAVES.md#rw-33) | Shops (Buy, Sell, Sell-Only) & Inns (Rest, Save, Party Swap) | **0 / 17** | Bulk Enumerating | `ShopStockPipeline` + `ShopPricePipeline` + `InnRestService` | Cooked shop inventories from `BOF3_DISC` | `bof3_playable_slice_test` |
| [`RW-34`](REWRITE_LEAVES.md#rw-34) | Camp screen (rest, party swap, talk, save, exit) | **0 / 3** | Individual | Camp area state + party dialogue triggers + save/rest hooks | Cooked camp area & dialogue packs | `bof3_camp_parity_test` |
| [`RW-35`](REWRITE_LEAVES.md#rw-35) | Semantic Save / Load & mod-namespaced save persistence | **0 / 10** | Individual | `entt::snapshot` semantic binary/JSON save + `saves.mods[mod_id]` | Synthetic saves (CI) + user saves | `bof3_playable_slice_test` |
## 8. Battle Engine, Formulas, Status, AI, Spells, Bosses & Forms

| Family | System / Mechanic | Leaves Done / Total | Closure Mode | OpenBOF3 Design | Data Source | Parity Test |
| --- | --- | :---: | --- | --- | --- | --- |
| [`RW-36`](REWRITE_LEAVES.md#rw-36) | Battle flow, init, enemy setup, party scaling & round lifecycle | **0 / 17** | Individual | `BattleSession` EnTT sub-world + `BattlePhaseScheduler` (uncapped party/enemies) | Cooked formations & enemy records | `bof3_playable_slice_test` |
| [`RW-37`](REWRITE_LEAVES.md#rw-37) | Turn order (AGL, EX-Turn), turn queue & action dispatch | **0 / 5** | Individual | `TurnOrderPipeline` (`RulePipeline`) + deterministic `RngHub` stream | Runtime battler stats | `bof3_battle_turn_order_parity_test` |
| [`RW-38`](REWRITE_LEAVES.md#rw-38) | Battle commands (Attack, Ability, Defend, Item, Equip, Examine/Learn, Escape) | **0 / 10** | Individual | Data-driven `BattleCommandRegistry` + Examine skill-learning hook | Cooked ability/learn tables | `bof3_battle_commands_parity_test` |
| [`RW-39`](REWRITE_LEAVES.md#rw-39) | Damage, accuracy, crit, counter, elemental & range formulas | **0 / 3** | Individual | `DamageFormulaPipeline` + `HitCheckPipeline` (`RulePipeline`, live-overridable) | Cooked weapon/spell/resistance tables | `bof3_battle_damage_parity_test` |
| [`RW-40`](REWRITE_LEAVES.md#rw-40) | Status ailments, buffs/debuffs, counters & turn-end ticks | **0 / 8** | Bulk Enumerating | `StatusEffectSet` EnTT component + `StatusTickPipeline` | Cooked status tables | `bof3_battle_status_parity_test` |
| [`RW-41`](REWRITE_LEAVES.md#rw-41) | Enemy AI, scripted battle events & 35 Boss overlays | **0 / 38** | Bulk Enumerating | `EnemyAiBehavior` + Luau boss phase scripts (`PrototypeDb`) | Cooked AI tables & lowered boss scripts | `bof3_boss_ai_enumerating_parity_test` |
| [`RW-42`](REWRITE_LEAVES.md#rw-42) | 124 Battle Magic/Spell effects (`bmagic`) & 19 Playable Form overlays (`plchar`) | **0 / 144** | Bulk Enumerating | Data-driven `SpellEffectGraph` + `CombatAnimClip` assets | Cooked VFX/sprite/anim tables from `BOF3_DISC` | `bof3_spells_forms_enumerating_parity_test` |
| [`RW-43`](REWRITE_LEAVES.md#rw-43) | Battle victory, XP/zenny/item drops, level-up screen & Game Over | **0 / 10** | Individual | `BattleRewardPipeline` + `DropTablePipeline` + Victory/GameOver transitions | Cooked drop & XP tables | `bof3_battle_rewards_parity_test` |
## 9. World Map & All Minigames

| Family | System / Mechanic | Leaves Done / Total | Closure Mode | OpenBOF3 Design | Data Source | Parity Test |
| --- | --- | :---: | --- | --- | --- | --- |
| [`RW-44`](REWRITE_LEAVES.md#rw-44) | World Map traversal, Location Guide, secret spots & Camp/Fairy entry | **0 / 4** | Individual | `WorldMapGraph` (data-driven nodes/paths/unlocks; DLC-extensible) | Cooked world map graph & sprites from `BOF3_DISC` | `bof3_worldmap_parity_test` |
| [`RW-45`](REWRITE_LEAVES.md#rw-45) | Fishing minigame (rods, lures/bait, spots, casting, reeling, scoring) | **0 / 14** | Bulk Enumerating | `FishingSession` + deterministic fish-AI sim + `BaitEquipUi` | Cooked fish/rod/lure/spot tables from `BOF3_DISC` | `bof3_fishing_parity_test` |
| [`RW-46`](REWRITE_LEAVES.md#rw-46) | Fairy Village (`commu00..05`: jobs, construction, shops, expeditions, copy shop) | **0 / 7** | Bulk Enumerating | `FairyVillageState` + data-driven job/building/threshold tables (uncapped) | Cooked fairy tables & commu assets | `bof3_fairy_village_parity_test` |
| [`RW-47`](REWRITE_LEAVES.md#rw-47) | Desert of Death, Shisu/Sushi minigame & scenario field minigames | **0 / 17** | Individual | Modular Luau minigame packs (`desert_nav`, `shisu`, `beyd_training`, `ingredient_hunt`) | Cooked minigame scripts/data from `BOF3_DISC` | `bof3_minigames_parity_test` |
## 10. Rendering/Effects, Audio & Movies

| Family | System / Mechanic | Leaves Done / Total | Closure Mode | OpenBOF3 Design | Data Source | Parity Test |
| --- | --- | :---: | --- | --- | --- | --- |
| [`RW-48`](REWRITE_LEAVES.md#rw-48) | HD-2D terrain/sprites, CLUT palette animation, screen flashes & AgX HDR | **0 / 22** | Individual | `FrameGraph` HD-2D passes + Slang palette/fade/flash shaders + 120+ fps interp | Cooked sprites/maps/palettes from `BOF3_DISC` | `bof3_render_effects_parity_test` |
| [`RW-49`](REWRITE_LEAVES.md#rw-49) | Sound effects, proximity SE, VAB/SEP music & XA streaming audio | **0 / 12** | Individual | Lock-free RT audio graph (`engine/client/audio`) + `legacy.dll` PS1 SPU hook | Cooked/streamed VAB/SEP/XA from `BOF3_DISC` (dummy audio in CI) | `bof3_audio_parity_test` |
| [`RW-50`](REWRITE_LEAVES.md#rw-50) | FMV / STR movie playback (logo, intro, cutscenes) | **0 / 9** | Individual | Async video decoder adapter in `games/bof3/legacy/` feeding `FrameGraph` | Read-only STR streams from `BOF3_DISC` | `bof3_movie_parity_test` |
