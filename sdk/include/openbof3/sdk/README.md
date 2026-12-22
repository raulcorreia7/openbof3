# Build a game with OpenBOF

The engine owns the clock, world, assets, devices and module lifetime. A game supplies rules and presentation. Choose the installed SDK for independent modules or embed the source tree to access the host’s EnTT registry.

## Scaffold a mod or game in one command

Generate a ready-to-load, F6-hot-reloadable 2-stage strict Luau mod pack or a standalone, F7-hot-reloadable flat C11 `GameModuleApi` game project with [`tools/scaffold.py`](../../../../tools/scaffold.py):

```sh
# 2-stage strict Luau mod pack under mods/my-mod (F6 hot-reload)
python3 tools/scaffold.py mod my-mod --author "Your Name"
# or: just new-mod my-mod

# Standalone flat C11 GameModuleApi game under games/my-game (F7 hot-reload)
python3 tools/scaffold.py game my-game
# or: just new-game my-game
```

Pass `--out <dir>` to place generated files elsewhere and `--force` to overwrite an existing directory.

## Build a C or C++ module

From the checkout root, install the Linux host and SDK to a movable directory. Build the [external example](../../../tests/external) against that directory.

```sh
make sdk
cmake -S sdk/tests/external -B build/example -G Ninja -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/example
build/sdk/bin/openbof3_headless --pack sdk/tests/external --game "$(cat build/example/module.txt)" --ticks 120 --verify-zero-alloc
```

Use `module_cpp.txt` to run the C++ example. The host checks [GameModuleApi](../../../../sdk/abi/include/engine/sim/game_api_abi.h) and calls the exported `engine_game_module_get_api` function. Keep state private and use the service table. Check both the ABI version and the size before accessing fields. The [examples](../../../tests/external) need only C11 or C++17 and the two installed C headers. The installed package also exports `OpenBOF::Headless` on Linux when built from the root project.

```cmake
find_package(OpenBOF CONFIG REQUIRED)
openbof_add_game(my_game game.cpp PACK "${CMAKE_CURRENT_SOURCE_DIR}/pack")
```

Build `my_game_run` to run a pack with the imported host. Without `PACK`, the helper builds just the shared library. For full control, use `add_library(my_game MODULE game.c)` and `target_link_libraries(my_game PRIVATE OpenBOF::GameSDK)`.

To install only the headers and CMake package, run `cmake -S sdk -B build/headers` and `cmake --install build/headers --prefix "$PWD/build/contract"`. This configuration never builds the engine.

## Input, drawing and state

The [C example](../../../tests/external/game.c) moves a marker with the arrow keys or a stick. Confirm centers it. The [C++ example](../../../tests/external/game.cpp) plays a paddle match. Move the gold paddle with Up and Down. First to seven wins. Confirm restarts play. F7 reloads the C++ module and restores the current match.

From a graphical package, launch either example directly.

```sh
bin/openbof --standalone --game ./lib/libexternal_game.so
bin/openbof --standalone --game ./lib/libexternal_game_cpp.so
```

To change the match, edit `example/game.cpp` and build that directory against the extracted SDK. Run `cmake --build example-build` again after editing. Press F7 in the running client.

```sh
cmake -S example -B example-build -G Ninja -DCMAKE_PREFIX_PATH="$PWD"
cmake --build example-build
bin/openbof --standalone --game "$(cat example-build/module_cpp.txt)"
```

Call `engine_validate_services_abi` before using the original service table. Call `engine_supports_play` before using its optional extension. The probe checks the table size, capability bits and pointers in that order. On an earlier host the examples still tick and log. Keep all service calls on the module thread.

| Service | Contract |
| --- | --- |
| `instance_storage` | One zero-filled allocation per activation. Request the same nonzero size and power-of-two alignment each time. Construct C++ objects in `on_load` and destroy nontrivial ones in `on_unload`. The host frees storage after unload. |
| `read_input` | Copies the held and newly pressed action masks, analog axes and viewport dimensions. It returns false without a host bridge. Both dimensions are zero in the headless host. |
| `draw_2d` | Submit a clear color and a readable array of quads from `on_tick` or `on_render_extract`. Positions use a normalized top-left origin. Colors use straight alpha with each component in [0, 1]. The host copies a valid list and preserves the previous frame on rejection. No graphics device is needed to simulate the game. |
| `register_system` | Optional extension probed with `engine_supports_system_registration`. Registers a flat C callback (`EngineSimSystemFn`) into the host `PhaseScheduler` under the given `ENGINE_SIM_PHASE_*` phase and priority. Registered systems are automatically removed before module unload. |
| `submit_hud` | Optional extension probed with `engine_supports_frame_hud`. Submits triangles, HUD text labels, mode/location banners, and named telemetry counters (`EngineFrameHud`) after `draw_2d`. The host copies all arrays and strings and preserves the previous HUD data on failure. |

Set `ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE` to opt in to F7. The example uses a versioned state writer and reader to move only simulation data. A failed activation restores the previous module. A reload always creates fresh storage. Never serialize host pointers or borrowed memory addresses.

## Build in-tree or use the shared world

The [embedded example](../../../tests/embedded) builds the [sandbox](../../../../games/sandbox) and the C/C++ external examples inside a parent CMake project. The [sandbox](../../../../games/sandbox/src/sandbox_game.cpp) now exports **only** the pure flat C11 `GameModuleApi` entry point (`engine_game_module_get_api`), including `register_system` and `submit_hud`, with zero EnTT coupling and no legacy `engine_game_get_api` or `openbof3_game_get_api` symbols.

```cmake
set(BUILD_TESTING OFF)
add_subdirectory(vendor/openbof EXCLUDE_FROM_ALL)
openbof_add_game(my_game src/game.cpp PACK pack)
```

For modules that explicitly need direct EnTT registry access inside a matching C++23 build, link `openbof3::sdk_api` and export the legacy `engine_game_get_api` entry point. That shared-registry path grants access to the [host bridge](host_bridge.hpp) but requires matching C++23, EnTT, and compiler layouts on both sides.

An embedded build leaves the campaign, example, presentation libraries and importers off by default. Enable `OPENBOF_BUILD_CLIENT` and select `ENGINE_RHI_BACKEND=sdl_gpu` for the graphical host. For stand-alone gameplay rules, set `OPENBOF_BUILD_GAMEPLAY` before adding the subdirectory and link `bof3::gameplay`. The [gameplay consumer](../../../../games/bof3/tests/gameplay_consumer) exercises extended parties, vitals and wide effect slots without loading a disc or the campaign.

## Run the sandbox

```sh
cmake --preset linux-sdk
cmake --build --preset linux-sdk
build/linux-sdk/bin/openbof3_headless --pack games/sandbox --game "$PWD/build/linux-sdk/lib/libsandbox_game.so" --ticks 120 --verify-zero-alloc
ctest --preset linux-sdk
```

Add `--physics` for the optional simulation demo. The [pack](../../../../games/sandbox/pack.toml) runs data, updates and final fixes before freezing the prototypes and starting control. See the [modding guide](../../../../docs/architecture/modding-and-assets.md) for ordering, validation and reload behavior.

## Standalone gameplay rules

Use the C module ABI for a reloadable game. Define `OPENBOF3_IMPLEMENT_GAME_MODULE` before including the C header in the file that implements the module. Mark the definition of `engine_game_module_get_api` with `OPENBOF3_GAME_MODULE_EXPORT`. Windows needs the export attribute on the first declaration.

To embed rules in a C++23 application with its own world, install them directly. This build requires CMake 3.25 or newer and a C++23 toolchain. It runs without a host, registry, disc, or third-party game libraries.

```sh
cmake -S games/bof3 -B build/rules -DCMAKE_BUILD_TYPE=Release
cmake --build build/rules --config Release
cmake --install build/rules --config Release --component Gameplay --prefix "$PWD/build/rules-sdk"
```

Point `CMAKE_PREFIX_PATH` at the installed directory, then link the exported target.

```cmake
find_package(OpenBOFGameplay CONFIG REQUIRED)
target_link_libraries(my_game PRIVATE OpenBOF::Gameplay)
```

Use [CharacterStats](../../../../games/bof3/include/bof3/character_stats.hpp) for 64-bit growth and optional caps. For large encounters, set `turns.sort_ranks = bof3::TurnOrder::initiative_order` on a `bof3::TurnOrder` instance. This sorts by descending score and then ascending slot in O(n log n) comparisons. The default preserves the campaign's swap order for ties. Rebuild consumers when changing C++ headers or toolchain ABI.

## Portable consumers

The source SDK now owns both C headers under [abi/include](../../../abi/include). You can copy the entire `sdk/` folder to a separate project, configure it and install the GameSDK component without the engine checkout. The installed include names remain `openbof3/sdk/game_api.h` and `engine/sim/game_api_abi.h`.

Use [foundation::io](../../../../engine/foundation/tests/consumer/) when the application only needs byte sources, virtual paths, mounts and package ordering. The following build does not require SDL, EnTT, Luau, a host filesystem or a compression library.

```sh
cmake -S engine/foundation/tests/consumer -B build/io-consumer -G Ninja
cmake --build build/io-consumer
ctest --test-dir build/io-consumer --output-on-failure
```

With `add_subdirectory(engine/foundation)`, opt into `FOUNDATION_ZIP` for the zlib archive reader and `FOUNDATION_BUILD_HOST` for native file adapters. The full engine enables both.

### Cross-build checks

Use a separate build directory per toolchain. A cross toolchain may restrict package searches to its target root. Point `OpenBOF_DIR` at `<prefix>/share/cmake/OpenBOF` for the module contract and `OpenBOFGameplay_DIR` at `<prefix>/share/cmake/OpenBOFGameplay` for rules and video.

| Target | Verified here | Still needs a native check |
| --- | --- | --- |
| Linux x86-64 | C11 and C++17 modules, headless and graphical hosts, standalone libraries and campaign tests | Additional distributions and drivers |
| Windows x64 | LLVM MinGW builds both module DLLs and exports the entry point. Wine runs the portable I/O consumer, video tests, gameplay consumer and benchmarks. | Windows hardware, full hosts and campaign |
| WebAssembly | Emscripten and Node run the I/O consumer, video tests, installed gameplay consumer and benchmarks. | Browser devices and host integration |
| Android ARM64, API 24 | NDK r30 cross-compiles both module exports, gameplay, video and the video test executable. | Device execution and application packaging |

The native Linux, Windows under Wine and WebAssembly runs produced identical checksums for 20 gameplay and 11 video workloads. These tests cover the independent libraries. Campaign compatibility requires its own [route evidence](../../../../docs/plans/full-transparent-port.md#delivery-backlog).

For a WebAssembly check, use the test harnesses' own link options. An application enabling fourfold textures must allow enough heap for the cache. Applications choose their own memory growth policy.

```sh
emcmake cmake -S games/bof3 -B build/wasm -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPENBOF_GAMEPLAY_BENCHMARK=ON
cmake --build build/wasm
ctest --test-dir build/wasm --output-on-failure
node build/wasm/gameplay_bench.js
node build/wasm/video/video_bench.js
```

For Android, install the headers as described above, then build the [example modules](../../../tests/external).

```sh
cmake -S sdk/tests/external -B build/android-modules -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 \
  -DOpenBOF_DIR="$PWD/build/contract/share/cmake/OpenBOF"
cmake --build build/android-modules
```

## Drawing without a host

The Gameplay installation also exports `OpenBOF::Video`. It has no engine, device, disc or game rules dependency. Link only this target to render a sprite sheet, inspect imported data or draw a preview in an editor.

```cmake
find_package(OpenBOFGameplay CONFIG REQUIRED)
target_link_libraries(preview PRIVATE OpenBOF::Video)
```

Each [Surface](../../../../games/bof3/include/bof3/video/surface.hpp) owns an independent drawing state, native words and replacement cache. This example draws one red pixel and reads the RGBA result.

```cpp
#include <bof3/video/surface.hpp>
#include <array>

int main() {
    bof3::video::Surface surface;
    constexpr std::array<std::uint32_t, 2> dot{0x680000ff, 0};
    if (surface.draw(dot) != dot.size()) return 1;
    std::array<std::uint8_t, 4> pixel{};
    if (!surface.render({.area = {0, 0, 1, 1}}, pixel)) return 2;
    return pixel == decltype(pixel){255, 0, 0, 255} ? 0 : 3;
}
```

- `configure` supplies the clip rectangle, draw offsets, page, mask, dither and texture window. `draw` consumes one polygon, rectangle or line packet. Zero means the input was invalid or incomplete.
- `upload` and `read` transfer exactly two little-endian bytes per word. The original memory layout wraps coordinates over 1024 × 512 words. Overlapping moves process rows from top to bottom. A full snapshot occupies `bof3::video::native_bytes` bytes.
- `render` takes a view and exactly `w * h * scale(format) * scale(format) * 4` bytes. Its output is tightly packed RGBA8. `DisplayFormat::Rgb24` starts at a word address and reads three bytes per pixel. It stays at native scale.
- `bind` borrows a [TextureSource](../../../../games/bof3/include/bof3/video/texture_source.hpp). A resolver receives native pixels and writes 4× replacements. Advance its generation when the contents or resolver change. Set it to zero to disable reuse across calls. `unbind` releases the callbacks and retains the pending frame. `bind({})` restores native resolution.

See the [independent consumer](../../../../games/bof3/tests/gameplay_consumer/main.cpp), [packet tests](../../../../games/bof3/video/tests/surface_test.cpp) and [benchmark](../../../../games/bof3/video/benchmarks/surface.cpp).
