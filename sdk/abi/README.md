# Build a game with OpenBOF

The engine owns the clock, runtime, assets, devices and module lifetime. A game supplies rules and presentation. Choose the installed SDK for independent modules or embed the source tree to access `sim::SimRuntime` and `core::memory::SlotMap`.

## Build a C or C++ module

From the checkout root, install the Linux host and SDK to a movable directory. Build the [external example](../tests/external) against that directory.

```sh
make sdk
cmake -S sdk/tests/external -B build/example -G Ninja -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/example
build/sdk/bin/host_headless --pack sdk/tests/external --game "$(cat build/example/module.txt)" --ticks 120 --verify-zero-alloc
```

Use `module_cpp.txt` to run the C++ example. The host checks [GameModuleApi](game_api_abi.h) and calls the exported `engine_game_module_get_api` function. Keep state private and use the service table. Check both the ABI version and the size before accessing fields. The [examples](../tests/external) need only C11 or C++17 and the two installed C headers. The installed package also exports `Engine::Headless` on Linux when built from the root project.

```cmake
find_package(EngineSDK CONFIG REQUIRED)
engine_add_game(my_game game.cpp PACK "${CMAKE_CURRENT_SOURCE_DIR}/pack")
```

Build `my_game_run` to run a pack with the imported host. Without `PACK`, the helper builds just the shared library. For full control, use `add_library(my_game MODULE game.c)` and `target_link_libraries(my_game PRIVATE Engine::GameSDK)`.

To install only the headers and CMake package, run `cmake -S sdk -B build/headers` and `cmake --install build/headers --prefix "$PWD/build/contract"`. This configuration never builds the engine.

## Input, drawing and state

The [C example](../tests/external/game.c) moves a marker with the arrow keys or a stick. Confirm centers it. The [C++ example](../tests/external/game.cpp) plays a paddle match. Move the gold paddle with Up and Down. First to seven wins. Confirm restarts play. Ctrl+F7 reloads the C++ module and restores the current match.

From a graphical package, launch either example directly.

```sh
bin/openbof --standalone --game ./lib/libexternal_game.so
bin/openbof --standalone --game ./lib/libexternal_game_cpp.so
```

To change the match, edit `example/game.cpp` and build that directory against the extracted SDK. Run `cmake --build example-build` again after editing. Press Ctrl+F7 in the running client.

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

During `on_render_extract`, `ENGINE_SERVICE_CAP_PRECISE_GEOMETRY` signals that the host requests fractional world projections. Read this bit per extraction so settings changes take effect on a paused frame. Keep the simulation and serialized state independent of the bit.

`ENGINE_SERVICE_CAP_PREVIEW_REFRAMING` opts developer previews into alternate camera framing. Its absence preserves the original viewpoint. Gameplay and scripted camera moves stay independent of this preference.

Set `ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE` to opt in to Ctrl+F7. The example uses a versioned state writer and reader to move only simulation data. A failed activation restores the previous module. A reload always creates fresh storage. Never serialize host pointers or borrowed memory addresses.

Set `ENGINE_GAME_MODULE_FLAG_DOCUMENT_UI` when the game uses document screens by default. The desktop host reads this flag after loading the module. A module can submit bindings and screen changes during a tick or render extraction. The desktop host applies both before drawing the corresponding frame. Explicit UI settings take precedence.

## Build in-tree or use the shared world

The [embedded example](../tests/embedded) builds the C and C++ external examples inside a parent CMake project, both exporting only the flat C11 `GameModuleApi` entry point (`engine_game_module_get_api`).

```cmake
set(BUILD_TESTING OFF)
add_subdirectory(vendor/openbof EXCLUDE_FROM_ALL)
engine_add_game(my_game src/game.cpp PACK pack)
```

An embedded build leaves the campaign, example, presentation libraries and importers off by default. Enable `ENGINE_BUILD_CLIENT` and select `ENGINE_RHI_BACKEND=sdl_gpu` for the graphical host. For stand-alone gameplay rules, set `ENGINE_BUILD_GAMEPLAY` before adding the subdirectory and link `bof3::gameplay`. The [gameplay consumer](../../games/bof3/tests/gameplay_consumer) exercises extended parties, vitals and wide effect slots without loading a disc or the campaign.

## Run the SDK tests

```sh
cmake --preset linux-release -B build/sdk-build -DENGINE_BUILD_BOF3=OFF -DENGINE_BUILD_CLIENT=OFF
cmake --build build/sdk-build
ctest --test-dir build/sdk-build --output-on-failure
```

The external examples under `sdk/tests/external` run data, updates and final fixes before freezing prototypes and starting control. See the [modding guide](../../docs/architecture/modding-and-assets.md) for ordering, validation and reload behavior.

## Standalone gameplay rules

Use the C module ABI for a reloadable game. Define `ENGINE_IMPLEMENT_GAME_MODULE` before including the C header in the file that implements the module. Mark the definition of `engine_game_module_get_api` with `ENGINE_GAME_MODULE_EXPORT`. Windows needs the export attribute on the first declaration.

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

Use [CharacterStats](../../games/bof3/systems/party/character_stats.hpp) for 64-bit growth and optional caps. For large encounters, set `turns.sort_ranks = bof3::TurnOrder::InitiativeOrder` on a `bof3::TurnOrder` instance. This sorts by descending score and then ascending slot in O(n log n) comparisons. The default preserves the campaign's swap order for ties. Rebuild consumers when changing C++ headers or toolchain ABI.

## Portable consumers

The SDK provides both C headers in [sdk/abi](.). You can copy the `sdk/` folder to a separate project, configure it, and install the `GameSDK` component without the rest of the engine checkout. The installed include names remain `sdk/game_api.h` and `engine/sim/game_api_abi.h`.

Use [engine_io](../../engine/core/tests/consumer/) when an application only needs byte sources, virtual paths, mounts, and package ordering. The following build does not require SDL, `sim::SimRuntime`, Luau, a host filesystem, or a compression library.

```sh
cmake -S engine/core/tests/consumer -B build/io-consumer -G Ninja
cmake --build build/io-consumer
ctest --test-dir build/io-consumer --output-on-failure
```

With `add_subdirectory(engine/core)`, opt into `CORE_BUILD_ZIP` for the zlib archive reader. Add `engine/platform` with `ENGINE_BUILD_PLATFORM` for native file adapters. The full engine enables both.

### Cross-build checks

Use a separate build directory per toolchain. A cross toolchain may restrict package searches to its target root. Point `EngineSDK_DIR` at `<prefix>/share/cmake/EngineSDK` for the module contract and `OpenBOFGameplay_DIR` at `<prefix>/share/cmake/OpenBOFGameplay` for rules and video.

| Target | Verified here | Still needs a native check |
| --- | --- | --- |
| Linux x86-64 | C11 and C++17 modules, headless and graphical hosts, standalone libraries and campaign tests | Additional distributions and drivers |
| Windows x64 | LLVM MinGW builds both module DLLs and exports the entry point. Wine runs the portable I/O consumer, video tests, gameplay consumer and benchmarks. | Windows hardware, full hosts and campaign |
| WebAssembly | Emscripten and Node run the I/O consumer, video tests, installed gameplay consumer and benchmarks. | Browser devices and host integration |
| Android ARM64, API 24 | NDK r30 cross-compiles both module exports, gameplay, video and the video test executable. | Device execution and application packaging |

The native Linux, Windows under Wine and WebAssembly runs produced identical checksums for 20 gameplay and 11 video workloads. These tests cover the independent libraries.

For a WebAssembly check, use the test harnesses' own link options. An application enabling fourfold textures must allow enough heap for the cache. Applications choose their own memory growth policy.

```sh
emcmake cmake -S games/bof3 -B build/wasm -G Ninja -DCMAKE_BUILD_TYPE=Release -DENGINE_GAMEPLAY_BENCHMARK=ON
cmake --build build/wasm
ctest --test-dir build/wasm --output-on-failure
node build/wasm/gameplay_bench.js
```

For Android, install the headers as described above, then build the [example modules](../tests/external).

```sh
cmake -S sdk/tests/external -B build/android-modules -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 \
  -DEngineSDK_DIR="$PWD/build/contract/share/cmake/EngineSDK"
cmake --build build/android-modules
```

See the [independent consumer](../../games/bof3/tests/gameplay_consumer/main.cpp) for standalone `OpenBOF::Gameplay` usage.
