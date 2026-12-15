# The interactive client

These instructions cover the native game. For the original software, see [disc playback](compatibility.md).

## Start in Dauna Mine

Follow the [Linux build instructions](../../README.md). Keep your USA CUE file and its referenced BIN tracks together. Pass the disc explicitly via `openbof [options] [DISC]`, `--disc PATH`, or `--disc=PATH` — accepting a `.cue`, raw `.bin`/`.img`, cooked `.iso` (no XA/STR streams), a folder containing one, or an extracted PS1 disc folder (including its `BIN/` subfolder; no auto-search or offline fallback, see `--help` and `--help-all`). Use `--config` or `--profile` for a separate save directory. The default profile for the Linux game module is `~/.local/share/libbof3_game`.

Choose **New Game**. Confirm reveals the rest of a line, then advances the scene. The opening traverses the mine with the Whelp. In the first battle against Gary and Mogu, choose **Ability** and **Whelp Breath**. Confirm the result to return to the field. Cancel during dialogue leaves the current scene. Whelp starts with 0 Zenny and no items. The shortcut out of the mine supplies practice equipment and 1,500 Zenny.

The [mine route](../../games/bof3/tests/dauna.py) walks past the trench, takes the eastern passage, answers the miner, crosses two more encounter triggers and boards the train. Tap directions repeatedly to rock the cage. A pause of 21 scene frames resets the count. The escape replaces the Whelp with child Ryu and preserves the chosen name. The test stops at the cabin in Cedar Woods. Ryu wears his pajamas from PL349.EMI. SaveDiary version 4 keeps the field appearance separately from the character record and accepts versions 1 to 3.

From the field, choose **Menu → Cheats → Unlock party, gear and genes**. Press Confirm, Right, Confirm to add each missing item and unlock all skills and genes. Repeating the action preserves existing quantities. The Whelp remains alone until the train escape. Repeat the action afterward to recruit the other characters.

Open **World Map** and use Up and Down to visit any of the 200 area IDs. Left and Right cycle regional landmarks and fishing spots. Q and E switch regions. The map uses disc terrain, nameplates and guide text. Visiting a destination outside the mine sequence from this menu switches the Whelp to the exploration party. This shortcut bypasses character recruitment and story gates.

## Explore with everything unlocked

Choose **Developer Test Area** from the title with the disc mounted. The unmodded gym starts with all seven characters, 306 inventory entries, 17 Masters, 18 Dragon Genes and access to every named ability. **Cheats → All skills** toggles the extra abilities without changing the learned list. A snapped fishing line costs one equipped lure. **Keep fishing lures** enables the Enhanced override. The custom practice room uses the mine floor, chest and service sprites from the disc. Its stations and layout belong to the port. All rendered visuals, sprites, UI chrome, fonts, maps, and audio come strictly from the supplied retail disc.

| Action                    | Keyboard               | Gamepad             |
| ------------------------- | ---------------------- | ------------------- |
| Move or browse            | Arrows or WASD         | D-pad or left stick |
| Confirm or interact       | Enter, Space or Z      | South               |
| Cancel or return          | Escape, Backspace or X | East                |
| Personal action           | F                      | Left stick click    |
| Change leader             | L                      | Right stick click   |
| Menu                      | Tab or M               | Start               |
| Rotate view               | Q and E                | Shoulders           |
| Battle or shop            | B or H                 | North or West       |
| Rewind one field snapshot | R                      | Back                |
| Save or load              | F5 or F9               | Menu entries        |

The mouse wheel browses. Left and right clicks confirm and cancel the current selection. For editable rows, press Confirm to begin, adjust with Left or Right and press Confirm again to commit. Cancel discards the draft. Action rows run immediately on confirmation.

- **Name Entry** edits a display name for an active or reserve character. Choose Done to keep it. The canonical character identity still determines art, equipment and personal actions.
- **Battle** in the gym opens the opponent catalog. **Boss** opens scripted opponents. Choose a command with Up and Down and a target with Left and Right. Cancel outside gene selection highlights **Escape**. For Ryu, open **Dragon Genes**, select a gene and choose **Fuse**.
- **Fishing** opens the spot menu. Cast, tap Confirm to reel and pause to ease tension. **Fairy Village** lets you assign jobs and advance a day. **Minigame** includes Shisu, the well and desert travel.
- **Chapters** selects independently verified starting addresses for scene previews. Choose a chapter with Up and Down and a sequence with Left and Right. This changes the current area and chapter flags. Use a separate diary for previews.
- **Media** browses the [disc media catalog](media.md). Leaving the browser restores the current score. The windowed client plays the opening on startup with an MDEC-enabled build. Press Tab to skip it.

## Runtime boundaries

The [client host](../../engine/hosts/client/main.cpp) owns the SDL window, renderer, media, dynamic adapter and outer simulation world. The [bridge](../../engine/sim/include/engine/sim/host_bridge.hpp) holds an opaque content package, inputs, frame submissions, counters and reload state. The [import adapter](../../games/bof3/legacy/src/content.cpp) publishes the package after loading succeeds. Only the game and adapter include the [game content schema](../../games/bof3/include/bof3/content.hpp). They must share a compatible compiler, runtime and headers. The adapter stays loaded until its media and content objects have been released.

[GameHost](../../engine/sim/src/game_host.cpp) calls the [game module](../../games/bof3/src/game.cpp) at 60 simulation ticks per second. A delayed window catches up by at most six ticks and presents the latest frame. Native offscreen commands draw every requested tick. The game session owns its EnTT pools. The [menu registry](../../games/bof3/src/menu.cpp) maps controls to focused functions. [Presentation](../../games/bof3/src/presentation.cpp) submits draw lists. The renderer compiles GLSL to SPIR-V and submits textures and triangles through SDL GPU. Eligible text uses disc lettering. HarfBuzz and FreeType handle fallback runs. Use `--font` for another font file and `--size 960x720` for a different initial viewport.

| Key | Operation                                                                                                                                                                          |
| --- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| F6  | Reload the [Luau controls](../MODDING.md) and their callbacks. Restart for prototype changes.                                                                                      |
| F7  | Reload the game module at the title or in the field outside dialogue. The old module releases its session before unloading. The new one restores field data and committed options. |
| F8  | Write a local diagnostic `.share.zip` under the profile's `reports` directory. The host also attempts this for runtime errors in its loop. It sends nothing.                       |

A save replaces `SaveDiary.dat` in the profile. The [diary codec](../../games/bof3/src/save_diary.cpp) keeps field position, party progression, aliases, inventory, equipment, apprenticeships, shop and mod state, story flags, chapter, clock and return points. Versions one and two still load. The bounded LZ4 history samples the field every ten ticks. Neither feature resumes a battle, restores an exact random stream or reads PlayStation memory cards.

## Reproduce the evidence

Set `BOF3_DISC` before testing. Disc playthrough tests skip without it, while `openbof_requires_disc` verifies that `openbof` refuses to boot without an explicit `[DISC]` or `--disc PATH`. An optional CLI encoder with AV1 and Opus support enables generating a WebM (AV1+Opus) fixture. The separate disc movie test uses the supplied STR data.

```sh
unset DISPLAY WAYLAND_DISPLAY
export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy
export PULSE_SERVER=/dev/null PIPEWIRE_REMOTE=/dev/null
make test PRESET=linux-sdl-gpu JOBS=4
gpu=build/linux-sdl-gpu
client="$gpu/bin/openbof"
python3 games/bof3/tests/client_playthrough.py "$client" "$gpu/captures/areas" --areas
python3 games/bof3/tests/client_playthrough.py "$client" "$gpu/captures" --chapters
```

The [playthrough](../../games/bof3/tests/client_playthrough.py) drives the same module and GPU renderer through `--offscreen`. Each stdin line gives an input, a tick count and an optional PNG path. The client emits a `FRAME` record. The test checks the records and the decoded PNG scanlines. It exercises hot reload, the [Astral pack](../../games/bof3/packs/astral/mod.toml), deterministic diary replay and the contents of the diagnostic archive. Offscreen Vulkan readback and SDL dummy audio cannot verify physical display presentation, speakers or controller hardware.

## Limits of the port

The [rewrite dashboard](../REWRITE.md) tracks individual behaviors separately from decoder tests. The native input test covers the opening through the Cedar Woods cabin. There is no verified start-to-credits route. Static scene extraction resolves single-exit paths and some actor interactions. Dynamic branches, actor choreography, ending effects and some choices still need work. Chapter preview entry does not imply completion of that chapter.

The sweep renders all 200 USA area IDs. Movement is available on 191. Areas 025, 030, 031, 089, 129, 149, 186, 189 and 190 are previews without ordinary walkable cells. The [field renderer](map.md) draws floors, walls, fences and timed texture changes. Some scenery and scripted variations are missing. Some personal-action targets are available only in the gym. Conditional scripts, shared-bank dialogue, boss logic, spell effects, animation timing, minigame rules and story-specific audio remain partial. The [media guide](media.md) details stream and mixer limits.
