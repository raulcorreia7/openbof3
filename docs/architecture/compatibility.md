# Play from the disc

OpenBOF offers two independent ways to play. The native game uses C++23, EnTT, Luau and the disc asset importer. Disc playback runs the original software using a separate core. Both paths use the same SDL input, window, GPU and screenshot code. They have separate saves.

## Run the original software

Use a USA CUE file alongside its tracks. The current Linux test uses a local build of [PCSX ReARMed](https://github.com/libretro/pcsx_rearmed/tree/e18c57469424764a191275868fa292da5899cb42) on x86-64. The core is an optional native plugin. Use only a build you trust. OpenBOF neither fetches it automatically nor includes it in the game module.

Build the [Linux client](../../README.md) first. If you already have the software core, supply its path directly. To reproduce the tested build, run these commands from the repository root with Git, Make and a C compiler installed.

```sh
git clone https://github.com/libretro/pcsx_rearmed.git build/compat-core
git -C build/compat-core checkout --detach e18c57469424764a191275868fa292da5899cb42
make -C build/compat-core -f Makefile.libretro platform=unix -j4
```

Launch the client with an explicit core and a dedicated profile.

```sh
export BOF3_DISC="/path/to/Breath of Fire III (USA).cue"
export OPENBOF_TEST_CORE="$PWD/build/compat-core/pcsx_rearmed_libretro.so"
./build/linux-sdl-gpu/bin/openbof --core "$OPENBOF_TEST_CORE" --profile build/disc-player
```

Press Tab at the title, select New Game, then confirm **Quit** to leave the in-game configuration panel. The original software manages progression, inventory, menus and battles. Native unlocks, mods, the developer area and hot reload are separate. Omit `--core` to run the [native game](client.md).

| Original control       | Keyboard       | Gamepad                  |
| ---------------------- | -------------- | ------------------------ |
| Directions             | Arrows or WASD | D-pad or left stick      |
| Start, Select          | Tab, R         | Start, Back              |
| Cross, Circle          | Enter, X       | South, East              |
| Square, Triangle       | H, B           | West, North              |
| L1, R1                 | Q, E           | Shoulders                |
| L2, R2                 | F, L           | Triggers or stick clicks |
| Save state, Load state | F5, F9         | Keyboard only            |

An in-game memory card lives at `<profile>/compat/<disc name>.srm`. A quick state lives beside it as `.state`. The client preserves card progress when restoring a quick state. Use different profiles for different core builds or discs with identical names. States may be incompatible across builds. The [core documentation](https://docs.libretro.com/library/pcsx_rearmed/) describes firmware selection. Tests used the core's built-in high-level emulation. If you supply your own firmware, the search directory is `<profile>/compat/system/`.

## Verify the disc path

With the two environment variables set, run the focused integration test.

```sh
ctest --preset linux-sdl-gpu -R '^bof3_client_disc$' --output-on-failure
```

The [test](../../games/bof3/tests/disc.py) uses a temporary profile. It boots to the mine, checks audio and memory card size, and compares GPU captures before and after restoring a state in two processes. The input sequence depends on the specified core revision and firmware configuration. Test screenshots land in `build/linux-sdl-gpu/captures/disc/`. The test skips if either input is absent. It does not establish a complete playthrough.

The [frontend](../../engine/hosts/client/retro.cpp) loads the [libretro ABI](https://github.com/libretro/libretro-common/blob/master/include/libretro.h) at runtime and accepts software video. The desktop loop follows the core's reported frame rate. In accelerated offscreen runs only the last frame of each input command is presented. A bounded audio queue can discard excess samples during these runs. The client reports this as `dropped_pcm`. The core's license and notices remain in its checkout.

## Compare native behavior against the enhanced decomp

The native game uses portable implementations by default. To compile the original C for the Dauna Mine step triggers, provide a read-only Git repository containing Decomp commit `42d3b76d3632ea27d785e7aa923e6f9730a2aed6`.

```sh
cmake --preset linux-sdl-gpu -DBOF3_COMPAT_DECOMP_DIR=/path/to/decomp
cmake --build --preset linux-sdl-gpu -j4
ctest --preset linux-sdl-gpu -R 'bof3_compat_mine|bof3_compat_shop|bof3_client_dauna' --output-on-failure
```

The [bridge](../../games/bof3/compat/CMakeLists.txt) reads six pinned C definitions through Git without changing the source checkout. It supplies the state read by `SYS_TestFlag`, `Game_SetScriptActive` and `Scene_TestStepTrigger`. A [comparison test](../../games/bof3/compat/mine_test.cpp) checks the selected scene, movement blocking and script activation across 200 area IDs.

The same test compares the portable field collision rule to `Area_CellIsBlocked` on all 256 cell codes. The C build reads the original type mask and enum from the pinned header.

The [shop test](../../games/bof3/compat/shop_test.cpp) links the other two C functions only into the comparison executable. It supplies a base price and compares the portable rates to `Shop_ApplyPercent` and `Shop_GetSellPrice` for every 16-bit base price. The three purchase rates cover standard prices, Coupons on an active party member and the Flier at shops 6 and 7. The sixteen resale combinations exercise the ordinary and antiques merchants, two categories and both boundaries of the Clay Vase through Dragon Tear range.

Clear `BOF3_COMPAT_DECOMP_DIR` to return to portable C++. This small interface does not provide the full PS1 runtime. External playback contributes no native rewrite credit.
