# Reborn native runtime

This is the early P21 development build. The synthetic route exercises movement, inventory, a shop, encounters, story choices, checkpoint recovery and save validation. Reborn's full campaign, localization and native asset coverage still need independent verification.

## Build

Use a C++23 compiler, CMake 3.21 or newer, Ninja, libzip and json-c. The desktop provider also uses SDL3 and FreeType. The engine pins EnTT. Keep the Engine, Content and Libs checkouts in adjacent directories called `engine`, `content` and `libs`. The cache paths `ENGINE_DIR`, `CONTENT_DIR` and `LIBS_DIR` override these defaults.

```sh
cmake --preset native
cmake --build --preset native
ctest --preset native
cmake --preset desktop
cmake --build --preset desktop
ctest --preset desktop
```

Run `ci/check.sh` from the repository root to build and test both presets with GCC and Clang. It accepts extra CMake configure arguments for sibling paths.

Pass a prepared directory or PK4 containing a validated `campaign.json` to `build/desktop/reborn --pack PATH`. Use `--verify` to run a route without opening a window. Content stays outside the checkout. The runtime consumes semantic data and has no Port, Decomp or disc dependency.

## Play and recovery

Walk with the arrow keys. Enter interacts. Keys 1 through 3 select actions. F5 saves, F9 loads, and Down retries the last checkpoint. The default save directory is `~/.local/share/reborn`. Use `--saves DIR` to isolate sessions, and `--reduced-motion` to stop scene animation. A save is tied to its source content and version. Keep prior content, saves and builds together when testing a replacement.

This checkout contains no original disc media. Release builds require the v10 campaign, platform, provenance, recovery and packaging gates.
