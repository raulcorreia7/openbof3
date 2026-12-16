# The interactive client

## Start the campaign

Run [make run](../../README.md) with the USA CUE file and its BIN tracks together. Select **New Game** to enter Dauna Mine. The campaign keeps the existing Linux profile at `~/.local/share/libbof3_game`. Use `ARGS="--profile /path/to/profile"` for a separate pair of cards. Back up the entire profile before experimenting with saves.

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

Use `make run` to play through Dauna Mine. The `make run-legacy` comparison stops at the mine camera and uses WASD, Enter to confirm and Tab for Start. See [disc playback](compatibility.md) for the independent external core option.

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

Press **F6** to reload the entire selection. If validation fails, correct the pack and press F6 again. Play continues with the last working settings. Duplicate IDs, dependency errors and invalid records reject the selection. The campaign accepts only menu labels and timing data. It rejects control scripts, locale files and pack replacements. Use `--vanilla` to ignore the selection.

Copy [Quick menus](../../games/bof3/packs/quick_menus/pack.toml) to a directory of your own. Edit [scripts/data.luau](../../games/bof3/packs/quick_menus/scripts/data.luau) and pass that directory to `--mod`. A `.pk4` with the same files at its root also works. A campaign data mod can supply timing, menu labels or both. To change timing, use one `timing` record named `campaign` with at least one setting. Omitted values use the game defaults.

| Setting           | Default | Quick menus | Effect                                                                                     |
| ----------------- | ------: | ----------: | ------------------------------------------------------------------------------------------ |
| `title_banner`    |     360 |         360 | Title updates from the end of the mural fade to the Start prompt                           |
| `title_prompt`    |     900 |         900 | Title updates before the idle demo begins to fade in                                       |
| `repeat_delay`    |      12 |           6 | Menu input polls before the first repeat                                                   |
| `repeat_interval` |       3 |           2 | Polls between subsequent repeats                                                           |
| `reward_duration` |      30 |           0 | Divisor used to calculate each victory payout step. Zero grants the remainder immediately. |

Use whole numbers up to 4,294,967,295. Only reward duration accepts zero. The title updates every other display tick. Press Start during the banner to show the prompt early. Press Start again when the prompt is open to select it.

Press F6 to apply an edit. A running title countdown finishes with its original duration. The next phase uses the new value. A held button completes its current countdown before using the new interval. The reward increment is calculated when a payout begins. A failed reload keeps the last working settings. With `--fluid`, directory changes also request a reload. Use `--vanilla` to ignore the pack completely.

The campaign supports the SDK's three data phases. It rejects packs with a control script. Live replacement of the campaign library and general gameplay scripts remain separate work.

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
| `command`                | use, sort, drop, equip, option, ability, buy, sell, change, read, vital, quit, formation, button, init, note, fast, pool, ally, gene, type, look, end |        1–4 |
| `inventory`, `equipment` | item, weapon, armor, option, vital                                                                                                                    |       1–10 |
| `ability`                | heal, assist, attack, skill                                                                                                                           |       1–10 |

The classic windows fit ASCII letters, digits and spaces. Include at least one letter or digit. Declare each ID once per category in a TOML file. Use `[[override]]` for an intentional patch. The SDK also accepts the same fields through `data.extend` in a strict Luau data script. Failed reloads keep the last valid settings. Removing a label from a valid pack restores its original text. Launch with `--vanilla` to ignore the whole pack.

## Disc sources

Both launch commands use `BOF3_DISC` unless you pass `DISC` for one run. Quote folders with spaces. You can also paste a shell-escaped path.

```sh
make run DISC="$HOME/Downloads/Breath of Fire III (USA)"
make run-legacy DISC='~/Downloads/Breath\ of\ Fire\ III\ \(USA\)/'
```

Make and the replay tool prefer an existing filename, then expand `~/` and remove backslashes before spaces and parentheses as needed. When running `openbof` directly, pass the shell-expanded path to `--disc`.

| Source passed to `DISC` or `--disc`         | What it loads                                                                                                                        |
| ------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------ |
| Folder with one CUE and its tracks          | The local image. Loose disc files at the root may override matching image entries. Select the CUE explicitly for a clean comparison. |
| CUE or Track 1 BIN                          | The original data track. Track 2 contains audio and cannot boot the game.                                                            |
| Extracted disc root or its `BIN/` directory | Original files under `BIN/` and `LOGO/` with `SYSTEM.CNF` and `SLUS_004.22` in the root. Keep the XA subheaders in STR streams.      |

Use `make extract` with the original disc selected to obtain a verified tree. The [extractor](../../games/bof3/tools/disc_source.py) reads the same pinned manifest as the campaign, verifies the source and all extracted files, and publishes a complete directory under `build/disc/usa`. A rerun verifies the existing directory and stops on a mismatch. The Downloads copy, converted PC assets and player saves stay untouched. An ISO containing only 2,048-byte sectors cannot preserve the original XA audio and movie streams.

The campaign uses Enhanced's disc locator and catalog. The [native reader](../../games/bof3/legacy/src/retail_adapter.cpp) restores the missing sector numbers from the [executable file table](../../games/bof3/legacy/src/disc_layout.hpp). Sort the subfiles by uppercase ISO name, then append the two boot records. Lowercase sorting puts `BMAG_XA` before `BMAGIC`, which shifts the slots. The music, movie and XA lookups need these sectors even for loose files.

Strict paired playback accepts the CUE or a folder with one CUE. It verifies both track hashes and runs the unmodified image explicitly. The standalone simulation host accepts packs. An external core handles its own disc formats.

## Runtime boundaries

The [client host](../../engine/hosts/client/main.cpp) owns the SDL window, renderer, media, dynamic adapter and outer simulation world. The [bridge](../../engine/sim/include/engine/sim/host_bridge.hpp) holds an opaque content package, inputs, frame submissions, counters and reload state. The [import adapter](../../games/bof3/legacy/src/content.cpp) publishes the package after loading succeeds. Only the game and adapter include the [game content schema](../../games/bof3/include/bof3/content.hpp). They must share a compatible compiler, runtime and headers. The adapter stays loaded until its media and content objects have been released.

[GameHost](../../engine/sim/src/game_host.cpp) loads [game.so](../../games/bof3/src/game.cpp). The [session adapter](../../games/bof3/legacy/src/session.cpp) supplies a versioned table and keeps the private provider alive. Linux maps a private copy of the provider per package. Use distinct save profiles when running two worlds. The [campaign lifetime test](../../games/bof3/tests/runtime_test.cpp) advances them on the same thread, unloads one and continues the other. Simulation follows the provider clock. Only a tick advances the machine, even if the host extracts several frames. The native [comparison module](../../games/bof3/src/native_game.cpp) runs the [five-mode dispatcher](../../games/bof3/src/runtime.cpp) separately.

The default renderer uses SDL_GPU. The optional bgfx backend presents through Vulkan. Mode, input, and session timing remain independent of GPU selection. Use `--size 960x720` to change the initial viewport.

## Reproduce the evidence

Check all bundled recordings without starting either game. To review an existing run, pass one or more explicit evidence files. Both commands work offline.

```sh
python3 -B games/bof3/tools/replay.py --preflight
python3 -B games/bof3/tools/replay.py --audit path/to/evidence.json
```

For custom recordings, put the original `.replay` path before `--audit`. Keep the entire run directory. Review reads both trials, compares the original PNGs at the specified ticks, checks card hashes and rechecks the stereo samples. A single trial cannot pass this review. A passing result describes the recorded build. It cannot certify another build, physical output or interactive coverage.

To record a fresh opening, build the campaign and [reference runner](../plans/full-transparent-port.md#reproduce-a-session), set `BOF3_DISC` and run `python3 -B games/bof3/tools/replay.py new-game`. The real-disc client suite runs with `make test PRESET=linux-sdl-gpu JOBS=4`.

The client accepts an input, tick count and optional PNG path per stdin line in offscreen mode and emits a `FRAME` record. Offscreen Vulkan readback and dummy audio cannot verify physical display presentation, speakers or controller hardware.

The [rewrite dashboard](../REWRITE.md) distinguishes decoder coverage from interactive execution. There is no verified start-to-credits route in the current client.
