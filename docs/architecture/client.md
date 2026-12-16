# The interactive client

These instructions cover the native game. For the original software, see [disc playback](compatibility.md).

## Start in Dauna Mine

Follow the [Linux build instructions](../../README.md). Keep your USA CUE file and its referenced BIN tracks together. Pass the disc explicitly via `openbof [options] [DISC]`, `--disc PATH`, or `--disc=PATH` — accepting a `.cue`, raw `.bin`/`.img`, cooked `.iso` (no XA/STR streams), a folder containing one, or an extracted PS1 disc folder (including its `BIN/` subfolder; no auto-search or offline fallback, see `--help` and `--help-all`). Use `--config` or `--profile` for a separate save directory. The default profile for the Linux game module is `~/.local/share/libbof3_game`.

The [retail boot test](../../games/bof3/tests/retail_boot_and_dauna.py) exercises opening playback, title, New Game, Name Entry, Config and the Dauna Mine camera. Field controls pan and rotate the camera. The earlier prototype’s developer gym, chapter picker and battle commands were removed. The [port plan](../plans/full-transparent-port.md) tracks the return of playable scenes.

For the [optional game session](../plans/full-transparent-port.md#try-the-transitional-client-on-linux), pass the session adapter and a dedicated profile. Its clock follows the media provider. Run `python3 -B games/bof3/tools/replay.py new-game` to compare it to Enhanced with fresh profiles. The [recording contract](../plans/full-transparent-port.md#reproduce-a-session) covers initial state, controls and exact observations.

## Runtime boundaries

The [client host](../../engine/hosts/client/main.cpp) owns the SDL window, renderer, media, dynamic adapter and outer simulation world. The [bridge](../../engine/sim/include/engine/sim/host_bridge.hpp) holds an opaque content package, inputs, frame submissions, counters and reload state. The [import adapter](../../games/bof3/legacy/src/content.cpp) publishes the package after loading succeeds. Only the game and adapter include the [game content schema](../../games/bof3/include/bof3/content.hpp). They must share a compatible compiler, runtime and headers. The adapter stays loaded until its media and content objects have been released.

[GameHost](../../engine/sim/src/game_host.cpp) calls the [game module](../../games/bof3/src/game.cpp) at 60 simulation ticks per second by default. A delayed window catches up by at most six ticks and presents the latest frame. Native offscreen commands draw every requested tick unless `--capture-only` selects just the requested captures. The [runtime](../../games/bof3/src/runtime.cpp) owns all live BOF3 state in `registry.ctx()`, delegating to focused modules (`title/title_screen.cpp`, `menu/`, `camera/camera.cpp`, `area/area_renderer.cpp`, and [`ui/canvas.cpp`](../../games/bof3/src/ui/canvas.cpp)). The renderer compiles GLSL to SPIR-V and submits textures and triangles through SDL GPU with a hardware `D32Float` depth buffer. Eligible text uses disc lettering. HarfBuzz and FreeType handle fallback runs. Use `--font` for another font file and `--size 960x720` for a different initial viewport.

## Reproduce the evidence

Set `BOF3_DISC` to the USA CUE and run `make test PRESET=linux-sdl-gpu JOBS=4`. The client accepts an input, tick count and optional PNG path per stdin line in offscreen mode and emits a `FRAME` record. Offscreen Vulkan readback and dummy audio cannot verify physical display presentation, speakers or controller hardware.

The [rewrite dashboard](../REWRITE.md) distinguishes decoder coverage from interactive execution. There is no verified start-to-credits route in the current client.
