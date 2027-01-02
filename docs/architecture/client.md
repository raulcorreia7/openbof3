# The interactive client

## Start the campaign

Launch the client directly with your USA CUE file (alongside its BIN tracks) or extracted disc folder, or use [make run](../../README.md) with `DISC="/path/to/disc"`. Select **New Game** to enter Dauna Mine. The campaign keeps the default Linux profile at `~/.local/share/bof3`. Pass `--save-dir /path/to/profile` or `--profile /path/to/profile` to choose another profile.

The campaign writes memory cards to `saves/card1.mcr` and `saves/card2.mcr` inside the profile. Back up these files before experimenting with saves. Use `--mcr FILE` or `--load-save FILE.mcr` to replace the first card with a validated 128 KiB image on startup. Choose **Continue** to load a save. Restoring a host snapshot leaves profile cards in place. Headless runs without a profile keep card writes in memory.

```sh
build/linux-dev/bin/openbof --disc "/path/to/game.cue" --save-dir "$HOME/.local/share/openbof-saves" --widescreen on --preset balanced
```

| Flag                          | Values / effect                                                                  |
| ----------------------------- | -------------------------------------------------------------------------------- |
| `--disc PATH`                 | Retail disc image (`.cue`/`.bin`/`.iso`/`.img`) or extracted disc folder         |
| `--save-dir DIR`              | Keep saves and settings in `DIR` (alias: `--profile`)                            |
| `--renderer MODE`             | Graphics backend: `auto`, `vulkan`, `metal`, `d3d12`, or `software`              |
| `--widescreen MODE`           | Widescreen framing: `auto`, `on`, `off`, `4:3`, `16:10`, `16:9`, `21:9`, `32:9`  |
| `--preset MODE`               | Visual preset: `classic`, `balanced`, `hd2d`, `diorama`, or `handheld`           |
| `--difficulty MODE`           | Scaling curve: `off`, `classic`, `balanced`, `dynamic`, `challenge`, `overdrive` |
| `--dragon-tier N`             | World difficulty scaling level (`0`..`20`)                                       |
| `--fps N`                     | Target presentation frame rate (`30`..`1000`, alias: `--present-hz`)             |
| `--vsync MODE`                | Vertical sync: `adaptive` (default), `on`, or `off`                              |
| `--scale MODE`                | Output scaling: `fit` (default), `integer`, or `fill`                            |
| `--fullscreen` / `--windowed` | Start fullscreen or windowed                                                     |
| `--mute`                      | Mute all audio output (alias: `--mute-audio`)                                    |
| `--vanilla`                   | Force strict original-behavior deterministic mode                                |

Use `--diorama` to add detail to the current look. Use `--preset diorama` to select all the lighting and material defaults together.

**Display > Camera Lock** defaults to on. Boss and spell previews keep the original camera direction and scripted movement. Turn it off (`video.camera_lock = false`) to allow alternate framing in previews. Vanilla always keeps the original view.

With `--fps 120` or another target above 60, the campaign interpolates field geometry and character positions between game draws. Battle sprites and HUD elements keep their original animation timing. Vanilla, scripted captures and offscreen runs use the simulation frames directly.

Enable `video.precise_geometry` to retain fractional screen positions on verified 3D surfaces and use perspective-correct texture coordinates on desktop. A matching projection must exist for every corner of a polygon. If one fails, the entire polygon keeps its original coordinates. The setting preserves texture rectangles, palette indices and menu layout. Vanilla keeps the original pixel grid.

Developer flags (`--shader-dir`, `--trace-file`, `--frametime-log`, `--gpu-debug`, `--update-dir`, `--dev-mode`, `--editor`, `--rewind-frames`, `--ui-backend document`, `--ui-document`, `--provider`) are listed by `--help-all`. Passing `--ui-backend document` enables the `IOverlayHost` / `OverlayHost` VFS document loader with stylesheet resolution. For saved TOML profiles and one-line launching, use `openbof-launcher --config profile.toml --save-config` (or `--print-command` for dry-run inspection). For deterministic per-tick trace dumps, run `host_headless --pack <dir> --game <lib> --seed <n> --oracle-trace <path>`. CLI flags always win over quiet `BOF3_DISC` / `ENGINE_DISC` environment fallbacks.

## Move and interact

| Action                        | Keyboard                             | Gamepad                                            |
| ----------------------------- | ------------------------------------ | -------------------------------------------------- |
| Move                          | WASD or arrows                       | D-pad or left stick                                |
| Confirm                       | Enter, Space or Z                    | South                                              |
| Cancel                        | Escape in menus, Backspace or X      | East                                               |
| Dash in the field             | Hold either Shift                    | Hold the cancel button                             |
| Camp                          | I or C                               | West in the campaign, North in the direct module   |
| Field action                  | F or V                               | North in the campaign, West in the direct module   |
| Switch leader or previous tab | Q or Page Up                         | Left shoulder                                      |
| Orbit or next tab             | E or Page Down                       | Right shoulder or horizontal right stick for orbit |
| Left and right triggers       | 1 or [ and 2 or ]                    | Triggers above 25%                                 |
| Left and right stick clicks   | 3 and 4                              | L3 and R3                                          |
| Start and Select              | T or Numpad Enter and M or backslash | Start and Back                                     |

Use Start to skip the opening. Use the right stick to orbit without switching leaders. Left-click
activates a control and right-click goes back. Open **Controls** to swap the bottom and right
gamepad buttons. The client reads printed button labels from SDL.

Select **Classic emulator keys** in **Controls** to use arrows for movement, Z and X for confirm
and cancel, A and S for camp and field action, Q and W for the shoulders and P for Start.
Each preset has its own profile file, `input.toml` or `input.classic.toml`. To override just
Confirm, put `confirm = ["Z", "Space"]` under `[keyboard]`. A repeated key, duplicate control
or reserved host shortcut rejects the entire override.

## Output filters

Use `make run ARGS="--filter sharp"` or `make sandbox ARGS="--filter crt"`. The GPU compiles the selected filter for the final presentation pass. Choose `nearest` (default), `linear`, `sharp` (sharp bilinear), `cubic` (Catmull-Rom), `crt` (scanlines and mask) or `scale2x`. Filtering leaves game pixels, texture hashes, native captures and save data unchanged.

For offscreen scripts with sound, the producer waits when the audio queue fills. A two-second stall stops playback with an error. Muted runs bypass the device. Use `--mute-audio --pcm-out PATH` for a fast recording of a game that supplies a continuous stream. Live input never waits for the audio queue.

## Playback controls

| Action                                               | Shortcut                                        |
| ---------------------------------------------------- | ----------------------------------------------- |
| Open the host menu or go back                        | Escape, L3+R3 or hold Start+Back for one second |
| Open the shortcut wheel                              | G, then a direction and Confirm                 |
| Show controls                                        | F1 or Back+Start                                |
| Choose previous or next quick slot                   | F2 or F3                                        |
| Rewind with history enabled                          | F4                                              |
| Quick save or load                                   | F5 or F9                                        |
| Open the pocket guide                                | F6 or Back+North                                |
| Show frame metrics                                   | F8                                              |
| Open Mods or the developer workbench                 | F10 or Ctrl+F9                                  |
| Toggle fullscreen                                    | F11 or Alt+Enter                                |
| Save a PNG to the profile’s `screenshots/` directory | F12                                             |
| Pause or resume                                      | P in the modern preset, Pause in either preset  |
| Advance one tick and stay paused                     | Period                                          |
| Toggle turbo or change its speed                     | Tab or Shift+Tab                                |
| Hold for turbo                                       | 3 or L3                                         |
| Quit                                                 | Ctrl+Q or Alt+F4                                |

Quick saves use `quick-<slot>.obsv` in the active profile. Wait for a safe point in the game
if a snapshot is unavailable. Use the same game build to load a campaign snapshot.

Fast-forward defaults to 3×. Use `--fast-forward 2` or `--fast-forward 4` to change it. The host runs extra fixed ticks with continuous game audio muted. Source PCM recordings still include every tick. External cores, host movie playback and `--vanilla` disable acceleration. A campaign screenshot uses the native image. A vector scene uses the window dimensions.

## Reload while playing

Run `make dev-hot JOBS=4` with `BOF3_DISC` set. Add `HOT_GAME=game_modern` to work on the direct
module. The client watches the game source tree, shader directory, base pack and mounted mods.
Saving a C++ source file starts an incremental Ninja build of the game module in the background.

To watch an existing build, pass `--hot-reload` with `--shader-dir` and any loose packs or mods.
Add `--watch-game DIR` to build source changes in a Ninja build tree. Automatic reload stays
off for vanilla, recorded inputs and scripted replays.

| Action                                 | Shortcut                                        |
| -------------------------------------- | ----------------------------------------------- |
| Reload mods, UI, assets and shaders    | Ctrl+F6                                         |
| Reload the game module                 | Ctrl+F7                                         |
| Jump to a registered workbench station | Alt+1 through Alt+9 while the workbench is open |
| Toggle the developer console           | Grave or Ctrl+Shift+C                           |
| Open the profiler, inspector or editor | Ctrl+F10, Ctrl+F11 or Ctrl+F12                  |
| Restart the module in developer mode   | Ctrl+R                                          |

The overlay reports elapsed milliseconds. A markup or stylesheet change reloads the documents
and restores screen focus. The shader compiler follows the dependencies recorded by Slang.
An invalid shader leaves the previous pipeline active. The host checks a new game module's
exports and ABI in a separate library before handing over state. A failed restore returns
control to the previous module. Edit disc archives between runs.

## Configure modern rules and classic caps

With `BOF3_DISC` set, run these commands from the repository root. Repeat `--mod` for each selected pack. The client includes the sibling [base pack](../../games/bof3/packs/base/pack.toml) automatically. To use the [modern preset](../../games/bof3/packs/modern_preset/pack.toml), select its four rule packs together with the preset.

```sh
packs=games/bof3/packs
make run ARGS="--mod $packs/world_tier --mod $packs/true_hit_2rn --mod $packs/drop_pity --mod $packs/turn_regen --mod $packs/modern_preset"
```

You can also select [individual rules](../MODDING.md#built-in-packs). To restore classic limits, run `make run ARGS="--mod games/bof3/packs/vanilla_caps"`. [vanilla_caps](../../games/bof3/packs/vanilla_caps/pack.toml) conflicts with `world_tier` and `modern_preset`. Omit `vanilla_caps` to keep the default uncapped rules.

The loader reads the list from left to right, bringing each pack’s dependencies and any selected `load_after` predecessors forward. Within a data phase, the last write wins.

Press **Ctrl+F6** to reload the selected packs. [Disc archive edits](modding-and-assets.md#import-field-pack-edits) require a restart. For other validation errors, correct the pack and press Ctrl+F6 again. Play continues with the last working settings. Duplicate IDs, dependency errors and invalid records reject the selection. The campaign accepts menu labels, timing, encounter rates, escape bonuses, [progression limits](modding-and-assets.md#progression-limits), replacement textures and dialogue `locales/` layers. It also runs [control scripts](../MODDING.md#try-a-live-mod). It does not replace the pack list during a session. Use `--vanilla` to ignore the selection.

A campaign data mod can combine these records in `scripts/data.luau` or a `.zip` with the same files at its root. To change timing, use one `timing` record named `campaign` with at least one setting. Omitted values use the game defaults.

| Setting           | Default | Effect                                                                                     |
| ----------------- | ------: | ------------------------------------------------------------------------------------------ |
| `title_banner`    |     360 | Title updates from the end of the mural fade to the Start prompt                           |
| `title_prompt`    |     900 | Title updates before the idle demo begins to fade in                                       |
| `repeat_delay`    |      12 | Menu input polls before the first repeat                                                   |
| `repeat_interval` |       3 | Polls between subsequent repeats                                                           |
| `reward_duration` |      30 | Divisor used to calculate each victory payout step. Zero grants the remainder immediately. |

Use whole numbers up to 4,294,967,295. Only reward duration accepts zero. The title updates every other display tick. Press Start during the banner to show the prompt early. Press Start again when the prompt is open to select it.

Press Ctrl+F6 to apply an edit. A running title countdown finishes with its original duration. The next phase uses the new value. A held button completes its current countdown before using the new interval. The reward increment is calculated when a payout begins. A failed reload keeps the last working settings. With `--fluid`, directory changes also request a reload. Use `--vanilla` to ignore the pack completely.

## Open settings

Press **F10** or open settings from the developer workbench. Use the arrows, Enter and Escape
to navigate. The default theme uses indigo, brass and the original disc colors. Choose
**System > Accessibility > Neutral theme** for monochrome panels and cursor, or set
`neutral_theme = true` under `[ui]`. High contrast works with either palette.

Display starts with Camera Lock and Precise Geometry on. Smooth Edges applies FXAA to the scene and sprite contours. It starts off. Use `camera_lock`, `precise_geometry` and `post_aa_mode = "fxaa"` under `[video]` to set these by hand.

Closing settings saves changes in the profile’s `settings.toml`. Command-line overrides stay temporary. Editing a menu option keeps unrelated settings and automatic lighting presets. Saving can reformat valid TOML and remove comments. An invalid file stays untouched and changes then last for the current session.

The desktop client reads the bundled screens from `packs/base/ui` beside the `bin` directory. A mounted pack can override them. To test settings offscreen, send `mods 1` before navigating.

## Adjust random encounters

Mods can scale distance toward the next random battle by declaring an `encounter` prototype with `id = "pacing"` and `percent` set to a whole number from 0 to 400. The default is 100. At 50 the same movement counts for half as much. Zero suppresses random encounters. Scripted battles remain active.

## Change escape bonuses

Register a rule on `battle.escape` in your pack's `scripts/control.luau`. The [True Hit control script](../../games/bof3/packs/true_hit_2rn/scripts/control.luau) shows how to register a callback for a different battle rule, `battle.hit`. See the [gameplay rule bridge](modding-and-assets.md#gameplay-rule-bridge-gamesbof3systemscore) for the available pipelines.

## Recolour the title palette

The title artwork palette lives in `DEMO.EMI` slot 7 (`emi/bin/etc/demo.emi/7.bin`), loaded through [emi_bridge.cpp](../../games/bof3/bridge/ext/emi_bridge.cpp) and rendered by [video_bridge.cpp](../../games/bof3/bridge/video/video_bridge.cpp). To replace it, place a same-length modified palette binary at `emi/bin/etc/demo.emi/7.bin` inside a pack directory with a root `pack.toml`, then launch with `--mod`:

```sh
make run ARGS="--mod /path/to/your-title-pack"
```

Restart without the pack to restore the original art. See [EMI slot selection and reload rules](modding-and-assets.md#replace-emi-data-in-a-campaign).

## Replace textures

With `BOF3_DISC` set, select archives from one texture edition. Add one `--mod` per part. For example, run

```sh
make game
packs="/path/to/your/packs"
build/linux-release/bin/openbof --disc "$BOF3_DISC" --mod "$packs/faithful-title-01.zip" --mod "$packs/faithful-menus-01.zip"
```

A v1 texture ZIP archive has a root `mod.toml` with `api_version = 1`, `textures = true`, a name and an ID equal to the filename stem. Place RGB or RGBA PNGs under `media/render/<width>x<height>-<hash>.png`. Use the native dimensions in the key and exactly four times those dimensions in the image. The hash is 16 lowercase hex digits of FNV-1a64 over the native decoded RGBA bytes, including the palette choice and original mask bit. A raw, tightly packed 4× RGBA8 file with the same stem and `.rgba` extension wins over a PNG in the same pack.

A later pack wins for the same key. Missing keys retain the original pixels. Ctrl+F6 validates the selected files and replaces the cache on success. A world holds at most 1 GiB of encoded texture data with a 16 MiB per-file limit and a 64 MiB decoded cache. Allow space for both generations while reloading. Without a display archive the renderer filters each 4×4 block to one native texel.

### Use the 4x display profile

Select one display archive with `--mod "$packs/faithful-4x.zip"` alongside the texture parts, or use the catalog command above. The archive declares `profile = "profile.toml"` in its v1 manifest. The supported display profile uses schema 2 with `internal_res = 4`, `texture_scale = "4x"` and `texture_policy = "all"`.

The display stores sixteen shaded samples per replaced pixel. Texture coordinates, palette, masks, blending and flips follow the original draw commands. The game reads the original 15-bit framebuffer. Native coverage still controls silhouettes. Missing replacements repeat native pixels, and packed 24-bit movies stay at their original resolution. The launcher skips profiles with atmosphere settings, including Balanced and Radiant. Geometry precision, motion interpolation, lighting effects and brightmaps remain unsupported. The display surface adds 17 MiB per active session plus cache and output storage. To return to the native presentation, omit the display archive.

## Battle gauges and transformations

The battle HUD reads current and maximum HP together. On startup, a new combatant, a change of form or a change in maximum HP, both bars show that sample immediately. During ordinary damage, only the trailing bar eases down. The numeric HP and filled bar always show the current value. AP uses the same rules.

The campaign gives Ryu the transformed maximum HP on Accession and restores his saved human HP on reversion. The separate modern battle simulation scales current HP proportionally on Accession, then caps the remaining HP at the original maximum on reversion. The HUD follows the active simulation. In the modern projector a form change also starts a fresh pose, so the first frame uses the new body’s position.

## Change menu labels

The base pack defines battle commands in its [English](../../games/bof3/packs/base/i18n/en.toml) and [Japanese](../../games/bof3/packs/base/i18n/ja.toml) locale files. To change the English attack command, add this entry to `i18n/en.toml` in your pack. Keep the same table and key as the base pack.

```toml
version = 1
language = "en"

[ui.battle.cmd]
attack = "Strike"
```

## Disc sources

Both launch commands use `BOF3_DISC` unless you pass `DISC` for one run. Quote folders with spaces. You can also paste a shell-escaped path.

```sh
make run DISC="$HOME/Downloads/Breath of Fire III (USA)"
```

Make and the replay tool prefer an existing filename, then expand `~/` and remove backslashes before spaces and parentheses as needed. When running `openbof` directly, pass the shell-expanded path to `--disc`.

| Source passed to `DISC` or `--disc`         | What it loads                                                                                                                                            |
| ------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Extracted disc root or its `BIN/` directory | Use files under `BIN/` and `LOGO/` with `SYSTEM.CNF` and `SLUS_004.22` at the root. A complete directory wins even with broken or ambiguous image files. |
| Folder with both files and one valid image  | Read local files first. Fill missing entries from the image. Without both boot files, campaign playback checks loose files against the original catalog. |
| Folder containing images                    | Use a single CUE or a single recognized data image. A CUE and its own track count once. Select a file explicitly to resolve ambiguity.                   |
| CUE, BIN, ISO or IMG                        | Open the data track directly. Track 2 contains audio and cannot boot the game.                                                                           |

For a CHD, put [MAME’s `chdman`](https://docs.mamedev.org/tools/chdman.html#extractcd) on `PATH`, then run `make extract DISC="/path/to/game.chd"` and `make run DISC=build/disc/usa`. The extractor expands both tracks in a temporary directory, verifies them and removes the temporary files. Direct runtime loading requires a folder or an uncompressed image.

Use `make extract` with the original disc selected to obtain a verified tree. The [extractor](../../games/bof3/tools/disc_source.py) reads the same pinned manifest as the campaign, verifies the source and all extracted files, and publishes a complete directory under `build/disc/usa`. A rerun verifies the existing directory and stops on a mismatch. The Downloads copy, converted PC assets and player saves stay untouched. An ISO containing only 2,048-byte sectors cannot preserve the original XA audio and movie streams.

The [shared locator](../../games/bof3/assets/import/disc_location.cpp) checks sector layout and resolves CUE track names. The campaign keeps its original catalog and timing checks. The [native reader](../../games/bof3/assets/import/disc_source.cpp) serves positional reads through the VFS and keeps an image open across path replacements. It restores the missing sector numbers from the [executable file table](../../games/bof3/assets/import/disc_layout.hpp). Sort the subfiles by uppercase ISO name, then append the two boot records. Lowercase sorting puts `BMAG_XA` before `BMAGIC`, which shifts the slots. The music, movie and XA lookups need these sectors even for loose files.

Strict paired playback accepts the CUE or a folder with one CUE. It verifies both track hashes and runs the unmodified image explicitly. The standalone simulation host accepts packs. An external core handles its own disc formats.

## Browser preview sessions

A same-origin parent can ask the [embed bridge](../../web/embed.ts) to run a paused script.
Send the request to the frame's exact origin and match the response to both the frame and the
request ID. This example holds one button for six ticks, releases it for twelve and reads status.

```json
{
  "type": "bof3:preview",
  "payload": {
    "requestId": "example-1",
    "paused": true,
    "preset": "enhanced",
    "aspect": "16:9",
    "steps": [{ "input": 16, "ticks": 6 }, { "ticks": 12 }, { "command": "status" }]
  }
}
```

The [web host](../../hosts/web/main.cpp) accepts a request ID of 1 to 128 bytes and 1 to 512
steps. Each step either holds an unsigned 32-bit input mask for a positive number of ticks or
issues a single command of up to 1,024 bytes. The entire script may use up to 7,200 ticks and
64 commands. Each run starts a fresh session. Check `ok`, `fallback` and the zero-based
`failedStep` when present. A successful fallback run uses the built-in scene. For mounted
previews, require a successful disc mount with `mounted: 1` and `fallback: false`.

Request `vanilla` for the native 4:3 view with local lighting off, or `enhanced` for the lit
mesh path. `hd2d` is a browser alias for `enhanced`. Supported aspects are `4:3`, `16:10`,
`16:9`, `21:9`, `32:9` and `auto`. A desktop-only preset such as `balanced` can return an
enhanced preview with `presetApplied: false`. Check `aspectApplied` independently. Read
`preset`, `aspect`, `contentX`, `contentY`, `contentWidth` and `contentHeight` for the actual
view. Compare `local_lights_submitted` and `local_lights_active` against `local_light_limit`.
A light can be active without changing a quantized pixel.

The standalone browser player remembers the preset, enhanced aspect and visual effects in local storage when available. Embedded previews use their own settings.

When quick slots are enabled, F5 saves the current scene and F9 restores it. Wait for the
saved message before closing the tab. It appears once IndexedDB confirms the write. If the
browser reports a session-only copy, use Export saves before leaving. Local disc play
disables quick slots.

Browser previews and live settings accept the boolean options `geometryPrecision`,
`textureFilter`, `sceneLighting`, `localLights`, `lightShadows` and `waterEffects`. All default to
enabled in enhanced mode. Vanilla disables all six. Disabling local lights disables their
screen-space shadows. Geometry precision uses the same verified projections as desktop.
Browser textures retain affine interpolation. Automatic aspect fits a 4:3 view inside a
portrait canvas. Live playback reports the last sampled `digest_tick` alongside the digest.
Use a paused preview for an exact end-of-script digest.

Live disc play requires a separate explicit opt-in. Exit live play before replaying a paused
script. Unloading the disc terminates its worker. Live input and the disc stay local.

## Runtime boundaries

The [client host](../../hosts/client/main.cpp) owns the SDL window, renderer, media, dynamic adapter and outer simulation world. The [bridge](../../engine/sim/host_bridge.hpp) holds an opaque content package, inputs, frame submissions, counters and reload state. The [import adapter](../../games/bof3/assets/import/content.cpp) publishes the package after loading succeeds. Only the game and adapter include the [game content schema](../../games/bof3/assets/schema/content.hpp). They must share a compatible compiler, runtime and headers. The adapter stays loaded until its media and content objects have been released.

[GameHost](../../engine/sim/module/game_host.cpp) loads [game.so](../../games/bof3/bridge/host/game_module.cpp), which wraps the native BOF3 decomp host in [decomp_module_host.cpp](../../games/bof3/bridge/host/decomp_module_host.cpp). Use distinct save profiles when running separate worlds. The [bridge runtime tests](../../games/bof3/bridge/tests/bridge_runtime_test.cpp) and [runtime rules tests](../../games/bof3/tests/field_rules_test.cpp) verify module lifecycle, snapshot fingerprinting, video decoding, and gameplay contracts. The host drains queued PCM samples, audio commands, and UI state across the C ABI tables. A paused or repeated presentation can refit the last image to the viewport without writing pixels or advancing time.

The default renderer uses SDL_GPU. Headless builds use the null backend. Mode, input, and session timing remain independent of GPU selection. Use `--size 960x720` to change the initial viewport.

### Cooked assets and UI backends

Use a local USA disc to [cook an asset archive](modding-and-assets.md#native-pack-cooking-pipeline) and mount it alongside the disc.

```sh
build/linux-dev/bin/openbof --disc "$BOF3_DISC" --cook-pack build/assets.zip
build/linux-dev/bin/openbof --disc "$BOF3_DISC" --pack build/assets.zip
```

Both hosts mount packs in the virtual filesystem. The [campaign module](../../games/bof3/bridge/host/decomp_module_host.cpp) still reads the executable and source files from a mounted disc. A cooked archive alone cannot start the campaign. The headless host can check pack mounting without loading a game module. Use `build/linux-dev/bin/host_headless --pack build/assets.zip --ticks 1` for that check.

The campaign and direct authoring modules request document screens through `ENGINE_GAME_MODULE_FLAG_DOCUMENT_UI`. The campaign projects supported panels and glyphs from the displayed game page. Unhandled cells, missing disc atlases and unsupported layouts keep their original draws in the separate UI pass. For local disc launches without an explicit pack, mod or UI document, the desktop host reads installed documents from `packs/base/ui` at the lowest mount priority. This mount excludes scripts and gameplay rules.

Select `--ui-backend overlay`, `--ui-backend document` or `--ui-document PATH` to override the module default. Vanilla and the classic preset keep document screens disabled. Use `--editor` for the in-engine workspace.

### HDR and companion brightmap status

Currently implemented in code:

- `rhi::TextureFormat::RGB10A2Unorm`, `rhi::SwapchainComposition`, `rhi::PresentMode`, `rhi::Device::SupportsSwapchainComposition`, `rhi::Device::ConfigureSwapchain` (with `SDR` and `VSync` fallback), and `rhi::Device::GetSwapchainComposition` in [`rhi.hpp`](../../engine/rhi/rhi.hpp), wired to SDL3 in [`swapchain.cpp`](../../engine/rhi/sdl_gpu/swapchain.cpp) and [`resources.cpp`](../../engine/rhi/sdl_gpu/resources.cpp), alongside `SwapchainFormat` and `AcquireSwapchainTexture` without leaking SDL headers into public interfaces.
- `client::TonemapOperator`, `client::TonemapParams`, `client::AgxTonemap`, `client::Aces20Tonemap`, and `client::ApplyTonemap` in [`frame_graph.hpp`](../../engine/client/render/frame_graph.hpp) for non-finite-safe SDR and extended-linear HDR tone mapping.
- Live GPU `RGBA16Float` HDR scene passes (`scene_hd*.frag`), half-res bloom extract and blur (`hd2d_bloom_extract.frag`, `hd2d_bloom_blur.frag`), AgX/ACES/Neutral composite (`hd2d_composite.frag`), and the `ui_overlay` pass in [`renderer_draw_post.cpp`](../../engine/client/render/renderer_draw_post.cpp). Strict `--vanilla` runs and STR movie playback bypass HDR post-processing and stay on the 1-pass path.

Planned / target (not yet wired in runtime presentation):

- Physical HDR monitor calibration and replacement-texture brightmap pack authoring.

## Offscreen verification

The client accepts an input, tick count and optional PNG path per stdin line in offscreen mode and emits a `FRAME` record. Offscreen Vulkan readback and dummy audio cannot verify physical display presentation, speakers or controller hardware.
