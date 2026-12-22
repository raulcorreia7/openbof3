# OpenBOF3 agent guide

Authoritative guide for `openbof3/`. For coding style, naming, and interface rules, see
[`docs/coding-style.md`](docs/coding-style.md). For branch, worktree, and modder workspace rules, see
[`docs/AGENTS.md`](docs/AGENTS.md). For fast LLM/agent orientation, see [`llms.txt`](llms.txt).
Read-only retail reference is latest `bof3-decomp` `origin/enhanced` (read via
`git show origin/enhanced:...` or a separate read-only checkout; never modify a shared
`bof3-decomp` working tree) plus `bof3-wiki/src/content/docs/`.

## Architecture and layer DAG

```text
engine/foundation -> engine/core -> engine/sim -> engine/rhi, engine/slang, engine/client -> sdk/ -> games/bof3
```

- Thin hosts live in `engine/hosts/client/` (`openbof_client`, output `openbof`) and
  `engine/hosts/headless/` (`openbof_headless`).
- `games/sandbox/` proves the engine boots standalone Total Conversions with zero BOF3 code or
  assets.
- `games/bof3/legacy/` builds the optional retail adapter shared library (`bof3_legacy`, output
  `game_legacy.{dll,so,dylib}`).
- `engine/` and `sdk/include/` are 100% game-agnostic and PSX-free (enforced by
  `cmake/CheckLayerHygiene.cmake`).
- Public C++23 SDK headers live under `sdk/include/openbof/sdk/` (`openbof::sdk`), modding headers
  under `sdk/modding/include/openbof/modding/` (`openbof::sdk::modding`), and the C11 ABI header
  under `sdk/abi/include/openbof/sdk/game_api.h`.
- OpenBOF's C++23 engine (`engine/`, `sdk/`) and C11 `openbof_ffi` SDK (`sdk/ffi/`,
  `openbof_ffi.pc`, `OpenBOF::FFI`) are the authoritative native engine and format backend. Rust
  (`bof3-tools` / `bof3-openbof-ffi`) is strictly an application-level FFI consumer over
  `openbof_ffi` (never re-own engine logic in Rust or add Rust dependencies to `openbof3`).

## Shared library isolation

- `game.so` (plus its non-Apple Unix compatibility symlink `libbof3_game.so`) and
  `openbof_headless` must have zero linkage to and zero headers from `libSDL3`,
  `game_legacy.{dll,so,dylib}`, FFmpeg (`libav*`), or `STB_GNU_UNIQUE` symbols (compile shared and
  game targets with `-fno-gnu-unique` on non-Apple Unix).
- Zero `bof3::compat` runtime dependency in `bof3_slice` or `bof3_game`; keep compiled oracle
  definitions test-only.
- The [migration plan](docs/plans/full-transparent-port.md) permits pinned decomp, Enhanced
  machine, and supplied PsyZ sources only inside the isolated local transition build under
  `games/bof3/transition/`. Keep provider headers and mutable state private, track compiled units
  and writable symbols in the generated `retirement.tsv`, and remove transitional dependencies
  before final delivery.
- All retail disc decoding stays in `games/bof3/legacy/`, `sdk/content/`, and
  `tools/cook/openbof_cook.py`. `content/retail/` includes are gated by
  `cmake/CheckLayerHygiene.cmake`.
- Never place `ffmpeg`/`libav*` tokens in `engine/`, `sdk/`, `games/`, `CMakeLists.txt`,
  `CMakePresets.json`, or `cmake/`.

## C++23, EnTT, Luau, and runtime discipline

Stack: C++23, EnTT `v4.0.0`, Luau `0.750`, SDL3 platform, `SDL_GPU` reference RHI, `simdjson`,
`spdlog`, Google Highway (runtime dispatch; never pass `-march`, `-mtune`, or `-mavx*`).

- Use `<foundation/base/scalars.hpp>` for C++ widths, sizes, and pointer differences. Gameplay
  imports `<bof3/types.hpp>` and uses `i32`, `u32`, `f32`, `f64`, and related aliases. Preserve C
  types in C headers and the external SDK ABI.
- **C90 ABI rule in `games/bof3/transition/`:** `bof3-decomp` defines `typedef signed int bool;`
  (4 bytes). Any `extern "C"` function corresponding to C90 `bool` must return `bof3::i32`
  (`? 1 : 0`), never C++ 1-byte `bool`.
- **No mutable globals:** Zero mutable process-global state in `games/bof3/src/` or `engine/`.
- **Comments and docstrings:** Explain what a system, symbol, or invariant does in domain terms
  (and why where non-obvious).
- **ABI versioning:** Never use `V1`/`V2` suffixes on ABI structs; version with `abi_version` and
  `struct_size` (`rules/ast-grep/no-version-suffix-api.yml`).
- **Containers and JSON:** Use `ankerl::unordered_dense` on hot paths and `simdjson` for JSON
  parsing; never use `std::any` or node-based `std::unordered_map` on hot paths.
- **No hardcoded retail caps:** Keep C++ uncapped (party size, stats, level, gear slots, stacks,
  Zenny). Classic PS1 caps live exclusively in opt-in `games/bof3/packs/vanilla_caps/`.
- **Deterministic RNG:** Use `Xoshiro256PlusPlus` and `RngHub::split_stream`.
- **Virtual arenas:** Use `acquire_scratch()`, `FrameArena`, `AreaArena`, `PoolArena`, and
  `TlsfPool`; avoid per-frame heap churn.
- **Frame pacing:** Use OS-blocking frame pacing (no busy-wait spin loops).
- **Permissive license stack:** Wuffs `v0.4` for standard images (guarded `stb_image` fallback for
  exotic formats), `dav1d` + `libopus` for WebM (AV1+Opus), built-in STR/MDEC decoder for disc
  video, zero FFmpeg, zero GPL/LGPL codecs.
- **UI:** Native C++ Dear ImGui for debug/inspector overlays; never add `cimgui`. Use RmlUi for
  replaceable player-facing documents.

## Modding and assets

- **Two-stage loading:** `data.luau` -> `data-updates.luau` -> `data-final-fixes.luau` ->
  prototype freeze -> `control.luau`.
- **Strict Luau (`tools/check_luau.py`):** Put `--!strict` on line 1 of every `.luau` file; use
  explicit named `type` / `export type` aliases with zero anonymous inline table types, untyped
  parameters/returns, or `any` escapes. Keep `sdk/luau/openbof3.d.luau`,
  `engine/sim/src/script/luau_dts_emitter.cpp`, `mods/dev-gym/`, and `games/bof3/packs/astral/` in
  sync.
- **Zero synthetic placeholders:** Render and play real retail disc assets (via `BOF3_DISC`) or
  mod-provided cooked assets only.
- **Semantic domain names:** Prove each subsystem on the Act 1 vertical slice
  (`Boot -> Dauna Mine SCENA00 -> Battle -> World Map -> Cedar Woods SCENA01`) before horizontal
  expansion (`docs/architecture/vertical-slice-and-moddability.md`).

## Honest dual-track closure

- `docs/rewrite_leaves.json` is the canonical machine ledger. After editing it, run
  `python3 tools/sync_rewrite_ledger.py` (or `--check` in CI).
- Always report both `Unit/Decoder` and `Interactive Playable` counts.
- Move a leaf to `Interactive Playable` only after real interactive client execution on the USA
  disc, automated E2E test plus visually inspected PNG capture, and zero-drift unit parity against
  the retail oracle.

## Build, test, format, and lint

- **Presets (`CMakePresets.json`):** `linux-sdk`, `linux-dev`, `linux-dev-gpu`, `linux-debug`,
  `linux-release`, `linux-asan`, `linux-tsan`, `linux-sdl-gpu`, `linux-game`, `linux-sandbox`.
- **Toolchain PATH:** Prepend `PATH="$HOME/.local/share/mise/shims:$PATH"` so `cmake/Format.cmake` and
  `cmake/Lint.cmake` resolve the pinned `clang-format` and `clang-tidy` versions.
- **Explicit disc env vars (no auto-discovery):** set `BOF3_DISC` to the USA `.cue` sheet (for
  `boot_test`, `retail_boot_and_dauna.py`, `make test-game`) and `BOF3_DISC_DIR` to the extracted
  disc root containing `BIN/` (for `sdk_content_disc`).
- **Headless env isolation:** `Makefile` sets `SDL_AUDIO_DRIVER=dummy`, `SDL_AUDIODRIVER=dummy`,
  `SDL_VIDEODRIVER=dummy` (overridden to `offscreen` by `linux-sdl-gpu`), clears
  `DISPLAY`/`WAYLAND_DISPLAY`, and sets `PULSE_SERVER`/`PIPEWIRE_REMOTE` to `/dev/null`.
- **Test layout:** Keep tests under each module's `tests/` tree, shared game fixtures in
  `games/bof3/tests/fixtures/`, cross-module properties in `tests/properties/`, and benchmarks in
  `benchmarks/`. Keep tests lean and behavioral.

## Mandatory verification gate

Run with `PATH="$HOME/.local/share/mise/shims:$PATH"`:

1. `make format CHECK=1`
2. `make hygiene`, `python3 tools/check_docs.py`, `python3 tools/check_luau.py`,
   `python3 tools/check_vendor.py`, `dprint check`
3. `make lint PRESET=linux-debug`
4. `cmake --build --preset linux-debug --target all_verify_interface_header_sets`
5. `BOF3_DISC="$BOF3_DISC" BOF3_DISC_DIR="$BOF3_DISC_DIR" make test PRESET=linux-debug`
6. `BOF3_DISC="$BOF3_DISC" BOF3_DISC_DIR="$BOF3_DISC_DIR" make asan`
7. `BOF3_DISC="$BOF3_DISC" make test PRESET=linux-sdl-gpu JOBS=4`
8. Shared-library isolation checks (each must exit 0 with zero matches):
   ```sh
   ! ldd build/linux-debug/lib/libbof3_game.so build/linux-debug/bin/openbof_headless \
     | grep -E 'libSDL3|game_legacy\.so|libav'
   ! nm -D build/linux-debug/lib/libbof3_game.so build/linux-debug/bin/openbof_headless build/linux-debug/lib/game_legacy.so \
     | grep -E '^[0-9a-fA-F]+ u '
   ```
9. `make test-game` (with `BOF3_DISC`, `BOF3_DECOMP_DIR`, `BOF3_ENHANCED_DIR`) and `make ffi-sdk`.

## Workspace, branches, and engineering rules

- Work in your own topic branch and Git worktree; never edit a shared `main` or `enhanced` checkout.
- Retail game fixes go to `bof3-decomp` `main` via PR first, forward-merge into `enhanced`, then
  propagate into Enhanced, Classic, and OpenBOF.
- Keep boundaries explicit, interfaces shallow, modules small and cohesive, and tests
  deterministic. Leave every touched file cleaner than you found it.
