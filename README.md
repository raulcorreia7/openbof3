# Reborn native runtime

A native runtime that plays campaigns built from semantic content, on the shared engine. It has no
Port, Decomp or disc dependency. This is the early P21 development build: the synthetic route
exercises movement, inventory, a shop, encounters, story choices, checkpoint recovery and save
validation. Reborn's full campaign, localization and native asset coverage still need independent
verification.

This checkout contains no original disc media. Release builds require the v10 campaign, platform,
provenance, recovery and packaging gates.

## Players

Run a pack with `build/desktop/reborn --pack PATH`. Walk with the arrow keys. Enter interacts. Keys 1
through 3 select actions. F5 saves, F9 loads, and Down retries the last checkpoint.

Saves go to `~/.local/share/reborn`. Use `--saves DIR` to keep sessions apart, and
`--reduced-motion` to stop scene animation. A save is tied to its source content and version, so
keep prior content, saves and builds together when testing a replacement.

## Modders

A pack is a prepared directory or PK4 that holds a validated `campaign.json`. Content stays outside
the checkout. `--verify` runs the route without opening a window. The campaign fields and limits are
in the [Content API reference](https://github.com/raulcorreia7/bof3-content/blob/main/docs/api.md#campaign-api).

## Developers

```sh
cmake --preset native
cmake --build --preset native
ctest --preset native
cmake --preset desktop
cmake --build --preset desktop
ctest --preset desktop
```

Run `ci/check.sh` from the repository root to build and test both presets with GCC and Clang. It
accepts extra CMake configure arguments for sibling paths.

## Requirements

A C++23 compiler, CMake 3.21 or newer, Ninja, libzip and json-c. The desktop provider also uses
SDL3 and FreeType. The engine pins EnTT. Keep the Engine, Content and Libs checkouts in adjacent
directories called `engine`, `content` and `libs`. The cache paths `ENGINE_DIR`, `CONTENT_DIR` and
`LIBS_DIR` override these defaults.
