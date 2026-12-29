# OpenBOF agent guide

Project guide for OpenBOF, a C++23 game engine and native Breath of Fire III implementation
(`MITNC-1.0`, based on CC0 `bof3-decomp` and `bof3-enhanced`). Native C++23 removes PlayStation
hardware limits while offering an opt-in `vanilla_caps` pack for original PlayStation limits.
Assets load at runtime from the user's legally obtained retail PlayStation disc image or extracted
disc folder; no copyrighted assets or retail binaries ship here. For coding style, naming, and
interface rules, see [`docs/coding-style.md`](docs/coding-style.md). For a short project index, see
[`llms.txt`](llms.txt).

## Architecture and layer graph

```text
engine/core -> engine/sim -> engine/rhi, engine/client -> sdk/ -> games/bof3
```

- Hosts live in `hosts/client/` (`host_desktop`, output `openbof`), `hosts/headless/`
  (`host_headless`), `hosts/launcher/` (`openbof-launcher`), `hosts/android/`, and `hosts/web/`.
- `games/bof3/assets/` builds the optional retail disc importer shared library (`bof3_importer`,
  output `bof3_importer.{dll,so,dylib}`).
- `engine/` and `sdk/abi/`, `sdk/cpp/`, `sdk/content/` stay independent of any specific game or
  PlayStation format (enforced by `cmake/CheckLayerHygiene.cmake`).
- Public C11 ABI headers live in `sdk/abi/game_api.h` and `sdk/abi/game_api_abi.h`, C++23 SDK
  headers in `sdk/cpp/`, optional content contracts in `sdk/content/`, C11 FFI headers in
  `sdk/ffi/ffi.h` and `sdk/editor_ffi.h`, and Luau declarations in `sdk/luau/engine.d.luau`.
- Rust is allowed at the application and tool layer (CLIs, editors, tools); everything below that
  layer is C++ exposing a C ABI (for cross-language/FFI/plugin consumers) or C++ ABI (for native
  C++ consumers). Do not add Rust dependencies to `engine/` or `sdk/`.

## Shared library isolation

- `game.so` and `host_headless` must have zero linkage to and zero headers from `libSDL3`,
  `bof3_importer.{dll,so,dylib}`, FFmpeg (`libav*`), or `STB_GNU_UNIQUE` symbols (compile shared
  and game targets with `-fno-gnu-unique` on non-Apple Unix).
- All retail disc decoding stays in `games/bof3/assets/formats/`, `games/bof3/assets/import/`, and
  `sdk/ffi/`. Retail includes are gated by `cmake/CheckLayerHygiene.cmake`.
- Never place `ffmpeg`/`libav*` tokens in `engine/`, `sdk/`, `games/`, `CMakeLists.txt`,
  `CMakePresets.json`, or `cmake/`.

## C++23, Luau, and runtime discipline

Stack: C++23, `core::memory::SlotMap` and `sim::SimRuntime`, Luau `0.751`, SDL3 platform,
`SDL_GPU` reference graphics backend, `yyjson`, `spdlog`, Google Highway (runtime dispatch; never
pass `-march`, `-mtune`, or `-mavx*`). Client subsystems live in
`client::settings::SettingsRegistry`, `client::ui::PageRegistry`,
`client::VisualFxSystem`/`WeatherParticlePool`, and `client::updater`.

- Use `<engine/core/scalars.hpp>` for C++ widths, sizes, and pointer differences. Gameplay uses
  `games/bof3/systems/core/types.hpp` with `i32`, `u32`, `f32`, `f64`, and related aliases.
  Preserve C types in C headers and the external SDK ABI.
- **Comments and docstrings:** Explain what a system, symbol, or invariant does in domain terms
  (and why where non-obvious).
- **ABI versioning:** Never use `V1`/`V2` suffixes on ABI structs; version with `abi_version` and
  `struct_size` (`rules/ast-grep/no-version-suffix-api.yml`).
- **Containers and JSON:** Use `ankerl::unordered_dense` on hot paths and `yyjson` for JSON
  parsing; never use `std::any` or node-based `std::unordered_map` on hot paths.
- **No hardcoded PlayStation limits:** Keep C++ uncapped (party size, stats, level, gear slots,
  stacks, Zenny). Original PlayStation limits live exclusively in opt-in
  `games/bof3/packs/vanilla_caps/`.
- **Deterministic RNG:** Use `Xoshiro256PlusPlus` and `RNGHub::SplitStream`.
- **Memory arenas:** Use `Scratch()`, `FrameArena`, `AreaArena`, `SlotMap<T>`, and
  `Arena`; avoid per-frame heap allocations.
- **Frame pacing:** Use OS-blocking frame pacing (no busy-wait spin loops).
- **Permissive license stack:** Wuffs `v0.4` for standard images (guarded `stb_image` fallback for
  exotic formats), `dav1d` + `libopus` for WebM (AV1+Opus), built-in STR/MDEC decoder for disc
  video, zero FFmpeg, zero GPL/LGPL codecs.
- **UI:** Native C++ Dear ImGui for debug/inspector overlays; never add `cimgui`. Use RmlUi for
  replaceable player-facing documents.

## Modding and assets

- **Pack manifests:** OpenBOF packs use `pack.toml`; v1 texture packs use `mod.toml`. Keep pack
  sources and releases in their own directories and test a copy instead of patching an engine
  branch for one pack.
- **Two-stage loading:** `data.luau` -> `data-updates.luau` -> `data-final-fixes.luau` ->
  prototype freeze -> `control.luau`.
- **Strict Luau (`tools/check_luau.py`):** Put `--!strict` on line 1 of every `.luau` file; use
  explicit named `type` / `export type` aliases with no anonymous inline table types, untyped
  parameters/returns, or `any` escapes. Keep `sdk/luau/engine.d.luau` and
  `engine/sim/script/luau_dts_emitter.cpp` in sync.
- **Real assets only:** Render and play real retail disc assets (via `BOF3_DISC`) or mod-provided
  cooked assets only.
- **Act 1 play path:** Verify each subsystem on the Act 1 play path
  (`Boot -> Dauna Mine SCENA00 -> Battle -> World Map -> Cedar Woods SCENA01`) before expanding to
  later areas.

## Build, test, format, and lint

- **Presets (`CMakePresets.json`):** `linux-dev`, `linux-release`, `linux-asan`, `linux-tsan` (plus
  `macos-dev`, `macos-release`, `windows-dev`, `windows-release`, `wasm`).
- **Toolchain PATH:** Prepend `PATH="$HOME/.local/share/mise/shims:$PATH"` so `cmake/Format.cmake`
  and `cmake/Lint.cmake` resolve the pinned `clang-format` and `clang-tidy` versions.
- **Explicit disc env vars (no auto-discovery):** Set `BOF3_DISC` to the USA `.cue` sheet and
  `BOF3_DISC_DIR` to the extracted disc root containing `BIN/`.
- **Headless env isolation:** `CMakePresets.json` and `Makefile` set `SDL_AUDIO_DRIVER=dummy`,
  `SDL_AUDIODRIVER=dummy`, `SDL_VIDEO_DRIVER=offscreen`, `SDL_VIDEODRIVER=offscreen`, clear
  `DISPLAY`/`WAYLAND_DISPLAY`, and set `PULSE_SERVER`/`PIPEWIRE_REMOTE` to `/dev/null`.
- **Test layout:** Keep tests under each module's `tests/` tree, shared game fixtures in
  `games/bof3/tests/fixtures/`, cross-module properties in `tests/properties/`, and benchmarks in
  `benchmarks/`. Keep tests focused on observable behavior.

## Mandatory verification gate

Run with `PATH="$HOME/.local/share/mise/shims:$PATH"`:

1. `make format CHECK=1`
2. `make hygiene`, `python3 tools/check_docs.py`, `python3 tools/check_luau.py`,
   `python3 tools/check_vendor.py`, `dprint check`
3. `make lint PRESET=linux-dev`
4. `make headers`
5. `BOF3_DISC="$BOF3_DISC" BOF3_DISC_DIR="$BOF3_DISC_DIR" make test PRESET=linux-dev`
6. `make headless PRESET=linux-dev`
7. `BOF3_DISC="$BOF3_DISC" BOF3_DISC_DIR="$BOF3_DISC_DIR" make asan`
8. Shared-library isolation checks (each must exit 0 with zero matches):
   ```sh
   ! ldd build/linux-dev/lib/game.so build/linux-dev/bin/host_headless \
     | grep -E 'libSDL3|bof3_importer\.so|libav'
   ! nm -D build/linux-dev/lib/game.so build/linux-dev/bin/host_headless \
     | grep -E '^[0-9a-fA-F]+ u '
   ```
9. `make ffi-sdk` and `make game`.

## Workspace, branches, and engineering rules

- Create a worktree per task (`git worktree add ../openbof-<topic> -b feat/<topic>`). Build and
  verify there, then open a PR; never edit a shared `main` checkout directly.
- Keep disc images and memory card test inputs read-only; point tests at temporary copies.
- Name files, folders, and symbols by their domain (`vfs`, `input`, `audio`, `formats`, `module`),
  dropping game-specific prefixes on generic engine, SDK, and CMake infrastructure while keeping
  `bof3_` strictly for `games/bof3/` and preserving external C11 ABI names (`openbof_ffi`,
  `engine_game_sdk`).
- **Clean up nearby issues:** After fixing a bug, check for similar occurrences in the touched path
  and fix them together with matching regression tests. Leave touched files cleaner without
  expanding a fix into a speculative rewrite.
- Keep boundaries explicit, interfaces shallow, modules small and cohesive, and tests
  deterministic.
