# Changelog

All notable changes to OpenBOF are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/2.0.0/), and versions follow
[Semantic Versioning](https://semver.org/spec/v2.0.0.html). Legacy session releases
(`session-33`, `session-35`, `sdk-play-1`) predate this changelog; future releases use SemVer
prerelease tags and sections here.

## [Unreleased]

## [0.1.0] - 2026-12-23

### Added

- Added the shared git-cliff configuration and changelog baseline.
- Added the 29 Next-Gen engine systems (`#164`, `#165`, `#166`, `#167`, `#168`, `#169`, `#170`):
  normal, roughness, emissive, and ORM material maps; `DirectionalLight`; `ShadowAtlas`; Virtual
  Shadow Maps; five-level Radiance Cascades GI; volumetric scattering; L2 SH Sky Light with
  occlusion; lightmaps; depth of field; screen-space FX; `FrameGraph` dead-pass culling and
  aliasing; `DrawBatcher`; linear sampler anisotropy clamping; async compute seam; GPU particles;
  shallow-water and Eulerian fluid simulations; HDR smoke and fire simulation; trauma-squared
  camera shake; ADSR haptics; zero-alloc `BehaviorTree` and `Blackboard`; hierarchical state
  machines (HFSM); skeletal glTF 2.0 and Rig2D loading with two-bone IK and `AnimGraph`; XPBD
  cloth; facial animation; and UI visual hierarchy, optical alignment, and WCAG AA validation.
- Added the zero-alloc combat and action ticket coordinator (`sim::TicketCoordinator`) with typed
  extensible pools, Valve-style AI Director intensity pacing, starvation fairness, deterministic
  tie-breaking, preemption, and `BehaviorTree`/`Blackboard` integration (`#171`).
- Wired `bof3::BattleAiDirector`, `bof3::DialogueFacialBridge`, and `UIScreenValidator` startup
  validation with `--safe-inset-*` safe-area sync into `games/bof3/` (`#174`).
- Added the lean pay-only-for-what-you-use `client::NextGenPipeline` coordinator with lazy
  `std::unique_ptr` subsystem ownership, bitmask gating, single-branch early-outs, and zero
  steady-state allocations, wired into `engine/hosts/client/` (`#173`).
- Added multi-device, multi-resolution widescreen detection (`client::DetectWidescreenLayout`) with
  exact rational safe-area mapping, PAR support, deadzone above `4:3`, centered `21:9`
  `hud_safe_rect`, hybrid Hor+/Vert+ FOV projection, and live HiDPI, safe-area, and orientation
  tracking (`#178`).
- Added empirical SDL 3.4 Vulkan four-profile feature ladder negotiation, extracted client shader
  libraries, GPU capability tiers, five-level lighting and AO with four-level experimental FX,
  six-tab overlay alignment, and the playable WebAssembly folder picker (`#161`, `#162`).
- Added the full 17-mode `bof3::GameMode` runtime loop (`Title`, `StartMenu`, `ContinueLoad`,
  `NameEntry`, `Config`, `AreaLoading`, `Field`, `Dialogue`, `FieldMenu`, `BattleTransition`,
  `Battle`, `BattleVictory`, `WorldMap`, `Camp`, `Shop`, `Inn`, `GameOver`) split across lean
  `<300L` PascalCase controllers (`area_transition`, `field_controller`, `battle_controller`,
  `menus_and_world`), with Save v2 round-trip, `ReloadHeader` v5 hot-reload persistence, and
  `runtime_full_loop_test.cpp` (`#181`, `#185`).
- Added opt-in battle turn HP/AP regen (`kTurnRegenBaseBp = 200u`, `kTurnRegenApBaseBp = 225u`),
  `BattleAiDirector` RAII ticket acquire/release, `IsBossCoreBlocked` target protection, side-channel
  spell crit (`EvalSpellCritChancePct` and 1.5x `ApplySpellCritDamage`), `Examine` learn pity sync,
  `BattleDamageFxQueue`, and retail formation/reinforcement spacing (`s_EncounterEnemyOffsets`,
  `s_EncounterSpawnOffsets`, `scroll_dir` rotation, two-pass reach clearance, no force-spawn)
  (`#182`).
- Added field locomotion, uncapped `FieldPartyChain` breadcrumb trail, ladder climb and 5-step
  leader switch modes, opt-in field step HP/AP regen (`25u/800u` HP, `20u/550u` AP), the
  `MovieController` state machine (`Idle`, `Playing`, `Skipped`, `Completed`, `Unavailable`), and
  unbounded numeric/named area ID transitions (`#183`).
- Added `DialogueController` wrapping `DialogueSession` and `IDialogueFacialSink`,
  `UiBridgeController` with `Classic`/`Modern` themes and disabled zero-cost path, and typed
  `AudioCueKind` / `AudioCueEvent` / `AudioCueRing` with zero SDL3 linkage (`#184`).
- Integrated `MovieController` (graceful `Unavailable` startup/new-game fallback),
  `UiBridgeController` (toggleable via `RuntimeFeatureFlags` with live mode sync), and top-level
  `AudioCueEvent` emission (`BattleStart`, `BattleVictory`, `DoorWarp`, `AreaLoaded`, `MovieSkip`,
  `GameOver`) into the runtime loop (`#185`).
- Added `engine/base/constants.hpp` with shared named `constexpr` constants and added unit tests
  for all 11 functions in `games/bof3/include/bof3/rpg_formulas.hpp` (`#175`, `#176`).

### Changed

- Completed cleanroom cutoff and codebase polish (`#163`, `#172`, `#176`, `#177`): standardized on
  PascalCase naming (`#157`), eliminated magic numbers across engine and SDK (`#159`, `#160`),
  grouped scattered mutable globals into cohesive state structs (`#175`), refactored
  `rpg_formulas.hpp` with named constants and a lookup table (`#176`), split `skeletal_rig.cpp`
  below 300 lines (`#177`), cleared `lizard -w` complexity warnings, kept production files below
  300 lines (excluding the frozen C11 ABI header), and cleared `TODO`/`FIXME`/`STUB`/`HACK`/`XXX`
  markers.
- Stabilized sanitizer/debug wall-clock test budgets in `advanced_render_test.cpp` and
  `luau_mod_test.cpp` (`#177`, `#178`).
- Lowered all 10 enemy and boss combat scaling exponents by 10% in `enemy_scaling.hpp` and
  `world_tier.hpp` (regular `1.17 / 0.95 / 0.97 / 0.58 / 0.81`, boss
  `1.30 / 1.04 / 1.04 / 0.65 / 0.90`; EXP `2.00` and Zenny `1.60` unchanged) (`#181`).
- Replaced redundant boolean fields on `client::WidescreenLayout` with `constexpr` query methods
  derived solely from `AspectClass` (`#180`).
- Verified honest rewrite ledger status (`docs/rewrite_leaves.json`): `974/974` Unit/Decoder Tested
  and `5/974` Interactive Playable pending `BOF3_DISC` interactive verification (`#181`, `#185`).
- Updated active architecture and modding docs to remove stale sandbox references and match
  PascalCase naming (`#172`, `#177`).

### Removed

- Removed `games/bof3/include/bof3/domain/scenario/chapter_stub.hpp` and the hardcoded Dauna Mine
  Chrysm crystal placement hack in favor of data-driven area placements (`#181`).
- Removed legacy PS1/LP64 byte-offset headers and transition-only tests (`#163`, `#176`).
- Removed remaining `games/sandbox/` and `mods/dev-gym/` remnants and dead `unlock_sandbox_kit`
  fields while preserving Luau VM `luaL_sandbox` security (`#172`).

[0.1.0]: https://github.com/raulcorreia7/openbof3/releases/tag/v0.1.0
[unreleased]: https://github.com/raulcorreia7/openbof3/compare/v0.1.0...HEAD
