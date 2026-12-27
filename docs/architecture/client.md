# The interactive client

## Start the campaign

Launch the client directly with your USA CUE file (alongside its BIN tracks) or extracted disc folder, or use [make run](../../README.md) with `DISC="/path/to/disc"`. Select **New Game** to enter Dauna Mine. The campaign keeps the default Linux profile at `~/.local/share/libbof3_game`. Pass `--save-dir /path/to/saves` (alias: `--profile`) for a separate pair of cards, and back up the directory before experimenting with saves.

```sh
build/linux-dev/bin/openbof --disc "/path/to/game.cue" --save-dir "$HOME/.local/share/openbof-saves" --widescreen on --preset balanced
```

| Flag                          | Values / effect                                                                  |
| ----------------------------- | -------------------------------------------------------------------------------- |
| `--disc PATH`                 | Retail disc image (`.cue`/`.bin`/`.iso`/`.img`) or extracted disc folder         |
| `--save-dir DIR`              | Keep saves and settings in `DIR` (alias: `--profile`)                            |
| `--renderer MODE`             | Graphics backend: `auto`, `vulkan`, `metal`, `d3d12`, or `software`              |
| `--widescreen MODE`           | Widescreen framing: `auto`, `on`, `off`, `4:3`, `16:10`, `16:9`, `21:9`, `32:9`  |
| `--preset MODE`               | Visual preset: `classic`, `balanced`, `hd2d`, or `handheld`                      |
| `--difficulty MODE`           | Scaling curve: `off`, `classic`, `balanced`, `dynamic`, `challenge`, `overdrive` |
| `--dragon-tier N`             | Dragon Tier world scaling level (`0`..`20`)                                      |
| `--fps N`                     | Target presentation frame rate (`30`..`1000`, alias: `--present-hz`)             |
| `--vsync MODE`                | Vertical sync: `adaptive` (default), `on`, or `off`                              |
| `--scale MODE`                | Output scaling: `fit` (default), `integer`, or `fill`                            |
| `--fullscreen` / `--windowed` | Start fullscreen or windowed                                                     |
| `--mute`                      | Mute all audio output (alias: `--mute-audio`)                                    |
| `--vanilla`                   | Force strict vanilla deterministic mode                                          |

Developer flags (`--shader-dir`, `--trace-file`, `--frametime-log`, `--gpu-debug`, `--update-dir`, `--dev-mode`, `--editor`, `--rewind-frames`, `--ui-backend rml`, `--ui-rml`, `--provider`) are listed by `--help-all`. Passing `--ui-backend rml` enables the VFS-backed RmlUi overlay loader (`ui/screens/field_hud.rml` with stylesheet resolution). For saved TOML profiles and one-line launching, use `openbof-launcher --config profile.toml --save-config` (or `--print-command` for dry-run inspection). For deterministic per-tick oracle dumps, run `host_headless --pack <dir> --game <lib> --seed <n> --oracle-trace <path>`. CLI flags always win over quiet `BOF3_DISC` / `ENGINE_DISC` environment fallbacks.

| Control           | Keyboard                         | Controller                          |
| ----------------- | -------------------------------- | ----------------------------------- |
| Move              | Arrows                           | D-pad or left stick                 |
| Confirm / Cancel  | Z or Space / X                   | South / East                        |
| Square / Triangle | A or H / S or B                  | West / North                        |
| Start / Select    | Enter, M or Tab / Backspace or R | Start / Back                        |
| L1 / R1           | Q / W or E                       | Shoulders or horizontal right stick |
| L2 / R2           | 1 or F / 2 or L                  | Triggers                            |
| L3 / R3           | 3 / 4                            | Stick clicks                        |

A profile's `input.toml` overrides the game defaults. For example, put `confirm = ["Z", "Space"]` under `[keyboard]`. A duplicate TOML key invalidates the override. A Start press skips the opening. Confirm leaves it running.

Use `make run` to play through Dauna Mine.

## Output filters

Use `make run ARGS="--filter sharp"` or `make sandbox ARGS="--filter crt"`. The GPU compiles the selected filter for the final presentation pass. Choose `nearest` (default), `linear`, `sharp` (sharp bilinear), `cubic` (Catmull-Rom), `crt` (scanlines and mask) or `scale2x`. Filtering leaves game pixels, texture hashes, native captures and save data unchanged.

For offscreen scripts with sound, the producer waits when the audio queue fills. A two-second stall stops playback with an error. Muted runs bypass the device. Use `--mute-audio --pcm-out PATH` for a fast recording of a game that supplies a continuous stream. Live input never waits for the audio queue.

## Playback controls

| Action                                                        | Key        | Profile binding |
| ------------------------------------------------------------- | ---------- | --------------- |
| Pause or resume                                               | P          | `pause`         |
| Advance one tick and stay paused                              | Period     | `frame_step`    |
| Fast-forward while held                                       | Left Shift | `fast_forward`  |
| Save PNG under the current profile’s `screenshots/` directory | F12        | `screenshot`    |

Fast-forward defaults to 3×. Use `--fast-forward 2` or `--fast-forward 4` to change it. The host runs extra fixed ticks with continuous game audio muted. Source PCM recordings still include every tick. External cores, host movie playback and `--vanilla` disable acceleration. A campaign screenshot uses the native image. A vector scene uses the window dimensions.

## Change menu and reward timing

With `BOF3_DISC` set, start the campaign from the repository root.

```sh
make run ARGS="--mod games/bof3/packs/quick_menus"
```

Repeat `--mod` for each directory or archive. The loader reads the list from left to right, bringing each pack’s dependencies and any selected `load_after` predecessors forward. Within a data phase, the last write wins.

Try the three packs below. [Quick menus plus](../../games/bof3/packs/quick_menus_plus/pack.toml) depends on Quick menus. It shortens the initial repeat delay to four polls and changes the Config button to **Done**. Menu labels loads last and changes the button to **Exit**. Move Menu labels to the front to see **Done**.

```sh
make run ARGS="--mod games/bof3/packs/quick_menus --mod games/bof3/packs/quick_menus_plus --mod games/bof3/packs/menu_labels"
```

Press **F6** to reload the selected packs. [Disc archive edits](modding-and-assets.md#import-field-pack-edits) require a restart. For other validation errors, correct the pack and press F6 again. Play continues with the last working settings. Duplicate IDs, dependency errors and invalid records reject the selection. The campaign accepts menu labels, timing, encounter rates, escape bonuses, [progression limits](modding-and-assets.md#progression-limits), replacement textures and opt-in [dialogue preview packs](../MODDING.md#try-a-dialogue-preview-pack). It also runs [control scripts](../MODDING.md#try-a-live-mod) and merges dialogue `locales/` layers. It does not replace the pack list during a session. Use `--vanilla` to ignore the selection.

Copy [Quick menus](../../games/bof3/packs/quick_menus/pack.toml) to a directory of your own. Edit [scripts/data.luau](../../games/bof3/packs/quick_menus/scripts/data.luau) and pass that directory to `--mod`. A `.zip` with the same files at its root also works. A campaign data mod can combine these records. To change timing, use one `timing` record named `campaign` with at least one setting. Omitted values use the game defaults.

| Setting           | Default | Quick menus | Effect                                                                                     |
| ----------------- | ------: | ----------: | ------------------------------------------------------------------------------------------ |
| `title_banner`    |     360 |         360 | Title updates from the end of the mural fade to the Start prompt                           |
| `title_prompt`    |     900 |         900 | Title updates before the idle demo begins to fade in                                       |
| `repeat_delay`    |      12 |           6 | Menu input polls before the first repeat                                                   |
| `repeat_interval` |       3 |           2 | Polls between subsequent repeats                                                           |
| `reward_duration` |      30 |           0 | Divisor used to calculate each victory payout step. Zero grants the remainder immediately. |

Use whole numbers up to 4,294,967,295. Only reward duration accepts zero. The title updates every other display tick. Press Start during the banner to show the prompt early. Press Start again when the prompt is open to select it.

Press F6 to apply an edit. A running title countdown finishes with its original duration. The next phase uses the new value. A held button completes its current countdown before using the new interval. The reward increment is calculated when a payout begins. A failed reload keeps the last working settings. With `--fluid`, directory changes also request a reload. Use `--vanilla` to ignore the pack completely.

## Open the mod menu

Press **F10** (`mods` in an input profile or offscreen command) to open the menu when a selected pack has controls. Simulation ticks pause while it is open. Up and Down move between rows. Start or Confirm opens a submenu, invokes an action or enters edit mode. Left and Right adjust a draft. Press Start or Confirm again to apply it. Cancel discards the draft, backs out one page or closes the menu. F6 closes the menu and reloads the selection. F5 remains bound to quick save.

The [working example](../MODDING.md#try-a-live-mod) shows how the client handles settings, mod saves and invalid profiles.

## Adjust random encounters

Run `make run ARGS="--mod games/bof3/packs/fast_start --mod games/bof3/packs/reduced_encounters"` to try the [three-stage pack](../../games/bof3/packs/fast_start/README.md) with a lower encounter rate. The [encounter rule](../../games/bof3/packs/reduced_encounters/scripts/data.luau) scales distance toward the next random battle. Set `encounter/pacing.percent` to a whole number from 0 to 400. The default is 100. At 50 the same movement counts for half as much. Zero suppresses random encounters. Scripted battles remain active.

## Change escape bonuses

Run `make run ARGS="--mod games/bof3/packs/escape_rule"`. The [example](../../games/bof3/packs/escape_rule/scripts/data.luau) evaluates a strict Luau function during loading. It publishes four whole numbers from 0 to 64 as `combat_formula/escape`. The battle code adds the matching bonus to the agility result. Only attempt 2 selects the second-attempt branch. Low HP selects the matching low-HP value. The original rule applies when the record is absent. Each world keeps its own values.

## Recolour the title palette

With `BOF3_DISC` set, generate the [sample pack](../../games/bof3/render/ui/title_overlay.cpp) from your own USA disc. Choose a new output directory. The tool checks the original archive digest and leaves the extracted files alone.

```sh
make extract
python3 games/bof3/tools/title_palette.py build/disc/usa/BIN/ETC/DEMO.EMI --out build/title-swap
make run ARGS="--mod build/title-swap"
```

The title art swaps red and blue. Green, transparency and the original blending flags stay intact. Restart without the pack to restore the original art. See [EMI slot selection and reload rules](modding-and-assets.md#replace-emi-data-in-a-campaign).

## Replace textures

With `BOF3_DISC` set, select archives from one texture edition. Add one `--mod` per part. For example, run

```sh
make game
packs="/path/to/your/packs"
build/linux-release/bin/openbof --disc "$BOF3_DISC" --mod "$packs/faithful-title-01.zip" --mod "$packs/faithful-menus-01.zip"
```

For a complete edition, use the [catalog launcher](../../games/bof3/tools/edition.py). It verifies sizes, SHA-256 digests, manifests and texture keys. Pass the catalog alone for verification. The default loads only the textures. Add `--profile` **before the catalog** to include the edition’s display archive and render replacement detail at 4×. The client’s own `--profile DIR` argument still selects a save directory.

```sh
python3 games/bof3/tools/edition.py --profile "$packs/catalog.json" build/linux-release/bin/openbof --disc "$BOF3_DISC"
```

A v1 texture ZIP archive has a root `mod.toml` with `api_version = 1`, `textures = true`, a name and an ID equal to the filename stem. Place RGB or RGBA PNGs under `media/render/<width>x<height>-<hash>.png`. Use the native dimensions in the key and exactly four times those dimensions in the image. The hash is 16 lowercase hex digits of FNV-1a64 over the native decoded RGBA bytes, including the palette choice and original mask bit. A raw, tightly packed 4× RGBA8 file with the same stem and `.rgba` extension wins over a PNG in the same pack.

A later pack wins for the same key. Missing keys retain the original pixels. F6 validates the selected files and replaces the cache on success. A world holds at most 1 GiB of encoded texture data with a 16 MiB per-file limit and a 64 MiB decoded cache. Allow space for both generations while reloading. Without a display archive the renderer filters each 4×4 block to one native texel.

### Use the 4x display profile

Select one display archive with `--mod "$packs/faithful-4x.zip"` alongside the texture parts, or use the catalog command above. The archive declares `profile = "profile.toml"` in its v1 manifest. The supported display profile uses schema 2 with `internal_res = 4`, `texture_scale = "4x"` and `texture_policy = "all"`.

The display stores sixteen shaded samples per replaced pixel. Texture coordinates, palette, masks, blending and flips follow the original draw commands. The game reads the original 15-bit framebuffer. Native coverage still controls silhouettes. Missing replacements repeat native pixels, and packed 24-bit movies stay at their original resolution. The launcher skips profiles with atmosphere settings, including Balanced and Radiant. Geometry precision, motion interpolation, lighting effects and brightmaps remain unsupported. The display surface adds 17 MiB per active session plus cache and output storage. To return to the native presentation, omit the display archive.

## Change menu labels

Run `make run ARGS="--mod games/bof3/packs/menu_labels"` with `BOF3_DISC` set. Start a new game and go to Config. The left button says **Exit**. The sample also replaces **Drop** with **Toss** and the inventory heading **ITEM** with **PACK**. Equipment still uses **ITEM**.

Copy the [sample pack](../../games/bof3/packs/menu_labels/pack.toml) and edit [data/labels.toml](../../games/bof3/packs/menu_labels/data/labels.toml). To try another caption, change the existing entry and press F6.

```toml
[[menu_label]]
id = "command.quit"
text = "Back"
```

Join the group and name with a dot. Names are case sensitive.

| Group                    | Names                                                                                                                                                 | Characters |
| ------------------------ | ----------------------------------------------------------------------------------------------------------------------------------------------------- | ---------: |
| `command`                | use, sort, drop, equip, option, ability, buy, sell, change, read, vital, quit, formation, button, init, note, fast, pool, ally, gene, type, look, end |        1-4 |
| `inventory`, `equipment` | item, weapon, armor, option, vital                                                                                                                    |       1-10 |
| `ability`                | heal, assist, attack, skill                                                                                                                           |       1-10 |

The classic windows fit ASCII letters, digits and spaces. Include at least one letter or digit. Declare each ID once per category in a TOML file. Use `[[override]]` for an intentional patch. The SDK also accepts the same fields through `data.extend` in a strict Luau data script. Failed reloads keep the last valid settings. Removing a label from a valid pack restores its original text. Launch with `--vanilla` to ignore the whole pack.

## Disc sources

Both launch commands use `BOF3_DISC` unless you pass `DISC` for one run. Quote folders with spaces. You can also paste a shell-escaped path.

```sh
make run DISC="$HOME/Downloads/Breath of Fire III (USA)"
```

Make and the replay tool prefer an existing filename, then expand `~/` and remove backslashes before spaces and parentheses as needed. When running `openbof` directly, pass the shell-expanded path to `--disc`.

| Source passed to `DISC` or `--disc`         | What it loads                                                                                                                                            |
| ------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Extracted disc root or its `BIN/` directory | Use files under `BIN/` and `LOGO/` with `SYSTEM.CNF` and `SLUS_004.22` at the root. A complete tree wins even with broken or ambiguous image files.      |
| Folder with both files and one valid image  | Read local files first. Fill missing entries from the image. Without both boot files, campaign playback checks loose files against the original catalog. |
| Folder containing images                    | Use a single CUE or a single recognized data image. A CUE and its own track count once. Select a file explicitly to resolve ambiguity.                   |
| CUE, BIN, ISO or IMG                        | Open the data track directly. Track 2 contains audio and cannot boot the game.                                                                           |

For a CHD, put [MAME’s `chdman`](https://docs.mamedev.org/tools/chdman.html#extractcd) on `PATH`, then run `make extract DISC="/path/to/game.chd"` and `make run DISC=build/disc/usa`. The extractor expands both tracks in a temporary directory, verifies them and removes the temporary files. Direct runtime loading requires a folder or an uncompressed image.

Use `make extract` with the original disc selected to obtain a verified tree. The [extractor](../../games/bof3/tools/disc_source.py) reads the same pinned manifest as the campaign, verifies the source and all extracted files, and publishes a complete directory under `build/disc/usa`. A rerun verifies the existing directory and stops on a mismatch. The Downloads copy, converted PC assets and player saves stay untouched. An ISO containing only 2,048-byte sectors cannot preserve the original XA audio and movie streams.

The [shared locator](../../games/bof3/assets/import/disc_location.cpp) checks sector layout and resolves CUE track names. The campaign keeps its original catalog and timing checks. The [native reader](../../games/bof3/assets/import/disc_source.cpp) serves positional reads through the VFS and keeps an image open across path replacements. It restores the missing sector numbers from the [executable file table](../../games/bof3/assets/import/disc_layout.hpp). Sort the subfiles by uppercase ISO name, then append the two boot records. Lowercase sorting puts `BMAG_XA` before `BMAGIC`, which shifts the slots. The music, movie and XA lookups need these sectors even for loose files.

Strict paired playback accepts the CUE or a folder with one CUE. It verifies both track hashes and runs the unmodified image explicitly. The standalone simulation host accepts packs. An external core handles its own disc formats.

## Runtime boundaries

The [client host](../../hosts/client/main.cpp) owns the SDL window, renderer, media, dynamic adapter and outer simulation world. The [bridge](../../engine/sim/host_bridge.hpp) holds an opaque content package, inputs, frame submissions, counters and reload state. The [import adapter](../../games/bof3/assets/import/content.cpp) publishes the package after loading succeeds. Only the game and adapter include the [game content schema](../../games/bof3/assets/schema/content.hpp). They must share a compatible compiler, runtime and headers. The adapter stays loaded until its media and content objects have been released.

[GameHost](../../engine/sim/module/game_host.cpp) loads [game.so](../../games/bof3/render/scene/game_module.cpp), which wraps the single-world BOF3 runtime in [shell/scene_host.cpp](../../games/bof3/render/scene/scene_host.cpp). Use distinct save profiles when running two worlds. The [shell test suite](../../games/bof3/render/tests/shell_test.cpp) and [runtime rules tests](../../games/bof3/tests/field_triggers_test.cpp) verify multi-world isolation, module lifecycle, and gameplay contracts. The host drains queued PCM samples, audio commands, and UI state across the flat C ABI sub-tables. A paused or repeated presentation can refit the last image to the viewport without writing pixels or advancing time.

The default renderer uses SDL_GPU. Headless builds use the null backend. Mode, input, and session timing remain independent of GPU selection. Use `--size 960x720` to change the initial viewport.

### Cooked campaign packs and UI backends

Cook a standalone `.zip` archive from a user-supplied USA disc with `engine_cook_pack` ([`cook_disc.cpp`](../../games/bof3/assets/import/cook_disc.cpp)) and verify its manifest and checksums with [`openbof_cook.py`](../../tools/cook/openbof_cook.py):

```sh
build/linux-dev/bin/openbof --disc "$BOF3_DISC" --cook-pack build/bof3_campaign.zip
python3 -B tools/cook/openbof_cook.py verify build/bof3_campaign.zip
```

Boot the cooked archive directly without `bof3_importer.so` in either host. [`shell_content.cpp`](../../games/bof3/render/scene/shell_content.cpp) hydrates [`cooked_content.hpp`](../../games/bof3/assets/schema/cooked_content.hpp) chunks over `AsyncVFS`:

```sh
build/linux-dev/bin/openbof --pack build/bof3_campaign.zip
build/linux-dev/bin/host_headless --pack build/bof3_campaign.zip --game build/linux-dev/lib/game.so --ticks 60
```

Presentation uses the native renderer overlay path by default, with optional RmlUi HUD documents (`--ui-backend rml` or `--ui-rml PATH`) and the in-engine editor workspace (`--editor`).

### HDR and companion brightmap status

Currently implemented in code:

- `rhi::TextureFormat::RGB10A2Unorm`, `rhi::SwapchainComposition`, `rhi::PresentMode`, `rhi::Device::supports_swapchain_composition`, `rhi::Device::configure_swapchain` (with `SDR` and `VSync` fallback), and `rhi::Device::swapchain_composition` in [`rhi.hpp`](../../engine/rhi/rhi.hpp), wired to SDL3 in [`swapchain.cpp`](../../engine/rhi/sdl_gpu/swapchain.cpp) and [`resources.cpp`](../../engine/rhi/sdl_gpu/resources.cpp), alongside `swapchain_format` and `acquire_swapchain_texture` without leaking SDL headers into public interfaces.
- `client::TonemapOperator`, `client::TonemapParams`, `client::AgxTonemap`, `client::Aces20Tonemap`, and `client::ApplyTonemap` in [`frame_graph.hpp`](../../engine/client/render/frame_graph.hpp) for non-finite-safe SDR and extended-linear HDR tone mapping.
- Live GPU `RGBA16Float` HDR scene passes (`scene_hd*.frag`), half-res bloom extract and blur (`hd2d_bloom_extract.frag`, `hd2d_bloom_blur.frag`), AgX/ACES/Neutral composite (`hd2d_composite.frag`), and the `ui_overlay` pass in [`renderer_draw.cpp`](../../engine/client/render/renderer_draw.cpp). Strict `--vanilla` runs and STR movie playback bypass HDR post-processing and stay on the 1-pass path.

Planned / target (not yet wired in runtime presentation):

- Physical HDR monitor calibration and replacement-texture brightmap pack authoring.

## Reproduce the evidence

To stop the Save and Load route at the first Yraall capture, run `python3 games/bof3/tools/replay.py save-and-load --through yraall --capture-only` with `BOF3_DISC` set and both hosts built. This keeps the original commands through tick 48,500. Partial evidence compares both current runs and omits the full recording’s end-of-route card and audio expectations.

Check all bundled recordings without starting either game. To review an existing run, pass one or more explicit evidence files. Both commands work offline.

```sh
python3 -B games/bof3/tools/replay.py --preflight
python3 -B games/bof3/tools/replay.py --audit path/to/evidence.json
```

For custom recordings, put the original `.replay` path before `--audit`. Keep the entire run directory. Review reads both trials, compares the original PNGs at the specified ticks, checks card hashes and rechecks the stereo samples. A single trial cannot pass this review. A passing result describes the recorded build. It cannot certify another build, physical output or interactive coverage.

Run `python3 -B games/bof3/tools/replay.py new-game --reference-bin /path/to/reference` with `BOF3_DISC` set to record a fresh opening. The real-disc client suite runs with `make test PRESET=linux-dev JOBS=4`.

The client accepts an input, tick count and optional PNG path per stdin line in offscreen mode and emits a `FRAME` record. Offscreen Vulkan readback and dummy audio cannot verify physical display presentation, speakers or controller hardware.
