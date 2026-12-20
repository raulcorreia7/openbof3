# Build a game with OpenBOF

The engine owns the clock, world, assets, devices and module lifetime. A game supplies rules and presentation. Choose the installed SDK for independent modules or embed the source tree to access the host’s EnTT registry.

## Build a C or C++ module

From the checkout root, install the Linux host and SDK to a movable directory. Build the [external example](../../../tests/external) against that directory.

```sh
make sdk
cmake -S sdk/tests/external -B build/example -G Ninja -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/example
build/sdk/bin/openbof3_headless --pack sdk/tests/external --game "$(cat build/example/module.txt)" --ticks 120 --verify-zero-alloc
```

Use `module_cpp.txt` to run the C++ example. The host checks [GameModuleApi](../../../../engine/sim/include/engine/sim/game_api_abi.h) and calls the exported `engine_game_module_get_api` function. Keep state private and use the service table. Check both the ABI version and the size before accessing fields. The [examples](../../../tests/external) need only C11 or C++17 and the two installed C headers. The installed package also exports `OpenBOF::Headless` on Linux when built from the root project.

```cmake
find_package(OpenBOF CONFIG REQUIRED)
openbof_add_game(my_game game.cpp PACK "${CMAKE_CURRENT_SOURCE_DIR}/pack")
```

Build `my_game_run` to run a pack with the imported host. Without `PACK`, the helper builds just the shared library. For full control, use `add_library(my_game MODULE game.c)` and `target_link_libraries(my_game PRIVATE OpenBOF::GameSDK)`.

To install only the headers and CMake package, run `cmake -S sdk -B build/headers` and `cmake --install build/headers --prefix "$PWD/build/contract"`. This configuration never builds the engine.

## Use the shared world

The [embedded example](../../../tests/embedded) builds the [sandbox](../../../../games/sandbox) inside a parent CMake project. This path requires matching C++23, EnTT and compiler layouts. The legacy `engine_game_get_api` entry point shares the host registry and gives modules access to the [host bridge](host_bridge.hpp), including input and drawing. The flat service table has no equivalent typed UI service.

```cmake
set(BUILD_TESTING OFF)
add_subdirectory(vendor/openbof EXCLUDE_FROM_ALL)
openbof_add_game(my_game src/game.cpp PACK pack)
```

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

Use the C module ABI for a reloadable game. Apply `OPENBOF3_GAME_MODULE_EXPORT` on the definition of `engine_game_module_get_api` so hidden-visibility and Windows builds export that entry point.

To embed rules in a C++23 application with its own world, install them directly. This build requires CMake 3.24 or newer and a C++23 toolchain. It runs without a host, registry, disc, or third-party game libraries.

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
