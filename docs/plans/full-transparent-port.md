# OpenBOF behavioral port and migration plan

Players should be able to finish the original campaign, save, reopen it and change one asset, rule or system at a time. Use the supplied game code to keep the campaign playable while moving each decision and its state into the game’s EnTT world. Finish by running from cooked content with no dependency on the temporary machine.

**Current status.** The [ledger](../rewrite_leaves.json) records **974/974 Unit/Decoder and 5/974 Interactive Playable** across 50 families. Reused code carries the campaign beyond those five verified behaviors. The [migration log](migration-log.md) keeps the measurements, source links and known differences for each transfer. See the [launch guide](../../README.md#play-on-linux) to play.

The [dashboard](../REWRITE.md) breaks down coverage by area. The interactive checks cover the Start prompt update, the title fade wait, repeated inputs, [chapter comparison and script variables](migration-log.md#scenario-variables-and-the-train). All five transfers below still need independent end-to-end verification. The [client controls](../architecture/client.md#playback-controls) and [campaign examples](../../games/bof3/packs/fast_start/README.md) can be used independently.

## Delivery backlog

The [launch guide](../../README.md#play-on-linux) runs the campaign with supplied media. The [standalone SDK](../../sdk/include/openbof3/sdk/README.md) also supports original games without campaign code or assets. Build all private session modules from one revision. A tagged download describes the code at its tag, even when the main branch has moved on.

| Work                        | Available now                                                                                                                                                                                                                                                                                              | Next acceptance check                                                                                                                                                                                                                                          |
| --------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Reference and verification  | Six recordings cover the opening, combat, world travel, saves, defeat and Continue. The [migration log](migration-log.md#independent-drawing-surface) records two differing pixels.                                                                                                                        | Resolve the two GPU sampling cases with reproducible device evidence. Compare all six routes without relaxing the image checks. Extend recordings through each chapter and ending.                                                                             |
| Engine and SDK              | The [build graph](../architecture/subsystems.md#layer-dependency-graph) checks library direction. Independent C and C++ games receive input, draw and preserve state across reload. Gameplay and video build separately.                                                                                   | Verify each replaceable system with a second implementation, replayable randomized inputs, sanitizers, leak checks, allocation counts and release timings. Test installed consumers on every supported platform.                                               |
| Content and formats         | Loose and packed assets share a virtual filesystem. The campaign accepts typed, fixed-length [EMI replacements](../architecture/modding-and-assets.md#replace-emi-data-in-a-campaign). The importer can rebuild changed sizes.                                                                             | Load an edited map, table and dialogue from a project. Validate aliases, layout and budgets before publishing. Replace fixed disc addresses with logical records and prove cooked and imported data give the same result.                                      |
| Modding                     | The SDK has data and control phases. Campaign F6 reloads validated data for timing, labels, escape, encounters, stat caps and textures.                                                                                                                                                                    | Start scripts in an isolated candidate. Test scoped hook ordering, cancellation, per-mod options, persistent settings and successful and failed reloads across two worlds. Bind rules to campaign decisions and keep the prior generation playable on failure. |
| First native campaign slice | Individual policies and state run in C++ and EnTT alongside the provider. The [retirement inventory](#reproducible-inventory) counts compiled units and writable symbols separately.                                                                                                                       | Transfer the five route sections below in order. Resolve a second valid input at each branch, inspect real captures and compare effects and RNG draws.                                                                                                         |
| Progression and saves       | Standalone rules support wide stats and variable spans. The campaign adapter still stores 16-bit stats and uses the original 99-level growth table.                                                                                                                                                        | Persist stable IDs, variable rosters, equipment, items, growth curves, RNG streams and mod versions. Exercise expanded values. Reject a lossy card export and preserve the original save.                                                                      |
| Presentation and media      | The independent drawing surface supports native and fourfold display. The client provides [six output filters](../architecture/client.md#output-filters).                                                                                                                                                  | Validate masks, palette changes, coverage and brightmaps, geometry, animation, lighting, movie and audio timing against the reference. Measure frame time and memory at each quality level.                                                                    |
| Studio                      | Existing tools validate, cook and verify packs. The game can consume Studio texture editions and compatible data edits.                                                                                                                                                                                    | Open an isolated project, edit maps, encounters, tables and branching dialogue, validate references, preview in the game and reimport a published pack. Preserve source files and unknown fields.                                                              |
| Remaining game              | The compatibility runtime supplies later behaviors. The [family list](../REWRITE.md) includes story, companions, bosses, transformations and optional activities.                                                                                                                                          | Prove later chapters, alternate choices, minigames, endings and reloads. Remove every transitional execution dependency. Boot from cooked packs on a machine without the source checkouts.                                                                     |
| Platform delivery           | Linux has headless and graphical hosts. [Portable consumers](../../sdk/include/openbof3/sdk/README.md#cross-build-checks) run under Wine and Node. Android ARM64 builds are compile-only. The [separate PSX build](../../tools/build_psx.py) reconstructs the matching original program from local inputs. | Verify the modern engine and installed SDK on additional hosts. Assess target memory and toolchain constraints for each port. Keep PSX reconstruction and modern runtime results separate.                                                                     |
| Expansions and DLC          | Deferred until the core refactor and campaign checks are complete.                                                                                                                                                                                                                                         | Deliver three expansions and five mechanically distinct add-ons through public pack and SDK contracts. Test each alone, together and across saves.                                                                                                             |

## Shortest path to the first playable EnTT slice

**Next work.** Keep the [per-world rules](../architecture/modding-and-assets.md#per-world-rules) independent of the provider. Transfer the remaining field collision responses, battle state and presentation as groups. Use the measured activation and eviction order to verify each recording. Use the shared party actions as the pattern for grouping common behavior across images. Freeze overlay descriptors only after tracing writes and address aliases. A file name or section name alone cannot establish immutability.

The [normal-speed route](../../games/bof3/tests/replays/save-and-load.replay) reaches Cedar Woods before Yraall. Use its first 48,500 ticks through the `yraall` capture for the slice. Keep Camp Diary, defeat and Continue as a separate check. These ticks identify observations on this recording. Game logic must use actual input and state.

| Transfer in order          | Evidence from the recording                                                   | What must be true before switching the owner                                                                                                                                   |
| -------------------------- | ----------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| 1. Input and frontend      | Title installed at 633, Start overlays at 1,327 and 1,328                     | Replay idle, early Start, held and released buttons, New Game, Cancel and Continue. Match the input gate, prompt choice, fades, cue and next callback.                         |
| 2. Scenario and actors     | SCENA00 at 2,316, Area 024 at 2,606                                           | Resume the Whelp script at the same instruction. Match actor identity, position, elevation, collision, camera, dialogue, flags and first controllable step.                    |
| 3. Battle and field return | Battle at 7,385, Boss 001 at 7,446, Magic 120 at 7,947, Boss 004 at 12,238    | Compare ordered actions, targets, random draws, HP, status, effects, rewards and field resume. Exercise a different valid action and a cancellation where the menu permits it. |
| 4. Train and Cedar Woods   | Area 002 at 15,493, Boss 007 at 17,493, Area 031 at 19,469, SCENA01 at 26,168 | Carry the same party, inventory and flags across loads. Verify cage controls, dialogue waits, scene changes and the first free movement after each lock.                       |
| 5. Yraall and persistence  | Area 033 at 48,200, Camp at 65,432 and reload at 83,735                       | Walk into and back out of a map location. Verify the diary bytes and cold Continue in an isolated profile, including a second profile with an empty slot.                      |

**Exit criteria.** Play the route by hand and through automation without falling back to the machine for any part of the slice. Verify independent worlds, a cold reload, a live strict Luau rule change and a loose asset override with rollback. Require exact state, audio and image comparisons, inspected captures and the [interactive evidence rules](#verification-and-release).

## What runs today

- Session ABI 38 supports [EMI data packs](../architecture/modding-and-assets.md#replace-emi-data-in-a-campaign) and [4× display profiles](../architecture/client.md#use-the-studio-display-profile), converts pending displays straight into host buffers on presentation and binds [29 typed resources](../../games/bof3/include/bof3/session_controls.hpp) to each world. The field owns turn ramps, encounter progress and the Whelp cursor. [Field and combat policies](../architecture/modding-and-assets.md#per-world-rules) make movement, contact, turn, reward and damage-display decisions. The private provider still holds actor records and executes its collision, battle and display callbacks. Run `make test-game` with `BOF3_DISC` set to rebuild the campaign and check the opening through the train.
- [Personal actions](../../games/bof3/include/bof3/personal_actions.hpp) select turn, interaction and effect rules by character form. The disc adapter imports party combinations from the manifest and still executes actor, animation, collision and item callbacks. [Pinned comparisons](migration-log.md#personal-actions) cover each party slot. Later field scenes still need interactive checks.
- The [opening and mine tests](../../games/bof3/transition/tests/boot_test.cpp) exercise the title, Start and Dauna Mine through tick 15,408. The mine recording ends before Area 002 loads. Later [train, Cedar Woods and world map checks](migration-log.md#scripted-battles-and-the-train) cover individual handlers. A previous wrapped run through these areas does not establish independent EnTT ownership.
- The [six current routes](migration-log.md#session-36-and-replay-evidence) matched source audio, card bytes and the ordered history of 212 image activations and evictions. The 85,000-tick run reached Camp Diary, defeat and Continue. Bunyan’s cottage uses a separate saved start. The [earlier five recordings](migration-log.md#recorded-route-results) used a different source revision.
- The [independent surface](../../sdk/include/openbof3/sdk/README.md#drawing-without-a-host) handles drawing and display conversion. In both trials of the [integrated comparison](migration-log.md#independent-drawing-surface), 51 of 53 captures matched stock Enhanced. McNeil at tick 51,000 and Bunyan at 59,350 each differ by one native pixel. Keep strict cross-runner comparisons enabled.
- [Timing changes](../architecture/client.md#change-menu-and-reward-timing) and [label overrides](../architecture/client.md#change-menu-labels) exercise per-world campaign data. [Menu comparisons](migration-log.md#timing-and-label-mods) cover 37 keys across four overlays. The [data loader](../architecture/modding-and-assets.md#publishing-data) validates ordered changes before publishing. The three-pack Config check at tick 2,235 displayed **Exit** or **Done** according to request order. All 1,647,676 stereo frames matched across three directory and archive combinations. A windowed F6 test kept the previous frame on invalid text and accepted the corrected pack. Full script and system replacement remains open.

### Try the transitional client on Linux

Run `make run` with [your USA disc](../architecture/client.md#disc-sources) selected. This builds the campaign with `game.so` and `game_session.so`. Use `make run-legacy` for the separate `game_legacy.so` menu and camera comparison. It stops before field gameplay. Give concurrent sessions distinct `--profile` directories.

### Reproduce a session

Set `BOF3_DISC` to the USA CUE or a folder with one CUE. Build with `make build`. The [replay runner](../../games/bof3/tools/replay.py) compares the campaign against the supplied Enhanced binary. For a short check, use one of these commands.

```sh
python3 -B games/bof3/tools/replay.py new-game
python3 -B games/bof3/tools/replay.py dauna-exit
```

Use [offline replay checks](../architecture/client.md#reproduce-the-evidence) before starting a run. At each command boundary the client must report the expected tick and zero stubs. The six recordings list ordered image activations and evictions. Enhanced reports each first install. The client must report the top of the resident stack after every event tick and at every input and capture boundary. The mine test compares the full stack on each tick. For the other recordings, use the [instrumented builds](../architecture/client.md#reproduce-the-evidence) to compare the complete event streams, including changes within one tick.

Each invocation runs two trials in fresh profiles under `build/port/replays`. The [recordings](../../games/bof3/tests/replays) fix the disc and card hashes, rules, timing, input holds, image boundaries, shots and source audio hash. An input starting at 1,601 for 12 ticks affects ticks 1,602 through 1,613. A shot observes the completed tick. Preserve the same input across checkpoint boundaries.

Read `evidence.json` for separate repeatability and cross-runner verdicts. `--trials 1` leaves repeatability unknown. `--capture-only` omits presentations between observations while game, video and audio ticks still run. Stock pixel drift makes strict runs return 1. Check for extra overlay installs between samples and for unmeasured native globals before transferring an owner. The [recording notes](migration-log.md#reproduce-a-session) include long-run card generation and a synthetic Continue fixture.

### Opening playback

The [shared decoder](../../games/bof3/legacy/src/mdec.hpp) matched all 231 source frames. The original opening plays 220, each for two ticks. Start skips it and Confirm leaves it running. The [client test](../../games/bof3/tests/retail_boot_and_dauna.py) checks native-size frames, sound activity and both paths into the title. Preserve page flips, XA timing and disc position. [Decoder evidence](migration-log.md#opening-playback) excludes scaled presentation and physical devices.

### Audio and profile ownership

The campaign produces signed 16-bit stereo at 44,100 Hz and 53,693,175 / 897,619 ticks per second. Compare every frame including silence before device conversion. The host consumes the borrowed block immediately and queues owned samples for SDL. Keep game code off the callback. Test paced playback, underruns, hotplug, seek, pause and separate music and effects controls on real devices.

[Bind cards](../../games/bof3/transition/cards.hpp) before the first tick. A nonempty profile owns `saves/card1.mcr` and `saves/card2.mcr` at 128 KiB each. An empty profile stays in memory. Reject malformed headers before writing. Validate directory chains and slot checksums separately. Keep [disk cards and profile tests](migration-log.md#audio-and-profile-ownership) separate from process snapshots.

## Where state and control belong

Which component decides what happens on the next tick? Solid edges show the default and optional paths. Dotted edges show planned work. Only one implementation of each behavior may mutate a live world.

```mermaid
flowchart TD
    Host["openbof client"] -->|input and fixed ticks| World["SimWorld and GameHost"]
    Host -->|comparison only| Legacy["game_legacy"]
    Legacy -->|ContentPackage| Bridge["HostBridge"]
    World -->|GameApi| Game["game module"]
    Game -->|read input and content| Bridge
    Game -->|submit frame| Bridge
    Bridge -->|draw lists and media requests| Client["SDL_GPU or bgfx and client audio"]
    Host -->|campaign| Adapter["game_session"]
    Game -->|session calls| Adapter
    Adapter -->|one vertical blank| Machine["Machine and overlay registry"]
    Machine -->|execute| Units["Pinned game C and slots"]
    Machine -->|pixels and samples| Adapter
    Adapter -->|borrowed output| Game
    Game -->|borrowed stereo per tick| Stream["PlaybackStream"]
    Stream -->|owned audio queue| Client
    Adapter -->|profile store| Cards["Two disk cards"]
    Game -->|migrated behavior| Systems["EnTT systems and components"]
    Mods["Ordered packs and strict Luau"] -.->|frozen data and hooks| Systems
    Mods -.->|same hook contracts| Adapter
```

### Ownership and failure boundaries

| Owner                                                                                                              | Contract                                                                                                                                                                     | Check before switching                                                                                                                   |
| ------------------------------------------------------------------------------------------------------------------ | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------- |
| [Client](../../engine/hosts/client/main.cpp) and [GameHost](../../engine/sim/src/game_host.cpp)                    | Own SDL events, fixed ticks, profiles, devices and module lifetime. The simulation owns the registry.                                                                        | Render twice without advancing simulation. Run [sandbox](../../games/sandbox) with no disc. Reject incompatible API tables.              |
| [Game module](../../games/bof3/src/game.cpp)                                                                       | Keep actor and battler state on entities. Store timers, script continuations and services in registry context. Pass typed values to stateless C++23 systems.                 | Run two worlds with different inputs, destroy one and confirm the survivor advances unchanged.                                           |
| [Session adapter](../../games/bof3/legacy/src/session.cpp) and [provider](../../games/bof3/transition/session.cpp) | Validate [table size and version](../../games/bof3/include/bof3/session.hpp). Keep the reader, machine, console addresses and mutable symbols private to each Linux package. | Release borrows, jobs and callbacks before destroying the machine and unloading the library. Block unsafe reload across suspended calls. |
| [Importers](../../games/bof3/legacy) and [SDK loader](../../sdk/modding/src/mod_loader.cpp)                        | Convert source formats to typed records. Preserve source hashes, logical IDs, units, dependencies and schema versions. Keep game-specific readers in the game.               | Reject incomplete sources and broken references before publication. Retain the previous generation on failure.                           |
| [Save rules](../../games/bof3/transition/save_record.inc)                                                          | Persist stable IDs, flags, random state, timers, pending events and mod data. Resolve references on load.                                                                    | Reopen in a fresh process. Test repeated migrations and mod removal. Refuse an unsupported conversion before overwriting a save.         |

Keep `engine/` and the public SDK game-agnostic and free of console assumptions. The supplied PsyZ checkout at `00fb42e6f` includes MPL-2.0 files and headers marked unlicensed. Restrict it to the private transition build and remove it before release. See [ownership details](migration-log.md#ownership-and-failure-boundaries).

## Reproducible inventory

The table below uses [the pinned definitions](../../games/bof3/compat/revision.txt) from decomp `b052e6127e`, Enhanced `445d615539` and its PsyZ submodule in the Linux campaign release build. Earlier counts used a different revision and configuration. Compare writable symbols only within the same build configuration. Set `BOF3_DISC` and point `DECOMP` to a local repository with that commit.

```sh
export PATH="$HOME/.local/share/mise/shims:$PATH"
cmake -G Ninja -S games/bof3/compat -B build/port/compat -DCOMPAT_DECOMP_DIR="$DECOMP"
cmake --build build/port/compat -j4
ctest --test-dir build/port/compat --output-on-failure
cmake -G Ninja -S games/bof3/transition -B build/port/runtime \
  -DCOMPAT_DECOMP_DIR="$DECOMP" -DBOF3_ENHANCED_DIR="$PWD/../enhanced" \
  -DPython3_EXECUTABLE=/usr/bin/python3
cmake --build build/port/runtime -j4
ctest --test-dir build/port/runtime -V
```

[The inventory tool](../../games/bof3/transition/retirement.py) writes `build/port/runtime/retirement.tsv` from the exact object list and `native/sources.tsv`. Each unit gets a row, even with no writable storage. Additional rows identify symbols by image, wrapper, name, section and byte count. Compare the same compiler, configuration and source pins. [The source map](../architecture/source-map.md) supplies call sites, tables and dispatch edges. An unresolved indirect call requires a trace.

| Origin                                  | Compiled units | Writable symbols | Replacement owner                             |
| --------------------------------------- | -------------: | ---------------: | --------------------------------------------- |
| Engine                                  |            285 |              114 | Clock, input, state, party, field systems     |
| Title                                   |              3 |                1 | Frontend state and presentation               |
| Area                                    |            437 |            6,312 | AreaMap, FieldActor and area programs         |
| Scenario                                |            150 |              188 | ScenarioState and actor VM                    |
| Menu                                    |             74 |              585 | Dialogue, menus, commerce and saves           |
| Battle                                  |             63 |              233 | BattleParty and turn resolution               |
| Boss                                    |             28 |               94 | EnemyBattler and AI                           |
| Battle magic                            |            308 |              407 | Effect timelines                              |
| Character forms                         |              0 |                0 | Personal actions and disc identifiers         |
| Community                               |             20 |              142 | FairyJob and village state                    |
| Generated image data                    |              6 |              241 | Frozen records and instance resources         |
| Slot runtime                            |              1 |                7 | Per-world dispatch                            |
| Enhanced base, console and formats      |             34 |               90 | Host services and optional importer           |
| Enhanced game and runtime               |             18 |               39 | Instance, scheduler and overlay dispatch      |
| PsyZ provider                           |            142 |              172 | Native math, audio, input and media           |
| Session, controls, media and rasterizer |             59 |                0 | Session adapters, disc access and field rules |
| **Total**                               |      **1,628** |        **8,625** | **566 retired, 484 build omissions**          |

[The replacement list](../../games/bof3/transition/replaced-sources.txt) records 130 transfers. The selector also finds 143 replaced personal actions and 293 [single-word image identifiers](migration-log.md#overlay-identifiers). The game still uses these IDs to activate code from the disc.

The build separately omits 419 include-only wrappers and 65 scenario padding files. These omissions remove no gameplay or writable state. The exported padding in Scenario 15 remains compiled. Verify that `slots.c` and `native_slots.h` stay byte-identical across this change. Rebuild the private provider after changing the projection. Native snapshot region numbers can change across builds. Card saves use a separate format.

See the [retirement history](migration-log.md#unit-retirements) for earlier totals and the units each transfer removed or added.

## Shortest path to a playable build

Keep the existing host, disc reader and game code on the playable path. Use Enhanced as a separate reference. Move behavior at observed call sites where the same inputs and effects can be compared. The [build comparison](migration-log.md#shortest-path-to-a-playable-build) records why the campaign uses this adapter.

## Long-term owners and replacement tests

- [Platform and rendering](../../engine/hosts/client/renderer.cpp) use SDL3 for devices and events. The [RHI](../architecture/subsystems.md#rhi--client-rendering-enginerhi-engineslang-engineclient) exposes indexed draws, clipping, R8 masks, uniforms and instancing. Compare Vulkan readback on SDL_GPU and bgfx, including invalid passes. X11 resize during the opening movie passed on both backends. Wayland and the UI integrations still need verification. Keep the headless renderer independent.
- [Audio](../../engine/client/src/audio.cpp) uses SDL output and miniaudio decoding. Check PCM and playback position. Give RmlUi responsibility for replaceable player interfaces and Dear ImGui for tools once integrated.
- [Physics](../../engine/sim/src/physics.cpp) must be optional per world. Box3D is linked. Box2D remains planned. Keep original movement rules until collision, timing and replay checks pass.
- [Format adapters](../../engine/core/src/format_adapters.cpp) use Wuffs with guarded stb fallback and cgltf. Verify dimensions, units, dependency paths and decoded data before introducing new codecs.

### Replace one owner at a time

Trace every reader, writer and alias. Capture the old inputs, effects and ordering. Compare the candidate against [compiled C definitions](../../games/bof3/compat) in an independent world. Preserve yields, random draws and callbacks. Switch all writers together, remove the old storage and rerun the same checks. Track any remaining wrappers in the inventory.

### Package validation and library selection

The [pack reader](../../sdk/pack/src/pack.cpp) uses simdjson DOM. Reject duplicate keys, invalid paths, alias collisions and cycles. Resolve a logical override before an alias. [Measurements and importer gaps](migration-log.md#package-validation-and-library-selection) cover KTX2 transcoding, glTF images, material extensions and optional brightmaps.

### Where missing behavior goes

Report a missing original callback with its revision, image and first failing tick. Put temporary bindings in [transition](../../games/bof3/transition), disc formats in [legacy](../../games/bof3/legacy), and gameplay rules in [the game](../../games/bof3). Add a generic engine or SDK interface when another game can use it.

## Delivery order

### Stage 0. Establish a repeatable reference

Refresh `main` and `enhanced` in the private cache before each milestone. Review changed hooks, symbols and manifests. Keep sibling repositories read-only. Compare the matching build against supplied USA bytes, then run the native build, [source map](../architecture/source-map.md) and selected C tests. At `62a17f1a57` all 428 images matched and all 17 comparison tests passed. See the [baseline](migration-log.md#what-runs-today) for scope and warnings.

### Stage 1. Run the existing game in the client

Verify the opening route above, then extend through every chapter, activity, branch, ending, clear save and reload. Record each choice and outcome separately. Use normal-speed disc access for original timing. Label accelerated runs and synthetic starts separately.

### Stage 2. Transfer ownership without changing behavior

| Families              | Move first                                                                              | Boundary to test before retiring the old path                                                          |
| --------------------- | --------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------ |
| RW-01–06              | Clock, input, flags, dispatch and frontend into context resources                       | Reset, held input, repeat, fade, pause and RNG call order                                              |
| RW-07–10, 48          | Archives, tables, scripts and presentation into content providers and render extraction | Replay equivalent disc and cooked records, compare camera, geometry, masks, colors and texture changes |
| RW-11–16              | AreaMap, collision, camera, exits and encounters                                        | Evaluate the same cell, height, ladder, warp and encounter on each side of an area load                |
| RW-17–21              | FieldActor components, script execution and ScenarioState                               | Preserve scheduling order, waits, yields, branch conditions and actor identity across saves            |
| RW-22–24, 32–35       | Dialogue, localization, menus, commerce and persistence                                 | Match pagination, choice callbacks, cancel paths, currency, inventory deltas and save reload           |
| RW-25–31, 36–43       | Party, growth, masters, genes, BattleParty, EnemyBattler, effects and rewards           | Match seeded turns, status ticks, animation events, drops, victory, defeat and field return            |
| RW-44–47              | World travel, FishingRod, FairyJob, Desert and other activities                         | Compare route unlocks, timers, outcomes, inventory and persistent world changes                        |
| RW-21 across chapters | Replace each remaining scenario and effect overlay                                      | Re-enter from the prior chapter and resume after the last choice, including each ending                |
| RW-49–50              | Replace remaining sound and movie providers                                             | Check timing, audio samples, skipped and uninterrupted movies, and release of buffers on unload        |

### Mod contracts to prove during each transfer

1. Load dependencies in order through `data.luau`, `data-updates.luau` and `data-final-fixes.luau`. Validate and freeze records before `control.luau`. Track provenance and exercise conflicting patches, stable hook order, cancellation and rollback.
2. Test the same logical asset through disc import, lossless interchange, edited data and a packaged `.pk4`. Replace one texture, actor, formula and battle system independently. Test loose files, mods, DLC and full replacement packs.
3. Save provider IDs, versions, pack order, seeds and migration IDs. Load twice, then remove and restore a provider. Test capacities beyond the original limits and repeat with [classic caps](../../games/bof3/packs/vanilla_caps/pack.toml). Compare expanded runs under identical settings. The current replay reader accepts vanilla rules only.

### Stage 3. Remove the transition

Retire the machine, slot registry, C wrappers, PsyZ, mutable legacy symbols and special build inputs. Boot the whole game from cooked packs alone, then from the USA disc with the optional importer. Verify safe hot reload, independent concurrent worlds and a separate game running without BOF3 assets or modules.

## Verification and release

- Record binary and disc hashes, source pins, packs, rules and inputs. Stop at the first divergent tick. Check state and RNG order, source PCM, native scanout and final pixels separately. Fail missing captures, unsupported directives, stubs and low reads. Run Enhanced’s own `expect`, `digest` and `compare` checks separately.
- Profile identical release builds and hardware. Compare cold and warm starts, transitions, median and p99 simulation and GPU times, audio underruns, peak memory, allocations and uploads. Preserve the reference tick sequence.
- Run the [nine-step gate](../../AGENTS.md) before each integration commit. Verify isolation, inspect captures and the diff, and publish passing changes to `origin/main` only. Award [interactive credit](../REWRITE.md) after real client execution, automated end-to-end coverage, inspected images and exact unit parity for the migrated behavior. Review all 974 leaves before claiming completion.
