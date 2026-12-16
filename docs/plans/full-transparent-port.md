# OpenBOF behavioral port and migration plan

Get a continuous game running from the supplied source and disc, then replace one subsystem at a time behind the same inputs and outputs. A replacement ships when a replay can cross its boundary without changing what happens next. The default client must eventually reach the ending and reload the clear save with no transitional runtime installed.

## What runs today

At OpenBOF commit `e408c3b`, [Runtime::tick](../../games/bof3/src/runtime.cpp) drives Title, Start, Name Entry, Config and Field. Config sets the camera to Dauna Mine and initializes scene 5 directly. Field input moves that camera. The [GPU test](../../games/bof3/tests/retail_boot_and_dauna.py) exercises these screens, the movie skip and camera motion. It cannot prove a single actor step, battle or chapter transition. The retired prototype's campaign tests and gym instructions describe historical code.

The [machine ledger](../rewrite_leaves.json) records **974/974 Unit/Decoder and 0/974 Interactive Playable** across 50 families. Unit credit predates the prototype deletion. Keep a separate record of routes traversed by reused code. No interactive credit comes from compiling, launching an external player, entering a checkpoint, or replaying a wrapped subsystem.

| Evidence                                                                                    | Measured result                                                                       | Limit                                                                           |
| ------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------- |
| Clean Linux debug run                                                                       | 66 of 66 tests passed                                                                 | Disc was unset                                                                  |
| [Pinned definitions](../../games/bof3/compat/revision.txt) from decomp enhanced `630e0b1c9` | 17 of 17 comparison tests passed with C enabled                                       | Selected definitions only                                                       |
| Separate matching build with USA payloads                                                   | 428 of 428 image hashes and byte comparisons passed                                   | Verifies the period build, independently of native behavior                     |
| Native source build                                                                         | 2,461 C files and 476 headers under `src/`. 425 images emitted native units           | Includes shared source fragments. Image count differs from the matching build   |
| Enhanced `4a6e84a7a`                                                                        | 32 route files. The supplied build directory points to a submodule at `3212668f1`     | Record the actual binary hash and compare the two pins before attributing drift |
| Pinned `config/hooks.toml`                                                                  | 274 entries including 40 table bases, 63 value hooks, 59 events and 29 function hooks | Declarations alone do not prove reachable or replaceable behavior               |

### Try the transitional client on Linux

The [optional adapter](../../games/bof3/legacy/src/session.cpp) loads the same pinned runtime into `openbof`. The [game entry](../../games/bof3/src/game.cpp) validates a [session table](../../games/bof3/include/bof3/session.hpp) in the content package. It advances one vertical blank per tick and retains the previous image over pending ticks. The [provider](../../games/bof3/transition/session.cpp) owns the CUE reader, software video and machine. The normal importer and sandbox remain independent. This build supports one live machine, the USA CUE and original timing. It plays the combined game audio and binds cards to the selected profile. Hot reload, concurrent sessions and mod replacement remain open.

First build the private runtime as shown under Reproducible inventory. Then run the following from the repository root with `BOF3_DISC` set to the USA CUE.

```sh
cmake --preset linux-sdl-gpu -DBOF3_SESSION_LIBRARY="$PWD/build/port/runtime/libbof3_transition.so"
cmake --build --preset linux-sdl-gpu -j4
adapter="$PWD/build/linux-sdl-gpu/lib/game_session.so"
build/linux-sdl-gpu/bin/openbof --vanilla --adapter "$adapter" --disc "$BOF3_DISC" --profile "$PWD/build/port/player"
```

Omit `--adapter` to run the default client. Set `-DBOF3_SESSION_LIBRARY=` on the next configure to remove the optional target. The test target `bof3_client_retail_boot` checks both paths when configured with the provider.

### Reproduce a session

Set `BOF3_DISC` to the USA CUE. Build the private provider and client above. The [replay runner](../../games/bof3/tools/replay.py) uses the supplied Enhanced binary for comparison. Each call creates two independent runs in a new directory under `build/port/replays`. Use `--trials 1` for diagnosis. One trial leaves repeatability unknown. The default exercises every draw. Pass `--capture-only` to skip client presentation between observations while the provider still runs every video, audio and game tick.

```sh
python3 -B games/bof3/tools/replay.py new-game
python3 -B games/bof3/tools/replay.py dauna-exit
python3 -B games/bof3/tools/replay.py save-and-load --capture-only
```

For a cold Continue or Bunyan route, take the directory printed by the save-and-load run. Pass its `0/openbof/profile/saves` directory to `python3 -B games/bof3/tools/replay.py continue-camp --cards PATH`. Substitute `bunyan` for `continue-camp` to play the longer branch. The runner checks both card hashes before use and copies the files into separate profiles. It never uses the player's default saves. A missing, stale or incorrect capture, a wrong tick, changed source audio, altered card, stub, low read or nonzero runner status fails the check. Current pixel drift makes strict runs return 1. Read `evidence.json` for the two verdicts. Repeatability compares trials of each implementation. Exactness compares the two implementations and the recorded expectations.

The [recordings](../../games/bof3/tests/replays) use Enhanced’s native `# bof3-replay-v1` rules and absolute holds. Enhanced accepts the same file via `--input`. Its player reads the rules, while the paired runner supplies duration, cards and shot times. For example, `at 1601 hold start for 12` presses Start for ticks 1,602 through 1,613. Gaps release all buttons. A shot observes the completed tick. Splitting a hold for a checkpoint leaves the physical button down. Include no machine code, paths, saves or media in a recording.

- The rules header fixes vanilla mode, CD timing, message speed, fixes, encounters, rewards, RNG and logo behavior. The current provider accepts the original settings. Reject other combinations until each provider can apply and report them. A fast run needs its own expectations. The reference soak seed controls random input generation independently of the game's original RNG.
- Commented TOML metadata records schema version, disc serial and ordered track hashes, the rational clock, output dimensions, duration, initial and final card identities, audio rate and PCM hash. Each image event pairs a tick with an overlay name. A `# shot` line carries a tick, unique label and expected last installed overlay. Unknown keys and overlapping holds are errors. Version any change in interpretation.
- The runner hashes the files it used, records provider pins and captures Enhanced's install history. OpenBOF samples the last installed image at every listed tick, including the end of each hold. This cannot exclude transient extra installs between observations. Add full event and state traces before moving ownership of RNG draws, scripts, inventory or rewards.
- Source PCM is interleaved signed 16-bit stereo at 44,100 Hz. Compare every frame including silence before device conversion. The paired tool accepts little-endian hosts. `--pcm-out` requires a new file and an offscreen streaming module. `--mute-audio` leaves source capture intact.

| Recording                                                            |  Ticks | Stereo frames | Evidence and limits                                                                                                                                        |
| -------------------------------------------------------------------- | -----: | ------------: | ---------------------------------------------------------------------------------------------------------------------------------------------------------- |
| [New Game](../../games/bof3/tests/replays/new-game.replay)           |  3,100 |     2,285,393 | Title through Name Entry. Four aligned images differ.                                                                                                      |
| [Dauna Mine](../../games/bof3/tests/replays/dauna-exit.replay)       | 15,408 |    11,359,398 | Two bosses and return to field. Four aligned images differ.                                                                                                |
| [Continue](../../games/bof3/tests/replays/continue-camp.replay)      |  3,595 |     2,650,329 | Slot list at 1,883, Camp at 2,759 and Yraall at 3,595. Three aligned images differ.                                                                        |
| [Save and Load](../../games/bof3/tests/replays/save-and-load.replay) | 85,000 |    62,665,717 | Continuous normal-speed reference from blank cards through the train, Cedar Woods, McNeil, Camp Diary, defeat and Continue.                                |
| [Bunyan](../../games/bof3/tests/replays/bunyan.replay)               | 64,500 |    47,552,205 | Separate cold Continue using the OpenBOF card. Yraall Road, battle wins, party change, cottage and Plate selection. All 14 captures differ at pixel level. |

All five routes produced byte-identical source audio against Enhanced. Both card files matched after the long run. Full rendering and capture-only rendering returned the same 5,988 observations, PCM and PNG hashes on Save and Load. The 18 shots showed the same scenes. Only the black fade at tick 18,100 matched every pixel. Three early marker expectations used the most recent load event instead of the last image still installed. A separate headless build of Enhanced confirmed the save menu at 66,927 and 67,265 and the battle overlay at 71,000. New Game reaches Name Entry on both clients. Inspect the remaining color conversion, sampling and blending differences in the [software rasterizer extraction](../../games/bof3/transition/raster.py). The 320×240 source occupies 1,170 centered pixels horizontally at 1280×960. The private snapshot retains the upstream license and notices.

A separate New Game diagnostic compared the pinned software rasterizer against Enhanced's digest log for all 3,100 ticks. Main arena bytes in the measured range, canonical scratchpad, VRAM, sound RAM, per-tick stereo and display state matched. Native game globals outside the arena remain unmeasured. Use the actual software rasterizer for these checks. The reduced headless video stub first differed in VRAM at tick 846.

### Opening playback

The [default importer](../../games/bof3/legacy/src/streams.cpp) decodes STR v2 with a prefix-checked coefficient table and an integer inverse transform. The wrong 12-bit codes overlapped shorter codes and produced colored blocks. The [client](../../engine/hosts/client/main.cpp) now holds the game clock until its opening finishes or the player skips it. The disc policy follows `src/logo/playback.c` at the pinned revision. Start skips and Confirm does not. The media browser still exposes the full clip.

An independent run of the private provider's 24-bit slice decoder produced 231 consecutive 320×240 RGBA8 frames from the USA disc. Their 70,963,200 bytes match the default decoder exactly, with SHA-256 `0e07a43ffa8944b686d07a6033cf28240aa5cb70511b6b98c70478d23349b878`. All 440 native-size SDL_GPU opening captures matched frames 1 through 220 twice each. The [boot test](../../games/bof3/tests/retail_boot_and_dauna.py) checks the indices, selected pixel hashes, audio activity and both paths into the mural.

These checks exclude scaled presentation, physical audio and optical drive timing. The optional session owns its own prebuffer, XA audio and display pages. The pinned Enhanced helper accepts Confirm as an extra shortcut. A private build copy restricts this to Start, matching `Logo_Main` without changing the source checkout or filtering gameplay input. Pressing either button for 12 ticks after tick 200 now distinguishes the two paths at tick 400. Only Start reaches the title overlay by then. Keep these results separate from interactive leaf counts.

### Audio and profile ownership

Session ABI 2 publishes its clock and sample rate and binds the profile before the first tick. [Card binding](../../games/bof3/transition/cards.hpp) validates both existing images for size, magic and frame-zero checksum before allowing writes. A nonempty profile creates missing `saves/card1.mcr` and `saves/card2.mcr` at 128 KiB each. An empty profile stays in memory. A malformed header fails startup. Directory chains and each game's slot checksum require separate validation. Disk cards remain separate from any future process snapshot. Do not bind a new store after a session advances.

The session owns the initial movie, game score, voices and effects. The [game](../../games/bof3/src/game.cpp) publishes a borrowed block in the world’s `PlaybackStream` each tick. The host consumes it immediately, clears the view and transfers owned samples through a bounded queue to the existing SDL audio stream. The callback never executes game code. A combined stream permits master volume and mono output. Separate music and effects controls need independent sources. The client follows 53,693,175 / 897,619 ticks per second for this provider. The default module keeps its existing 60 Hz clock.

Monitor `pcm` and `dropped_pcm` for submitted and discarded stereo frames, `pcm_underruns` for missed callbacks after initial buffering and `xruns` for SDL submission errors. Unthrottled tests can outrun a device. Paced dummy-device tests also exposed starvation under load. Keep physical playback, hotplug, residual clock drift, seek and pause as separate acceptance checks. An isolated four-process test saved a second Camp Diary slot, reloaded it in a fresh client, verified it stayed absent on another profile and created two blank cards on a third. The earlier saved start used accelerated reads to create Slot 1. The committed Continue recording requires the normal-speed Save and Load card.

## Where state and control belong

Which component decides what happens on the next tick? Solid edges show the default and optional paths. Dotted edges show planned work. Only one implementation of each behavior may mutate a live world.

```mermaid
flowchart TD
    Host["openbof client"] -->|input and fixed ticks| World["SimWorld and GameHost"]
    Host -->|explicit source| Legacy["game_legacy"]
    Legacy -->|ContentPackage| Bridge["HostBridge"]
    World -->|GameApi| Game["bof3 Runtime in registry context"]
    Game -->|read input and content| Bridge
    Game -->|submit frame| Bridge
    Bridge -->|draw lists and media requests| Client["SDL_GPU and client audio"]
    Host -->|optional adapter| Adapter["Temporary game adapter"]
    Game -->|session calls| Adapter
    Adapter -->|one vertical blank| Machine["Machine and overlay registry"]
    Machine -->|execute| Units["Pinned game C and slots"]
    Machine -->|pixels and samples| Adapter
    Adapter -->|borrowed output| Game
    Game -->|borrowed stereo per tick| Stream["PlaybackStream"]
    Stream -->|owned audio queue| Client
    Adapter -->|profile store| Cards["Two disk cards"]
    Game -.->|migrated behavior| Systems["EnTT systems and components"]
    Mods["Ordered packs and strict Luau"] -.->|frozen data and hooks| Systems
    Mods -.->|same hook contracts| Adapter
```

### Ownership and failure boundaries

| Boundary and source                                                                                                   | Owner and contract                                                                                                                                                                                                                                                                    | Required proof                                                                                                                                              |
| --------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------- |
| [Host](../../engine/hosts/client/main.cpp) to [GameHost](../../engine/sim/src/game_host.cpp)                          | Client owns window, input, pacing, profile, devices and module lifetime. SimWorld owns the registry. One tick consumes one pad sample. Render extraction is read-only.                                                                                                                | Repeat extraction and vary presentation rate without advancing scripts, RNG or audio. Boot sandbox without a disc.                                          |
| [Game entry](../../games/bof3/src/game.cpp) to [ABI](../../engine/sim/include/engine/sim/game_api_abi.h)              | The game exports the existing GameApi. GameHost also understands EngineServices and GameModuleApi. Keep these versions stable. Game-specific fields stay out of public headers.                                                                                                       | Reject a short table or wrong schema before loading. Quiesce jobs, detach callbacks and erase module context before unloading.                              |
| [Content import](../../games/bof3/legacy/src/content.cpp) to [GameContent](../../games/bof3/include/bof3/content.hpp) | Today the adapter creates a shared package and closes its local reader. A transitional session needs an owned reader for later sector requests. Keep the deleter in the adapter and release packages before unloading it.                                                             | Verify serial, sector ranges, raw stream availability, short reads and failure cleanup. Surface missing XA or STR explicitly for cooked sources.            |
| [Runtime](../../games/bof3/src/runtime.cpp) to temporary adapter                                                      | A size-checked table carries an opaque instance, rates, profile binding, tick and destroy. Add capture and restore with the save path. Keep machine types and memory addresses private. The game holds a handle in registry context. No static link from the game or headless binary. | A second session must fail explicitly until isolation is proven. Disable unsafe reload while a coroutine or borrowed buffer is live.                        |
| Enhanced `src/game/game.cpp`, `native_bindings.c`, `native_runtime.cpp` to decomp                                     | Reuse the descriptor, boot callbacks, contiguous setup and walk bindings. Enter through `SYS_Main`. Let the real loader install overlay functions and pointer spans. Never infer story transitions from constants.                                                                    | Trace resident image, active slot, load order, script PC, flags, step and waits across load, unload and return. Fail on missing providers.                  |
| Enhanced `src/runtime/machine.cpp` and `overlay_registry.cpp`                                                         | Call `RunVBlank` once per fixed tick. Preserve pad edges, disc latency, resume sites, original random draws and 30 Hz work inside the 60 Hz loop.                                                                                                                                     | Compare first divergent tick. Fast loading and fast story require separate route baselines.                                                                 |
| Enhanced `src/console/gpu` to [renderer](../../engine/hosts/client/renderer.cpp)                                      | Start with the integer software rasterizer from `src/platform/video/software_video.cpp` behind IVideo. Transfer owned RGBA through [RenderImage](../../engine/sim/include/engine/sim/host_bridge.hpp). Later replace packets with triangles, sprites and UI layers.                   | Check 15-bit color, 24-bit movies, display origin, blank frames, palettes, ordering, masks and blend modes. HeadlessVideo alone skips drawing commands.     |
| Machine audio and movie to [client media](../../engine/hosts/client/media.cpp)                                        | Choose exactly one owner of the logo and score. Consume every tick's PCM before the next tick. Queue bounded stereo blocks for a host-owned synth node. Never execute game code from the audio thread.                                                                                | Compare sample count and digest, XA sync, loop seams, movie skip, mute, pause, underruns, seek and shutdown. Test real devices separately from dummy audio. |
| [SDK loader](../../sdk/modding/src/mod_loader.cpp) to game                                                            | The SDK already validates and freezes its registry. Wire it into game startup before creating a session. Prevent later Luau writes to the separate PrototypeDb. Keep stable IDs, pack provenance and save namespaces.                                                                 | Show a mod changing a table, formula, scene, UI and asset on the same live route. Failed reload leaves state, saves and hooks unchanged.                    |
| Saves and hot reload                                                                                                  | Keep profile-local memory cards, short-lived native checkpoints and versioned semantic saves distinct. Persist IDs, flags, RNG, pending events, timers and mod data. Resolve references on load.                                                                                      | Resume in a fresh process, compare subsequent inputs, test mod removal and migration twice, reject incompatible data without overwriting the old save.      |

The transitional provider may use the supplied PsyZ checkout at `00fb42e6f` locally. Its license map separates MIT components, MPL-2.0 runtime files and headers marked unlicensed. Keep it out of the shipped stack. Archive only required source paths under the build directory. Never commit payloads, local saves, screenshots or provider binaries.

## Reproducible inventory

Use local Git objects. The standalone [transition build](../../games/bof3/transition/CMakeLists.txt) reuses the Enhanced game targets, which wrap decomp’s `native_game` and `native_slots`. Use CMake 3.28 or newer, Ninja, GNU binutils, Python 3.11 or newer with PyYAML, and an initialized Enhanced PsyZ submodule. It extracts pinned snapshots into the build tree. No branch switch, untracked source file or remote download participates. Run from the repository root with the supplied sibling checkouts.

```sh
export PATH="$HOME/.local/share/mise/shims:$PATH"
cmake -G Ninja -S games/bof3/compat -B build/port/compat -DCOMPAT_DECOMP_DIR="$PWD/../decomp"
cmake --build build/port/compat -j4
ctest --test-dir build/port/compat --output-on-failure
cmake -G Ninja -S games/bof3/transition -B build/port/runtime \
  -DCOMPAT_DECOMP_DIR="$PWD/../decomp" -DBOF3_ENHANCED_DIR="$PWD/../enhanced" \
  -DPython3_EXECUTABLE=/usr/bin/python3
cmake --build build/port/runtime -j4
BOF3_DISC="/home/rcorreia/projects/bof3/decomp/inputs/external/Breath of Fire III (USA).cue" ctest --test-dir build/port/runtime -V
```

[The inventory tool](../../games/bof3/transition/retirement.py) writes `build/port/runtime/retirement.tsv` from the exact object list and `native/sources.tsv`. Each unit gets a row, even with no writable storage. Additional rows identify symbols by image, wrapper, name, section and byte count. Compare the same compiler, configuration and source pins. [The source map](../architecture/source-map.md) supplies call sites, tables and dispatch edges. An unresolved indirect call requires a trace.

| Origin                             | Compiled units | Writable symbols | Replacement owner                         |
| ---------------------------------- | -------------: | ---------------: | ----------------------------------------- |
| Engine                             |            353 |              214 | Clock, input, state, party, field systems |
| Title                              |              6 |                2 | Frontend state and presentation           |
| Area                               |            590 |            6,679 | AreaMap, FieldActor and area programs     |
| Scenario                           |            238 |              340 | ScenarioState and actor VM                |
| Menu                               |             79 |              958 | Dialogue, menus, commerce and saves       |
| Battle                             |             64 |              343 | BattleParty and turn resolution           |
| Boss                               |             72 |              334 | EnemyBattler and AI                       |
| Battle magic                       |            411 |              711 | Effect timelines                          |
| Character forms                    |            162 |              179 | DragonGene and animation                  |
| Community                          |             24 |              217 | FairyJob and village state                |
| Generated image data               |            425 |              264 | Frozen records and instance resources     |
| Slot runtime                       |              1 |                4 | Per-world dispatch                        |
| Enhanced base, console and formats |             34 |               90 | Host services and optional importer       |
| Enhanced game and runtime          |             18 |               39 | Instance, scheduler and overlay dispatch  |
| PsyZ provider                      |            142 |              215 | Native math, audio, input and media       |
| Session and software rasterizer    |              1 |                0 | Temporary input and display bridge        |
| **Total**                          |      **2,620** |       **10,589** | **No retirements claimed**                |

These are writable object symbols on Linux x86-64, including static locals and initialized tables. The 2,425 game and slot units account for 10,245 symbols. The rest belong to support libraries. These counts include archive members the linker may discard. Trace actual writes separately. Match changes to a replacement owner, route and test before removing a unit. Track moved symbols explicitly. Changing optimization, renaming a symbol or unloading a library earns no retirement.

## Shortest path to a playable build

Select the session once at [game load](../../games/bof3/src/game.cpp), before creating the five-mode dispatcher. Switch the default only after the remaining client checks pass. Keep the existing host, reader, rendering backend, audio device and profile. The isolated module links the same machine as the headless tests. Keep changes to the dependency as small, reviewable patches against the pin. Move one writer at a time into OpenBOF after the complete game runs.

| Approach                                | Local evidence                                                                                                      | Decision                                                               |
| --------------------------------------- | ------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------- |
| Expand the current native screens first | All four aligned opening captures differ. At tick 3,100 Enhanced showed Name Entry while OpenBOF rendered the mine. | Retain working primitives. Stop extending the independent screen flow. |
| Use external playback                   | The host can present an external core but its state bypasses the game systems and hooks.                            | Reference only.                                                        |
| Reuse the native game and runtime       | Two real-disc tests exercise the same compiled title code with opposite input outcomes.                             | Close remaining client gaps before converting gameplay.                |

Measure both implementations on identical release builds, hardware, routes and asset sets. Record cold and warm startup, area transitions, simulation and GPU times at median and p99, audio underruns, peak memory, allocations per frame and upload bytes. At 60 Hz the frame budget is 16.67 ms. First remove duplicate decoding, repeated uploads and per-tick allocation. Profile before specializing any hot loop. Preserve the reference tick stream and visual checks when introducing direct GPU primitives, interpolation or widescreen.

## Long-term owners and replacement tests

Finish the continuous route first. Keep each modern interface narrow enough to give a second implementation the same inputs and observe its outputs. A library in a package manager does not establish a working backend. The versions below describe this Linux build.

| Owner                                                | Present evidence                                                                                                  | Delivery and acceptance                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              |
| ---------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| [Platform](../../engine/client/src/platform.cpp)     | SDL3 3.4.22 supplies the window, events and controllers.                                                          | Keep window, gamepad, text input, device changes and audio device lifetime here. Use [SDL window properties](https://wiki.libsdl.org/SDL3/SDL_GetWindowProperties) to hand the renderer native handles. Verify resize, focus, hotplug, high DPI and device loss on each supported desktop. No SDL types cross into simulation.                                                                                                                                                                                                       |
| [GPU](../../engine/rhi/CMakeLists.txt)               | Only null and SDL_GPU build today. The [client renderer](../../engine/hosts/client/renderer.cpp) assumes SDL_GPU. | Implement bgfx behind Device. Give it exclusive presentation ownership when selected. Map platform data, shader variants, render passes, sequential draws, handles, deferred destruction and asynchronous readback to [bgfx APIs](https://bkaradzic.github.io/bgfx/bgfx.html). Prove upload, texture origin, glyphs, alpha, masks, depth, transparent order, movie colors and exact capture ticks against SDL_GPU. Keep null for simulation. Switch the default after equivalent route coverage.                                     |
| [Audio](../../engine/client/src/audio.cpp)           | miniaudio 0.11.26 decodes audio. SDL owns output.                                                                 | Use SDL stream conversion for continuous audio and [miniaudio](https://miniaud.io/docs/manual/index.html) for asset decoding. Compare the original PCM before conversion. Test muting, pause, skip, seek, queue overrun, shutdown during playback and device replacement.                                                                                                                                                                                                                                                            |
| [Simulation](../../engine/sim/src/physics.cpp)       | Box3D is linked. Box2D 3.2.0 is installed locally, with no linked backend.                                        | Own one optional physics world per simulation and dimension. Step on a [fixed clock](https://box2d.org/documentation/md_simulation.html) and publish ordered contacts. Use Box2D for authored planar worlds and Box3D for volumetric ones. Preserve the game's movement rules until swept movement, slopes, triggers, ladders and camera constraints agree with the route.                                                                                                                                                           |
| [Player UI](../../engine/client/src/ui.cpp)          | HarfBuzz and FreeType support text. RmlUi and Dear ImGui are pending.                                             | Mount RmlUi documents and styles through the VFS, provide [system, file and rendering interfaces](https://mikke89.github.io/RmlUiDoc/pages/cpp_manual/interfaces.html) with lifetimes through shutdown. Bind read-only game view models and validated actions. Replace a dialogue, menu and HUD layer independently. Keep inspector tools in native [Dear ImGui backends](https://github.com/ocornut/imgui/blob/master/docs/BACKENDS.md), hidden by default. Verify focus, controller navigation, text metrics and no input leakage. |
| [Formats](../../engine/core/src/format_adapters.cpp) | Wuffs handles standard images, stb has common formats disabled, cgltf handles models.                             | Keep standard codecs generic. Decode family-specific bytes at the game importer, then validate dimensions, coordinates, color spaces, palette and animation timing. Test malformed input, missing dependencies and resource release on replacement.                                                                                                                                                                                                                                                                                  |
| [Game and SDK](../../games/bof3/src/game.cpp)        | The registry holds the host bridge. The session bypasses the five native screens.                                 | Own domain objects in EnTT. Keep per-world services in context. Record systems, execution phase, read and write sets, save schema and compatible hook versions. Reject conflicting writers or cyclic schedules before activation. Test independent worlds, a failed replacement, rollback and module reload.                                                                                                                                                                                                                         |

### Replace one owner at a time

Add an interface at an observed point of substitution. For each boundary, run the current implementation, collect its input and result, replay a candidate against those observations and change one writer at a tick boundary. Keep the current generation alive until all readers release it. Include schema version, owner, dependency versions and migration in saved state. Record mismatches by tick, stable ID and field. A failed trial must leave the active world untouched.

| Producer             | Smallest observable handoff                                               | First replacement experiment                                                                                                                |
| -------------------- | ------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------- |
| Launch and input     | World configuration, action sample and tick                               | Use a replay and a controller on the same title transition. Check edges and holds at different presentation rates.                          |
| Timing and RNG       | Clock ratio, pending events, ordered draw requests and results            | Restore across an encounter and compare the next decision and random draw. Preserve original ordering before splitting independent streams. |
| Resource importer    | Typed record, logical ID, source hash and dependencies                    | Replace one portrait without changing any other ID sharing its bytes. Reload the previous generation on removal.                            |
| Field and script VM  | Actor ID, movement intent, walkmesh query, trigger event and continuation | Exchange one actor script, then the movement resolver. Compare coordinates, trigger order and resume tick.                                  |
| Encounter and battle | Formation, command, target set, hit results and rewards                   | Override one formula, then the turn resolver. Compare HP, effects and inventory after returning to the field.                               |
| UI and renderer      | Read-only view model, user actions, ordered draw commands and handles     | Swap one window style, then the whole dialogue layer. Verify focus, cancel, shaping and input isolation.                                    |
| Audio and movies     | Timestamped blocks and images, transport events and completion            | Replace one cue and then one decoder. Check skip, resume, loop points, first and last samples and shutdown.                                 |
| Saves and extensions | Schema-tagged records, dependency IDs and version migrations              | Remove an optional pack, upgrade another, reopen twice and verify stable references or an actionable refusal.                               |

The remaster producer emits flat sibling packages for core, sprites, terrain, audio and optional PBR and brightmaps. Check `pack.toml`, version 1 `cook_manifest.json`, `pack_sha256` and aliases before publishing a generation. Test lossless, archival, lossless WebP, WebP, GPU and compact profiles separately. Resolve exact logical paths before aliases across loose files, user packs, DLC, remaster and base. Reject alias cycles, path escapes and missing required dependencies. Keep a logical ID even if the packaged model refers to a canonical resource.

Pending importer work includes Basis Universal transcoding for KTX2 with undefined Vulkan format, external glTF images, BasisU and WebP material extensions, optional mesh compression and normal decoding. Treat a missing linear `_bright` mask as zero, blend the light factor toward one using the mask, then add `_emissive` RGB. Keep trimmed sprite UVs aligned through `meta.brightmap` and resolve `extras.bof3.brightmap_uri` in the game importer. Measure ZIP contention before replacing the current reader with independent range reads for stored entries.

### Where missing behavior goes

1. **Reference.** A missing original symbol, callback or table is a source comparison problem. Record the pinned revision, image, loader, expected call and failing tick. Verify it against the supplied reference. Never add a guessed definition to decomp. Temporary machine bindings belong in the transition build.
2. **Importer.** Convert legacy records once into stable, namespaced identities and typed values. Track source hash, pack version, dependencies, units, coordinate basis, encoding and precision. Preserve raw metadata for lossless round trips. Keep sector offsets, palettes, field widths and address relocation out of public game state. Move remaining game-specific readers out of shared SDK paths as their callers migrate.
3. **Content.** Resolve one logical ID through base, DLC, ordered mods and loose overrides. Allow separate patches for art, collision, script, sound, text and UI. Report precedence and validation failures with the responsible pack and field. Build a complete candidate generation before replacing live resources at a tick boundary. Keep the prior generation usable on failure.
4. **Rules.** Apply prototype edits before freeze. Allow a typed Luau hook to modify a decision, then allow an entire system to take over its phase. Persist the provider ID and schema in saves. Test removing, restoring and upgrading it, including pending timers and references. Never grant two providers authority over the same state on a tick.
5. **Independence.** Prove the same area with a single replaced texture, one replaced formula, a new actor, a swapped battle system and a complete cooked pack. Remove the disc and legacy library, then run a separate game through the same host with no BOF3 assets or game module. Each case must cold boot, save, reopen and release its resources.

For each defect record the failing replay, owner, first divergent observation, regression test, fix and remaining limits. Run the gate and publish a focused commit and PR to the private repository. Record both remote branch tips and keep the original evidence under the ignored build directory.

## Delivery order

### Stage 0. Establish a repeatable reference

1. Fetch `main` and `enhanced` into an OpenBOF-owned Git cache. Compare the pin, changed symbols, hooks and image manifests. Use a private copy for matching builds and generators. Keep the upstream tree unchanged.
2. Run matching, native compilation, pinned C comparisons, the source-map tests and the normal build gate. The source index for this pin has 428 images, 19,359 symbols, 22,562 definitions, 47,509 edges and 92 mappings to surviving implementation and test files.
3. Build the Enhanced machine without its desktop application. Check the title overlay against the disc and compare a no-input run with a Start press. The [headless test](../../games/bof3/transition/boot.cpp) checks the two title paths. A separate local experiment reached the title overlay on vertical blank 633, matched the 4,404-byte payload and produced nonzero audio. At tick 1,613 idle stayed in title state 2 and Start reached 3. A third process replayed the opening of `dauna-exit-faithful` at normal disc speed with no recorded stub calls. It loaded Start at tick 1,328, Area 024 at 2,606, Boss 001 at 7,446, Magic 120 at 7,947 and Boss 004 at 12,238. The test locks these observed timings. Overlay installation does not establish battle outcomes or visual parity.

The historical baseline at `e408c3b` produced all 17 command checkpoints, with the wrong scene at tick 3,100. Use the New Game recording above for current evidence.

### Stage 1. Run the existing game in the client

| Order | Deliverable                                                                                                                                | Accept when                                                                                                                                                                               |
| ----- | ------------------------------------------------------------------------------------------------------------------------------------------ | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 1A    | Pin native game, runtime and provider as private build inputs. Reuse Enhanced's callback wrappers and platform bindings.                   | Reproduce the Stage 0 title experiment with no smoke stubs, no SDL dependency and no writes to the reference trees.                                                                       |
| 1B    | Validate the opt-in input and display path, unify the readers behind IDiscSource and close pixel differences before switching the default. | `openbof --disc` reaches logo, mural, title, New Game, Name Entry and Config on the reference input timeline. Idle and Start diverge on the expected tick. Skip and full movie both work. |
| 1C    | Route continuous PCM, map profile-local cards and restore checkpoints. Keep one owner of movie decoding.                                   | Match sample digests and playback positions. Round-trip a fresh save and return to the same scene without reusing process memory.                                                         |
| 1D    | Run the Act 1 route in the default client with no synthetic transitions.                                                                   | Verify SCENA00, first battle, return to field, train, world map and SCENA01 in sequence. Check dialogue, input gates, encounter order, reward, sound and the next controllable frame.     |
| 1E    | Extend to every chapter, menu, optional activity and ending.                                                                               | Play from boot through clear save, then reload. Complete missing routes. Record choices and branch coverage separately from chapter entry.                                                |

Keep the comparison executable independent of the client. Never shell out to it for gameplay. A route marked `require fast-cd-load` cannot establish vanilla timing. The 32 supplied routes include accelerated branches beyond Dauna. Extend the normal-speed save through Bunyan, Mt. Glaus, Nue Cave, McNeil Manor and the next scenario. Retain branch replays alongside an uninterrupted boot-to-final-boss victory run, then verify both endings, clear save and cold reload. Never concatenate checkpoint runs to claim a continuous playthrough. Exercise unscripted input, death, retry, cancellation and repeated loading as well as successful runs.

### Stage 2. Transfer ownership without changing behavior

For each row, record the old entry point and every writer, then move reads and writes to one instance. Run the old and new implementations in separate worlds on identical inputs. Compare before switching the owner. Remove the replaced code from the link and verify the inventory delta. A temporary pointer to a global in registry context still counts as a global.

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

Keep page and save identity independent of storage order. Use entity components for individual actors and battlers, registry context for world services, and explicit parameters for pure functions. The [EnTT registry and snapshot documentation](https://skypjack.github.io/entt/md_docs_2md_2entity.html) distinguishes an empty-registry restore from ID remapping. Persist semantic references for durable saves. Use snapshot restoration only when its registry and schema assumptions hold.

### Mod contracts to prove during each transfer

- Load all packs in dependency order across `data.luau`, `data-updates.luau` and `data-final-fixes.luau`. Validate cross-references, freeze, then start `control.luau`. Test two mods that patch the same field and one that overrides a different field. Preserve change provenance. This follows the [Factorio lifecycle](https://lua-api.factorio.com/latest/auxiliary/data-lifecycle.html). Record applied migration IDs per save and rerun the load test to detect duplicate application, following [Factorio migrations](https://lua-api.factorio.com/latest/auxiliary/migrations.html).
- Generate game-side descriptors from the pinned hook table. Map data access to frozen records, lifecycle events to typed notifications and synchronous decisions to [HookRegistry](../../sdk/modding/src/hook_registry.cpp). Preserve priority bands 100, 200, 300, 400 and 900. Test stable ties, CONTINUE, MODIFY, CANCEL, and read-only observers. Keep integer identity out of the generic floating-point rule bridge. Do not promise edits beyond a fixed-width field until its storage and all callers are migrated.
- Give world scripts and local actor scripts explicit scopes. Send cross-owner events at scheduling barriers, similar to [OpenMW's script interfaces](https://openmw.readthedocs.io/en/stable/reference/lua-scripting/overview.html). Keep decisions that affect the current instruction synchronous. Bound native callback work because [Luau interrupts](https://luau.org/sandbox/) cannot preempt a long native call. Test bad scripts, loop limits, unload and rollback. Keep the named strict Luau types, emitted definitions and sample packs in sync.
- Prove each asset first from the original disc or extracted tree, then from lossless interchange, edited output and finally a packaged `.pk4`. Resolve loose overrides before mod, DLC and base layers. Check provenance and fallback after removing each override. Verify PNG/WebP/KTX2 with Aseprite JSON and palettes, glTF extras, looped WAV/OGG, SF2/MIDI, WebM AV1/Opus and UTF-8 data. Preserve authored anchors, collision, loop points, timing and message IDs.
- Test values above every former limit with the classic cap pack disabled. Enable [vanilla_caps](../../games/bof3/packs/vanilla_caps/pack.toml) and repeat the reference route. Reject lossy export to an old format explicitly. Prove independent worlds with alternating ticks and different packs.

### Stage 3. Remove the transition

Remove the provider, slots, C wrappers, raw pointers and special build inputs. Keep the optional disc importer and test-only oracle. Run with only cooked packs, then with only the USA disc. Prove hot reload, two concurrent worlds, no shared writable game state, no fixed retail capacities, no leaked jobs or mappings, and sandbox independence. Revisit each of the 974 leaves before claiming **974/974 Unit/Decoder and 974/974 Interactive Playable**.

## Verification and release

For each replay save the disc identity, binary hashes, source pins, enabled packs, seed, timing flags, controller stream and frame numbers under an ignored build directory. Check state at the same tick before evaluating images. Compare like-sized 4:3 PNGs and listen to the corresponding audio. Use [verify_parity.py](../../tools/verify_parity.py) for paired captures and Enhanced's `tools/reference/lockstep.py` for reference traces. A runner exiting successfully is insufficient. Report the first divergent input, state field, pixel or audio block. Preserve missing screenshots and unsupported route directives as failures.

Run the [mandatory gate](../../AGENTS.md) before each integration commit. Inspect generated evidence and the final diff, verify isolation of all shared libraries, and push only passing changes to both requested branches. Update [the ledger](../REWRITE.md) only after real interactive execution, automated route and unit parity, direct visual inspection and retirement of the corresponding transitional state. Keep every failure visible until the same test passes.

The current comparison runner expands route input and screenshot anchors. It does not evaluate Enhanced’s separate `expect`, `digest` or `compare` assertions. Run those with Enhanced’s route tools. The pinned native generator also emits three conflicting Fairy Village macros for culture, job and music thresholds. Trace their table ownership and verify overrides before retiring those hooks.
